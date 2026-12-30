#include "MeasurePageController.h"

#include "FeatureListPanel.h"

#include "../common/Log.h"

#include <QAction>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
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
    FeatureListPanel* featurePanel, QObject* parent)
    : AlgorithmPageController(AlgorithmKind::Measure, ribbon, document, views, runner,
                              metrics, form, status, renderObjects, parent),
      m_featurePanel(featurePanel) {
    if (QAction* report = ribbon->action(QStringLiteral("measure.report"))) {
        connect(report, &QAction::triggered, this, &MeasurePageController::exportReport);
    }
    if (QAction* feat = ribbon->action(QStringLiteral("measure.features"))) {
        connect(feat, &QAction::triggered, this, &MeasurePageController::extractFeatures);
    }
    if (QAction* rev = ribbon->action(QStringLiteral("measure.reverse"))) {
        connect(rev, &QAction::triggered, this, &MeasurePageController::reverseModel);
    }
    if (QAction* step = ribbon->action(QStringLiteral("measure.stepExport"))) {
        connect(step, &QAction::triggered, this, &MeasurePageController::exportStep);
    }
    connect(this, &AlgorithmPageController::resultReady, this,
            &MeasurePageController::onResultReady);
}

bool MeasurePageController::selectAlgo(const QString& algoId) {
    QComboBox* combo = m_ribbon->algorithmCombo(QStringLiteral("measure"));
    if (!combo) return false;
    const int idx = combo->findData(algoId, Qt::UserRole);
    if (idx < 0) return false;
    if (idx != combo->currentIndex()) combo->setCurrentIndex(idx);  // 触发 onAlgoChanged 重建参数表单
    return true;
}

bool MeasurePageController::ensureInput() {
    const SceneEntity* cur = m_document->find(m_inputId);
    if (cur && cur->cloud) return true;
    // 优先数据树当前选中实体，其次首个点云实体（跳过深度图与无几何实体）。
    QString pick;
    const SceneEntity* sel = m_document->find(m_document->selectedId());
    if (sel && sel->cloud) {
        pick = sel->id;
    } else {
        for (const QString& id : m_document->ids()) {
            const SceneEntity* e = m_document->find(id);
            if (e && e->cloud && e->kind != EntityKind::Result) { pick = id; break; }
        }
    }
    if (pick.isEmpty()) return false;
    setInputEntity(pick);
    return true;
}

void MeasurePageController::extractFeatures() {
    if (m_jobActive || m_runner->isRunning()) {
        emit statusMessage(QStringLiteral("已有推理任务在运行，请等待完成或先中止"));
        return;
    }
    if (!selectAlgo(QStringLiteral("measure.feature-extract"))) {
        emit statusMessage(QStringLiteral("measure.feature-extract 不可用：请确认 pcdv_measure 插件已加载"));
        return;
    }
    if (!ensureInput()) {
        emit statusMessage(QStringLiteral("请先导入并选中一个点云实体，再执行特征抽取"));
        return;
    }
    execute();
}

void MeasurePageController::reverseModel() {
    if (m_jobActive || m_runner->isRunning()) {
        emit statusMessage(QStringLiteral("已有推理任务在运行，请等待完成或先中止"));
        return;
    }
    if (!selectAlgo(QStringLiteral("measure.reverse-model"))) {
        emit statusMessage(QStringLiteral("measure.reverse-model 不可用：请确认 pcdv_measure 插件已加载"));
        return;
    }
    if (!ensureInput()) {
        emit statusMessage(QStringLiteral("请先导入并选中一个点云实体，再执行逆向建模"));
        return;
    }
    execute();
}

void MeasurePageController::onResultReady(const QString& entityId) {
    if (!m_featurePanel) return;
    const SceneEntity* e = m_document->find(entityId);
    if (!e || e->metricsJson.isEmpty()) return;
    const bool featureAlgo = e->algoId == QStringLiteral("measure.feature-extract") ||
                             e->algoId == QStringLiteral("measure.reverse-model");
    if (!featureAlgo) return;
    QJsonParseError perr{};
    const QJsonDocument doc = QJsonDocument::fromJson(e->metricsJson.toUtf8(), &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) return;
    if (m_featurePanel->setResult(entityId, doc.object())) {
        emit featurePanelRequested();
        QString shortText;
        for (const auto& mv : doc.object().value(QStringLiteral("metrics")).toArray()) {
            const QJsonObject mo = mv.toObject();
            const QString k = mo.value(QStringLiteral("key")).toString();
            if (k == QStringLiteral("coverage"))
                shortText += QStringLiteral(" · 归属 %1%").arg(mo.value(QStringLiteral("value")).toDouble() * 100.0, 0, 'f', 1);
            else if (k == QStringLiteral("mean_confidence"))
                shortText += QStringLiteral(" · 均置信 %1").arg(mo.value(QStringLiteral("value")).toDouble(), 0, 'f', 2);
        }
        emit statusMessage(QStringLiteral("特征列表已更新（%1 行）%2")
                               .arg(m_featurePanel->rowCount()).arg(shortText));
    }
}

QString MeasurePageController::latestReverseStepFile() const {
    // 取最新一个逆向建模结果实体（按文档顺序后者优先），返回其 STEP 文件绝对/相对定位。
    const SceneEntity* latest = nullptr;
    for (const QString& id : m_document->ids()) {
        const SceneEntity* e = m_document->find(id);
        if (e && e->kind == EntityKind::Result &&
            e->algoId == QStringLiteral("measure.reverse-model"))
            latest = e;
    }
    if (!latest || latest->metricsJson.isEmpty()) return QString();
    const QJsonDocument doc = QJsonDocument::fromJson(latest->metricsJson.toUtf8());
    if (!doc.isObject()) return QString();
    const QJsonObject data = doc.object().value(QStringLiteral("data")).toObject();
    if (!data.value(QStringLiteral("step_written")).toBool(false)) return QString();
    const QString name = data.value(QStringLiteral("step_file")).toString(QStringLiteral("reverse_model.step"));
    // 默认作业目录 out/jobs（AlgoInvokeInput::jobDir）；兼容历史从 out/ 或绝对路径写出的情况。
    const QStringList candidates{
        QDir::current().filePath(QStringLiteral("out/jobs/") + name),
        QDir::current().filePath(QStringLiteral("out/") + name),
        name,
    };
    for (const QString& c : candidates) {
        if (QFileInfo::exists(c)) return QFileInfo(c).absoluteFilePath();
    }
    return QString();
}

void MeasurePageController::exportStep() {
    const QString src = latestReverseStepFile();
    if (src.isEmpty()) {
        emit statusMessage(QStringLiteral("尚无 STEP 可导出：请先执行「逆向建模」（measure.reverse-model，export_step=1）"));
        return;
    }
    const QString dir = QStringLiteral("out/exports");
    if (!QDir().mkpath(dir)) {
        emit statusMessage(QStringLiteral("无法创建导出目录：") + dir);
        return;
    }
    const QString dst = dir + QStringLiteral("/reverse_model_") +
                        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_hhmmss")) +
                        QStringLiteral(".step");
    QFile sf(src);
    bool isoOk = false;
    if (sf.open(QIODevice::ReadOnly)) {
        const QByteArray head = sf.peek(64);
        isoOk = head.contains("ISO-10303-21");
        sf.close();
    }
    if (!isoOk) {
        emit statusMessage(QStringLiteral("STEP 源文件无效（缺少 ISO-10303-21 头）：") + src);
        return;
    }
    if (QFileInfo::exists(dst)) QFile::remove(dst);
    if (!QFile::copy(src, dst)) {
        emit statusMessage(QStringLiteral("STEP 导出失败：无法复制到 ") + dst);
        return;
    }
    const qint64 bytes = QFileInfo(dst).size();
    pcdv::Log::info(QStringLiteral("UI").toStdString(),
                    "STEP 已导出: " + dst.toStdString() + "（" + std::to_string(bytes) + " 字节）");
    emit statusMessage(QStringLiteral("已导出 STEP：%1（%2 KB · AP214IS/MM）")
                           .arg(dst, QString::number(static_cast<double>(bytes) / 1024.0, 'f', 1)));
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
    // 特征 / 逆向建模摘要：从各结果 metrics.data 提取，汇总进报告顶层（便于下游直接消费）。
    QJsonObject featureSummary;
    QJsonObject reverseSummary;
    int lastFeatureCount = 0;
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

        const QJsonObject data = metricsObj.value(QStringLiteral("data")).toObject();
        const QJsonArray feats = data.value(QStringLiteral("features")).toArray();
        if (e->algoId == QStringLiteral("measure.feature-extract") && !feats.isEmpty()) {
            lastFeatureCount = static_cast<int>(feats.size());
            featureSummary = QJsonObject{
                {QStringLiteral("algorithm_id"), e->algoId},
                {QStringLiteral("entity_id"), e->id},
                {QStringLiteral("feature_count"), feats.size()},
                {QStringLiteral("source"), data.value(QStringLiteral("source")).toString()},
                {QStringLiteral("dl_used"), data.value(QStringLiteral("dl_used")).toBool(false)},
                {QStringLiteral("dl_completed_points"),
                 data.value(QStringLiteral("dl_completed_points")).toInt()},
                {QStringLiteral("device"), metricsObj.value(QStringLiteral("device")).toObject()},
                {QStringLiteral("features"), feats},
            };
        }
        if (e->algoId == QStringLiteral("measure.reverse-model")) {
            if (lastFeatureCount == 0) lastFeatureCount = static_cast<int>(feats.size());
            reverseSummary = QJsonObject{
                {QStringLiteral("algorithm_id"), e->algoId},
                {QStringLiteral("entity_id"), e->id},
                {QStringLiteral("step_written"), data.value(QStringLiteral("step_written")).toBool(false)},
                {QStringLiteral("step_file"), data.value(QStringLiteral("step_file")).toString()},
                {QStringLiteral("step_bytes"),
                 static_cast<qint64>(data.value(QStringLiteral("step_bytes")).toDouble())},
                {QStringLiteral("faces"), data.value(QStringLiteral("faces")).toInt()},
                {QStringLiteral("edges"), data.value(QStringLiteral("edges")).toInt()},
                {QStringLiteral("shells"), data.value(QStringLiteral("shells")).toInt()},
                {QStringLiteral("solids"), data.value(QStringLiteral("solids")).toInt()},
                {QStringLiteral("closed"), data.value(QStringLiteral("closed")).toBool(false)},
                {QStringLiteral("occt"), data.value(QStringLiteral("occt")).toString()},
                {QStringLiteral("feature_count"), feats.size()},
            };
        }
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
    // 迭代 5：特征抽取与逆向建模摘要（无对应结果时省略，保持 v2 兼容）。
    if (!featureSummary.isEmpty()) report.insert(QStringLiteral("feature_summary"), featureSummary);
    if (!reverseSummary.isEmpty()) report.insert(QStringLiteral("reverse_model"), reverseSummary);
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
    QString extra;
    if (featureSummary.isEmpty() == false || reverseSummary.isEmpty() == false) {
        extra = QStringLiteral("，含特征 %1 个").arg(lastFeatureCount);
        if (!reverseSummary.isEmpty())
            extra += QStringLiteral(" / STEP %1 字节").arg(
                static_cast<qint64>(reverseSummary.value(QStringLiteral("step_bytes")).toDouble()));
    }
    emit statusMessage(QStringLiteral("已导出测量报告：") + path +
                       QStringLiteral("（%1 个算法结果%2）").arg(results.size()).arg(extra));
}

}  // namespace pcdv::app
