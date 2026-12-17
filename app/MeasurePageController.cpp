#include "MeasurePageController.h"

#include "../common/Log.h"

#include <QAction>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

namespace pcdv::app {

MeasurePageController::MeasurePageController(
    RibbonSetup* ribbon, SceneDocument* document, pcdv::render::ViewportLayoutWidget* views,
    AlgoJobRunner* runner, MetricsPanel* metrics, AlgorithmParamForm* form,
    StatusBarWidget* status, QHash<QString, pcdv::render::RenderObject*>* renderObjects,
    QObject* parent)
    : AlgorithmPageController(AlgorithmKind::Measure, ribbon, document, views, runner,
                              metrics, form, status, renderObjects, parent) {
    if (QAction* report = ribbon->action(QStringLiteral("measure.report"))) {
        connect(report, &QAction::triggered, this, &MeasurePageController::exportReport);
    }
}

void MeasurePageController::exportReport() {
    if (m_jobActive || m_runner->isRunning()) {
        emit statusMessage(QStringLiteral("推理任务进行中，请完成后再导出测量报告"));
        return;
    }
    // 会话级汇总：以最近一次测量结果所属输入为范围，收集该输入的全部 measure.* 结果；
    // 同一算法重复运行只保留最新一次，避免把历史重跑结果混入同一份报告。
    const SceneEntity* latestMeasure = nullptr;
    for (const QString& id : m_document->ids()) {
        const SceneEntity* e = m_document->find(id);
        if (e && e->kind == EntityKind::Result && e->algoId.startsWith(QStringLiteral("measure."))) {
            latestMeasure = e;
        }
    }
    if (!latestMeasure) {
        emit statusMessage(QStringLiteral("尚无测量结果：请先在测量页签执行一次测量推理"));
        return;
    }
    const QString inputId = latestMeasure->parentId;
    QStringList algoOrder;
    QHash<QString, const SceneEntity*> latestByAlgo;
    for (const QString& id : m_document->ids()) {
        const SceneEntity* e = m_document->find(id);
        if (!e || e->kind != EntityKind::Result || e->parentId != inputId) continue;
        if (!e->algoId.startsWith(QStringLiteral("measure."))) continue;
        if (!latestByAlgo.contains(e->algoId)) algoOrder.append(e->algoId);
        latestByAlgo.insert(e->algoId, e);
    }
    if (algoOrder.isEmpty()) {
        emit statusMessage(QStringLiteral("尚无测量结果：请先在测量页签执行一次测量推理"));
        return;
    }

    const QString dir = QStringLiteral("out/reports");
    if (!QDir().mkpath(dir)) {
        emit statusMessage(QStringLiteral("无法创建报告目录：") + dir);
        return;
    }
    const QString path = dir + QStringLiteral("/measure_") +
                         QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_hhmmss")) +
                         QStringLiteral(".json");

    QJsonArray results;
    QJsonArray algoIds;
    QJsonObject lastMetrics;
    QString lastAlgoId;
    QString lastMetricsText;
    for (const QString& algo : algoOrder) {
        const SceneEntity* e = latestByAlgo.value(algo);
        if (!e) continue;
        const QString metricsText = e->metricsJson;
        QJsonObject metricsObj;
        const QJsonDocument parsed = QJsonDocument::fromJson(metricsText.toUtf8());
        if (parsed.isObject()) metricsObj = parsed.object();
        QJsonObject item;
        item.insert(QStringLiteral("algorithm_id"), e->algoId);
        item.insert(QStringLiteral("entity_id"), e->id);
        item.insert(QStringLiteral("entity_name"), e->name);
        item.insert(QStringLiteral("metrics"), metricsObj);
        if (metricsObj.isEmpty()) item.insert(QStringLiteral("metrics_raw"), metricsText);
        results.append(item);
        algoIds.append(e->algoId);
        lastAlgoId = e->algoId;
        lastMetrics = metricsObj;
        lastMetricsText = metricsText;
    }

    const SceneEntity* input = m_document->find(inputId);
    QJsonObject inputObj;
    inputObj.insert(QStringLiteral("entity_id"), inputId);
    inputObj.insert(QStringLiteral("name"), input ? input->name : QString());

    QJsonObject report;
    report.insert(QStringLiteral("schema"), QStringLiteral("pcdv.measure.report/2"));
    report.insert(QStringLiteral("created_at"),
                  QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    report.insert(QStringLiteral("input"), inputObj);
    report.insert(QStringLiteral("algorithms_count"), results.size());
    report.insert(QStringLiteral("algorithm_ids"), algoIds);
    report.insert(QStringLiteral("results"), results);
    // 兼容旧读取方：保留最近一次算法结果镜像（与 results 最后一项一致）
    report.insert(QStringLiteral("algorithm_id"), lastAlgoId);
    report.insert(QStringLiteral("metrics"), lastMetrics);
    if (lastMetrics.isEmpty()) report.insert(QStringLiteral("metrics_raw"), lastMetricsText);

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit statusMessage(QStringLiteral("测量报告写入失败：") + path);
        return;
    }
    f.write(QJsonDocument(report).toJson(QJsonDocument::Indented));
    f.close();
    pcdv::Log::info(QStringLiteral("UI").toStdString(),
                    "测量报告已导出: " + path.toStdString() + "（" +
                        std::to_string(results.size()) + " 个算法结果）");
    emit statusMessage(QStringLiteral("已导出测量报告：") + path +
                       QStringLiteral("（%1 个算法结果）").arg(results.size()));
}

}  // namespace pcdv::app
