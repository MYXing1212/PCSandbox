#include "AlgoJobRunner.h"

#include "../algo_sdk/ProviderRegistry.h"
#include "../common/Log.h"

#include <QMetaObject>
#include <QJsonDocument>

#include <cstring>

namespace pcdv::app {

AlgoJobRunner::AlgoJobRunner(SceneDocument* document, QObject* parent)
    : QObject(parent), m_document(document) {}

AlgoJobRunner::~AlgoJobRunner() {
    cancel();
    if (m_worker.joinable()) m_worker.join();
}

void AlgoJobRunner::start(const QString& algoId, const QString& inputId,
                          const QString& secondaryId, const QJsonObject& params,
                          const QString& backend) {
    if (m_running.load(std::memory_order_acquire)) return;
    const SceneEntity* input = m_document->find(inputId);
    const SceneEntity* secondary = m_document->find(secondaryId);
    if (!input || !input->cloud) {
        emit finished(false, QStringLiteral("请先选择输入点云"));
        return;
    }
    m_token.reset();
    m_running.store(true, std::memory_order_release);
    auto in = input->cloud;
    auto sec = secondary ? secondary->cloud : nullptr;
    m_worker = std::thread([this, algoId, in, sec, params, backend]() {
        runJob(algoId, in, sec, params, backend);
    });
}

void AlgoJobRunner::cancel() {
    // 只置位令牌：GUI 线程绝不 join 工作线程，避免 UI 冻结（AC-10）。
    m_token.cancel();
}

void AlgoJobRunner::progressThunk(void* user, double ratio, const char* stage) {
    auto* self = static_cast<AlgoJobRunner*>(user);
    if (!self || !self->m_running.load(std::memory_order_acquire)) return;
    const int percent = static_cast<int>(ratio * 100.0);
    const QString text = stage ? QString::fromUtf8(stage) : QString();
    QMetaObject::invokeMethod(self, [self, percent, text]() {
        emit self->progress(percent, text);
    }, Qt::QueuedConnection);
}

void AlgoJobRunner::runJob(QString algoId, std::shared_ptr<pcdv::PointCloud> input,
                           std::shared_ptr<pcdv::PointCloud> secondary,
                           QJsonObject params, QString backend) {
    const auto provider = pcdv::ProviderRegistry::instance().providerFor(algoId);
    if (!provider || !provider->isLoaded()) {
        onFinished(false, QStringLiteral("算法 Provider 未加载：") + algoId);
        return;
    }

    const QByteArray paramsJson = QJsonDocument(params).toJson(QJsonDocument::Compact);
    const QByteArray hint = QJsonDocument(QJsonObject{
        {QStringLiteral("backend"), backend},
        {QStringLiteral("device"), QStringLiteral("auto")}
    }).toJson(QJsonDocument::Compact);
    const QByteArray idBytes = algoId.toUtf8();
    const QByteArray jobDir = QByteArrayLiteral("out/jobs");
    const QByteArray modelDir = QByteArrayLiteral("models");

    PcdvAlgoRequest req{};
    req.abi_version = PCDV_ALGO_ABI_VERSION;
    req.algorithm_id = idBytes.constData();
    req.params_json = paramsJson.constData();
    req.device = PCDV_DEVICE_AUTO;
    req.input = input->toPcdvPointBuffer();
    if (secondary) req.secondary = secondary->toPcdvPointBuffer();
    req.ctx.progress_user = this;
    req.ctx.progress = &AlgoJobRunner::progressThunk;
    req.ctx.cancel_flag = m_token.flagPtr();
    req.ctx.job_dir = jobDir.constData();
    req.ctx.model_dir = modelDir.constData();
    req.ctx.device_hint_json = hint.constData();

    PcdvAlgoOutput out{};
    const PcdvStatus status = provider->execute(&req, &out);
    if (status != PCDV_OK) {
        provider->freeOutput(&out);
        const QString message = status == PCDV_ERR_ABORTED
                                    ? QStringLiteral("已中止")
                                    : QStringLiteral("算法返回状态 %1").arg(static_cast<int>(status));
        onFinished(false, message);
        return;
    }

    pcdv::AlgorithmResult result;
    result.setAlgorithmId(algoId.toStdString());
    if (out.out_xyz && out.out_count) {
        auto& cloud = result.outCloud();
        cloud.resize(out.out_count);
        std::memcpy(cloud.xyz().data(), out.out_xyz,
                    static_cast<size_t>(out.out_count) * 3 * sizeof(float));
        if (out.out_scalar) {
            const int idx = cloud.appendScalarField("result", out.out_count);
            std::memcpy(cloud.field(idx)->data(), out.out_scalar,
                        static_cast<size_t>(out.out_count) * sizeof(float));
        }
        if (out.out_labels) {
            cloud.ensureLabels();
            std::memcpy(cloud.labels().data(), out.out_labels,
                        static_cast<size_t>(out.out_count));
        }
    }
    if (out.metrics_json) result.setMetricsJson(out.metrics_json);
    if (out.log_text) result.setLogText(out.log_text);
    pcdv::Mat4f T = pcdv::Mat4f::Identity();
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) T(r, c) = out.transform[4 * r + c];
    }
    result.setTransform(T);
    m_result = std::move(result);
    provider->freeOutput(&out);
    onFinished(true, QStringLiteral("推理完成"));
}

void AlgoJobRunner::onFinished(bool ok, const QString& message) {
    m_running.store(false, std::memory_order_release);
    QMetaObject::invokeMethod(this, [this, ok, message]() {
        if (m_worker.joinable()) m_worker.join();  // GUI 线程此刻 worker 已接近返回
        emit finished(ok, message);
    }, Qt::QueuedConnection);
}

}  // namespace pcdv::app
