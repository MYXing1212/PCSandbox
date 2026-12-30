#include "DefectPageController.h"

#include "../common/Log.h"
#include "../io/PlyWriter.h"

#include <QAction>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QUuid>
#include <QVector>

namespace pcdv::app {

namespace {

struct DefectClass {
    int id = 0;
    QString name;
    QString color;
};

/** 定位可编辑类别表 models/defect.classes.json（A8：类别表不写死）。 */
QString classesJsonPath() {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates{
        QDir::currentPath() + QStringLiteral("/models/defect.classes.json"),
        appDir + QStringLiteral("/models/defect.classes.json"),
        appDir + QStringLiteral("/../models/defect.classes.json"),
        appDir + QStringLiteral("/../../models/defect.classes.json"),
        appDir + QStringLiteral("/../../../models/defect.classes.json")};
    for (const QString& c : candidates) {
        if (QFileInfo::exists(c)) return QFileInfo(c).canonicalFilePath();
    }
    return QString();
}

QVector<DefectClass> loadDefectClasses() {
    QVector<DefectClass> out;
    const QString path = classesJsonPath();
    if (path.isEmpty()) return out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return out;
    QJsonParseError perr{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) return out;
    const QJsonArray arr = doc.object().value(QStringLiteral("classes")).toArray();
    for (const auto& v : arr) {
        const QJsonObject o = v.toObject();
        DefectClass c;
        c.id = o.value(QStringLiteral("id")).toInt(static_cast<int>(out.size()));
        c.name = o.value(QStringLiteral("name")).toString();
        c.color = o.value(QStringLiteral("color")).toString();
        if (c.name.isEmpty()) c.name = QStringLiteral("类别 %1").arg(c.id);
        out.push_back(c);
    }
    return out;
}

}  // namespace

DefectPageController::DefectPageController(
    RibbonSetup* ribbon, SceneDocument* document, pcdv::render::ViewportLayoutWidget* views,
    AlgoJobRunner* runner, MetricsPanel* metrics, AlgorithmParamForm* form,
    StatusBarWidget* status, QHash<QString, pcdv::render::RenderObject*>* renderObjects,
    QObject* parent)
    : AlgorithmPageController(AlgorithmKind::Defect, ribbon, document, views, runner,
                              metrics, form, status, renderObjects, parent) {
    if (QAction* highlight = ribbon->action(QStringLiteral("defect.highlight"))) {
        connect(highlight, &QAction::triggered, this, &DefectPageController::setHighlight);
    }
    if (QAction* classes = ribbon->action(QStringLiteral("defect.classes"))) {
        connect(classes, &QAction::triggered, this, &DefectPageController::showClassLegend);
    }
    if (QAction* count = ribbon->action(QStringLiteral("defect.count"))) {
        connect(count, &QAction::triggered, this, &DefectPageController::showDefectCount);
    }
    if (QAction* reflow = ribbon->action(QStringLiteral("defect.reflow"))) {
        connect(reflow, &QAction::triggered, this, &DefectPageController::saveReflowSample);
    }
}

void DefectPageController::saveReflowSample() {
    const SceneEntity* e = m_document->find(m_document->selectedId());
    if (!e || !e->cloud || e->cloud->count() == 0) {
        emit statusMessage(QStringLiteral("请先在数据树选中一个点云结果作为回流样本"));
        return;
    }
    const QString dir = QStringLiteral("out/active_learning");
    if (!QDir().mkpath(dir)) {
        emit statusMessage(QStringLiteral("无法创建回流目录：") + dir);
        return;
    }
    const QString uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString base = dir + QStringLiteral("/") + uuid;
    std::string err;
    if (!pcdv::writePly((base + QStringLiteral(".ply")).toStdString(), *e->cloud, err)) {
        emit statusMessage(QStringLiteral("回流样本写入失败：") + QString::fromStdString(err));
        return;
    }
    QJsonObject meta;
    meta.insert(QStringLiteral("id"), uuid);
    meta.insert(QStringLiteral("created_at"),
                QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    meta.insert(QStringLiteral("source_entity"), e->id);
    meta.insert(QStringLiteral("algo_id"), e->algoId);
    meta.insert(QStringLiteral("points"), static_cast<qint64>(e->cloud->count()));
    meta.insert(QStringLiteral("ply"), uuid + QStringLiteral(".ply"));
    meta.insert(QStringLiteral("metrics"), e->metricsJson);
    QJsonObject hist;
    if (e->cloud->hasLabels()) {
        QHash<int, int> counts;
        for (uint8_t label : e->cloud->labels()) ++counts[static_cast<int>(label)];
        for (auto it = counts.constBegin(); it != counts.constEnd(); ++it)
            hist.insert(QString::number(it.key()), it.value());
    }
    meta.insert(QStringLiteral("labels_histogram"), hist);
    QFile jf(base + QStringLiteral(".json"));
    if (!jf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit statusMessage(QStringLiteral("回流元数据写入失败：") + base + QStringLiteral(".json"));
        return;
    }
    jf.write(QJsonDocument(meta).toJson(QJsonDocument::Indented));
    jf.close();
    pcdv::Log::info(QStringLiteral("UI").toStdString(),
                    "主动学习样本已回流: " + base.toStdString());
    emit statusMessage(QStringLiteral("已回流训练样本：") + base + QStringLiteral(".ply"));
}

void DefectPageController::showClassLegend() {
    const QVector<DefectClass> classes = loadDefectClasses();
    if (classes.isEmpty()) {
        const QString msg = QStringLiteral("未找到缺陷类别表 models/defect.classes.json，请确认文件存在且为合法 JSON");
        emit statusMessage(msg);
        QMessageBox::warning(nullptr, QStringLiteral("缺陷类别"), msg);
        return;
    }
    QString html = QStringLiteral("<table cellspacing='4'>");
    for (const DefectClass& c : classes) {
        const QString color = c.color.isEmpty() ? QStringLiteral("#B0B0B0") : c.color;
        html += QStringLiteral("<tr><td><span style='color:%1;'>■</span></td>"
                               "<td><b>%2</b></td><td>%3</td></tr>")
                    .arg(color).arg(c.id).arg(c.name.toHtmlEscaped());
    }
    html += QStringLiteral("</table><br/><span style='color:#9A9A9A;'>类别表来源：models/defect.classes.json（可编辑）</span>");
    QMessageBox::information(nullptr, QStringLiteral("缺陷类别"), html);
}

void DefectPageController::showDefectCount() {
    const SceneEntity* e = m_document->find(m_document->selectedId());
    if (!e || !e->cloud || !e->cloud->hasLabels()) {
        emit statusMessage(QStringLiteral("请先选中带逐点标签的缺陷检测结果"));
        return;
    }
    const auto& labels = e->cloud->labels();
    quint64 defects = 0;
    QHash<int, quint64> perClass;
    for (uint8_t label : labels) {
        if (label > 0) ++defects;
        ++perClass[static_cast<int>(label)];
    }
    const QVector<DefectClass> classes = loadDefectClasses();
    QStringList parts;
    if (!classes.isEmpty()) {
        for (const DefectClass& c : classes) {
            if (c.id == 0) continue;
            parts << QStringLiteral("%1 %2").arg(c.name).arg(perClass.value(c.id, 0));
        }
    } else {
        for (int id = 1; id <= 5; ++id) {
            parts << QStringLiteral("类别%1 %2").arg(id).arg(perClass.value(id, 0));
        }
    }
    emit statusMessage(QStringLiteral("缺陷点 %1 / 总点数 %2（%3）")
                           .arg(defects).arg(e->cloud->count()).arg(parts.join(QStringLiteral(" · "))));
}

void DefectPageController::setHighlight(bool on) {
    bool applied = false;
    for (auto* view : m_views->viewports()) {
        pcdv::render::RenderObject* obj = view->object();
        if (!obj || !obj->cloud().hasLabels()) continue;  // 原始输入点云没有标签，不强行分类着色
        obj->defectHighlight = on;
        obj->shading = pcdv::ShadingMode::Classify;
        obj->colorMap = pcdv::ColorMap::Qualitative8;
        view->update();
        applied = true;
    }
    if (!applied) {
        emit statusMessage(QStringLiteral("当前视口没有带标签的缺陷检测结果"));
        return;
    }
    emit statusMessage(on ? QStringLiteral("缺陷高亮已开启") : QStringLiteral("缺陷高亮已关闭"));
}

}  // namespace pcdv::app
