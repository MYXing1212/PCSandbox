#pragma once

/**
 * AlgoJobRunner.h — 算法任务异步执行器（架构 §4.5 / AC-10）。
 * 工作线程同步调 DLL；Esc/中止按钮置 CancellationToken → DLL 分块边界返回 ABORTED。
 * 进度与完成经 queued 回调投回 GUI 线程，UI 零阻塞。
 */

#include "../algo_sdk/AlgoProvider.h"
#include "../common/AlgorithmResult.h"
#include "../common/CancellationToken.h"
#include "SceneDocument.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <atomic>
#include <memory>
#include <thread>

namespace pcdv::app {

class AlgoJobRunner : public QObject {
    Q_OBJECT
public:
    explicit AlgoJobRunner(SceneDocument* document, QObject* parent = nullptr);
    ~AlgoJobRunner() override;

    bool isRunning() const { return m_running.load(std::memory_order_acquire); }
    /** 启动异步任务；已有任务在跑时返回 false 且不排队（调用方提示用户）。
     *  输入实体无效时返回 false 并发 finished(false, 原因)。 */
    bool start(const QString& algoId, const QString& inputId, const QString& secondaryId,
               const QJsonObject& params, const QString& backend,
               const QString& depthId = QString());
    void cancel();
    const pcdv::AlgorithmResult& lastResult() const { return m_result; }

signals:
    void progress(int percent, const QString& stage);
    void finished(bool ok, const QString& message);

private:
    void runJob(QString algoId, std::shared_ptr<pcdv::PointCloud> input,
                std::shared_ptr<pcdv::PointCloud> secondary,
                std::shared_ptr<pcdv::DepthImage> depth,
                QJsonObject params, QString backend);
    void onFinished(bool ok, const QString& message);
    static void progressThunk(void* user, double ratio, const char* stage);

    SceneDocument* m_document = nullptr;
    pcdv::CancellationToken m_token;
    pcdv::AlgorithmResult m_result;
    std::thread m_worker;
    std::atomic<bool> m_running{false};
};

}  // namespace pcdv::app
