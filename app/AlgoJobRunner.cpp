#include "AlgoJobRunner.h"

#include "../algo_sdk/ProviderRegistry.h"
#include "../common/Log.h"

#include <QMetaObject>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstring>

namespace pcdv::app {

AlgoJobRunner::AlgoJobRunner(SceneDocument* document, QObject* parent)
    : QObject(parent), m_document(document) {}

AlgoJobRunner::~AlgoJobRunner() {
    cancel();
    if (m_worker.joinable()) m_worker.join();
}

bool AlgoJobRunner::start(const QString& algoId, const QString& inputId,
                          const QString& secondaryId, const QJsonObject& params,
                          const QString& backend, const QString& depthId) {
    if (m_running.load(std::memory_order_acquire)) return false;
    // 上一任务的 GUI 侧收尾 lambda 尚未执行时 m_worker 仍可能是 joinable；
    // 对 joinable 的 std::thread 赋值会 std::terminate，这里先回收（线程此时已结束）。
    if (m_worker.joinable()) m_worker.join();
    const SceneEntity* input = m_document->find(inputId);
    const SceneEntity* secondary = m_document->find(secondaryId);
    if (!input || !input->cloud) {
        // 排队投递：避免在 start() 返回前同步触发 finished，导致调用方状态错位。
        QMetaObject::invokeMethod(this, [this]() {
            emit finished(false, QStringLiteral("请先选择输入点云"));
        }, Qt::QueuedConnection);
        return false;
    }
    m_token.reset();
    m_running.store(true, std::memory_order_release);
    const SceneEntity* depthEntity = depthId.isEmpty() ? nullptr : m_document->find(depthId);
    auto in = input->cloud;
    auto sec = secondary ? secondary->cloud : nullptr;
    // 深度图实体（多模态输入）：保持 shared_ptr 生命周期覆盖整个工作线程。
    std::shared_ptr<pcdv::DepthImage> dep =
        (depthEntity && depthEntity->depth) ? depthEntity->depth : nullptr;
    m_worker = std::thread([this, algoId, in, sec, dep, params, backend]() {
        runJob(algoId, in, sec, dep, params, backend);
    });
    return true;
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
                           std::shared_ptr<pcdv::DepthImage> depth,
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
    if (depth && depth->width() > 0 && depth->height() > 0) {
        req.depth.depth = depth->pixels().data();
        req.depth.w = depth->width();
        req.depth.h = depth->height();
        req.depth.scale = depth->scale();
        req.depth.offset = depth->offset();
    }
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
            // 算法输出的逐点分数/残差/曲率必须设为激活标量场，否则视口 ScalarLut 与导出取不到它
            cloud.activeScalarIdx = idx;
        }
        if (out.out_labels) {
            cloud.ensureLabels();
            std::memcpy(cloud.labels().data(), out.out_labels,
                        static_cast<size_t>(out.out_count));
        }
    }
    if (out.metrics_json) {
        std::string metrics = out.metrics_json;
        // Provider 回退基线（log_text 含“回退”）是降级事件：把 fallback=true 与原因写进
        // 指标 JSON，让结果面板、报告导出与后续离线分析都能识别，而不是只留在日志里。
        if (out.log_text && std::string(out.log_text).find("回退") != std::string::npos) {
            QJsonDocument jd = QJsonDocument::fromJson(QByteArray::fromStdString(metrics));
            if (jd.isObject()) {
                QJsonObject obj = jd.object();
                obj.insert(QStringLiteral("fallback"), true);
                obj.insert(QStringLiteral("fallback_reason"), QString::fromUtf8(out.log_text));
                metrics = QJsonDocument(obj).toJson(QJsonDocument::Compact).toStdString();
            }
        }
        result.setMetricsJson(metrics);
    }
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
