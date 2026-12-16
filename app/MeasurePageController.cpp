#include "MeasurePageController.h"

#include "../common/Log.h"

#include <QAction>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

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
    const auto& result = m_runner->lastResult();
    const QString algoId = QString::fromStdString(result.algorithmId());
    if (!algoId.startsWith(QStringLiteral("measure."))) {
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
    const QString metricsText = QString::fromStdString(result.metricsJson());
    QJsonObject metricsObj;
    const QJsonDocument parsed = QJsonDocument::fromJson(metricsText.toUtf8());
    if (parsed.isObject()) metricsObj = parsed.object();
    QJsonObject report;
    report.insert(QStringLiteral("algorithm_id"), algoId);
    report.insert(QStringLiteral("created_at"),
                  QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    report.insert(QStringLiteral("metrics"), metricsObj);
    if (metricsObj.isEmpty()) report.insert(QStringLiteral("metrics_raw"), metricsText);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit statusMessage(QStringLiteral("测量报告写入失败：") + path);
        return;
    }
    f.write(QJsonDocument(report).toJson(QJsonDocument::Indented));
    f.close();
    pcdv::Log::info(QStringLiteral("UI").toStdString(), "测量报告已导出: " + path.toStdString());
    emit statusMessage(QStringLiteral("已导出测量报告：") + path);
}

}  // namespace pcdv::app
