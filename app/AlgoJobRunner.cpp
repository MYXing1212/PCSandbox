#include "AlgoJobRunner.h"

#include "../common/Log.h"
#include "../pipeline/AlgoInvoke.h"
#include "../pipeline/CloudHash.h"
#include "../pipeline/EvalVerdict.h"
#include "../pipeline/Manifest.h"
#include "../pipeline/RunStore.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>

#include <chrono>

namespace pcdv::app {

namespace {

/** 读取运行时 manifest（<exe>/../models/algorithms.manifest.json，与 out/models 同步副本一致）。 */
QJsonObject loadManifest() {
    QJsonObject m;
    const QString path = QDir::cleanPath(QCoreApplication::applicationDirPath() +
                                         QStringLiteral("/../models/algorithms.manifest.json"));
    if (!pcdv::Manifest::load(path, m)) return {};
    return m;
}

}  // namespace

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
    const QString inputName = input->name;
    const QString secondaryName = secondary ? secondary->name : QString();
    m_worker = std::thread([this, algoId, inputName, secondaryName, in, sec, dep, params, backend]() {
        runJob(algoId, inputName, secondaryName, in, sec, dep, params, backend);
    });
    return true;
}

void AlgoJobRunner::cancel() {
    // 只置位令牌：GUI 线程绝不 join 工作线程，避免 UI 冻结（AC-10）。
    m_token.cancel();
}

void AlgoJobRunner::runJob(const QString& algoId, const QString& inputName,
                           const QString& secondaryName,
                           const std::shared_ptr<pcdv::PointCloud>& input,
                           const std::shared_ptr<pcdv::PointCloud>& secondary,
                           const std::shared_ptr<pcdv::DepthImage>& depth,
                           const QJsonObject& params, const QString& backend) {
    const auto t0 = std::chrono::steady_clock::now();

    // 运行记录（迭代 1，PRD v1.3 §7.1）：成功/失败/中止都留痕，写失败不得影响推理结果展示。
    const QJsonObject manifest = loadManifest();
    const int fullLimit = pcdv::Manifest::fullPointLimit(manifest);
    pcdv::RunRecord rec;
    rec.runId = pcdv::RunStore::makeRunId();
    rec.sessionId = m_sessionId.isEmpty() ? pcdv::RunStore::makeSessionId(QStringLiteral("ui"))
                                          : m_sessionId;
    rec.createdAt = QDateTime::currentDateTime().toString(Qt::ISODate);
    rec.source = QStringLiteral("ui");
    rec.algoId = algoId;
    rec.backend = backend;
    rec.paramsExpanded = params;
    if (input) {
        const pcdv::CloudHashResult h = pcdv::hashCloud(*input, fullLimit);
        pcdv::RunInput in;
        in.role = QStringLiteral("primary");
        in.name = inputName;
        in.points = h.points;
        in.hash = h.hash;
        in.hashMode = h.mode;
        rec.inputs.append(in);
    }
    if (secondary) {
        const pcdv::CloudHashResult h = pcdv::hashCloud(*secondary, fullLimit);
        pcdv::RunInput in;
        in.role = QStringLiteral("secondary");
        in.name = secondaryName;
        in.points = h.points;
        in.hash = h.hash;
        in.hashMode = h.mode;
        rec.inputs.append(in);
    }

    pcdv::AlgoInvokeInput inv;
    inv.algoId = algoId.toStdString();
    inv.backend = backend.toStdString();
    inv.input = input;
    inv.secondary = secondary;
    inv.depth = depth;
    inv.paramsJson = QJsonDocument(params).toJson(QJsonDocument::Compact).toStdString();
    inv.cancel = &m_token;
    inv.progress = [this](double ratio, const char* stage) {
        if (!m_running.load(std::memory_order_acquire)) return;
        const int percent = static_cast<int>(ratio * 100.0);
        const QString text = stage ? QString::fromUtf8(stage) : QString();
        QMetaObject::invokeMethod(this, [this, percent, text]() {
            emit progress(percent, text);
        }, Qt::QueuedConnection);
    };

    pcdv::AlgorithmResult result;
    std::string message;
    const bool ok = pcdv::invokeAlgorithm(inv, result, message);
    const auto t1 = std::chrono::steady_clock::now();
    rec.durationMs = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();

    if (!ok) {
        const QString msg = QString::fromUtf8(message.c_str());
        rec.status = msg.contains(QStringLiteral("中止")) ? QStringLiteral("aborted")
                                                          : QStringLiteral("failed");
        rec.error = msg;
        QString runErr;
        if (!pcdv::RunStore::append(rec, &runErr)) Log::warn("RunStore", runErr.toStdString());
        onFinished(false, msg);
        return;
    }
    m_result = std::move(result);
    rec.status = QStringLiteral("succeeded");
    rec.metricsJson = QString::fromStdString(m_result.metricsJson());

    // 判定快照：消费 MetricsContainer::pass 三态（与 pcdv_cli 同一实现）。
    pcdv::EvalVerdictInput ev;
    ev.acceptance = pcdv::Manifest::acceptanceFor(manifest, algoId);
    ev.metrics = m_result.metrics();
    bool dataHasGt = false;
    {
        const QJsonDocument md = QJsonDocument::fromJson(QByteArray::fromStdString(m_result.metricsJson()));
        if (md.isObject())
            dataHasGt = md.object().value(QStringLiteral("data")).toObject()
                            .value(QStringLiteral("has_gt")).toBool(false);
    }
    ev.hasGt = (secondary != nullptr) || dataHasGt;
    rec.verdict = pcdv::evalVerdict(ev).toJson();

    QString runErr;
    if (!pcdv::RunStore::append(rec, &runErr)) Log::warn("RunStore", runErr.toStdString());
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
