#include "RegisterPageController.h"

#include "../common/Log.h"
#include "../io/CsvExporter.h"

#include <QAction>
#include <QFile>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>

namespace pcdv::app {

RegisterPageController::RegisterPageController(
    RibbonSetup* ribbon, SceneDocument* document, pcdv::render::ViewportLayoutWidget* views,
    AlgoJobRunner* runner, MetricsPanel* metrics, AlgorithmParamForm* form,
    StatusBarWidget* status, QHash<QString, pcdv::render::RenderObject*>* renderObjects,
    QObject* parent)
    : AlgorithmPageController(AlgorithmKind::Register, ribbon, document, views, runner,
                              metrics, form, status, renderObjects, parent) {
    if (QAction* overlay = ribbon->action(QStringLiteral("overlay.register"))) {
        connect(overlay, &QAction::triggered, this, &RegisterPageController::setOverlay);
    }
    if (QAction* exportT = ribbon->action(QStringLiteral("transform.export"))) {
        connect(exportT, &QAction::triggered, this, &RegisterPageController::exportTransform);
    }
    if (QAction* source = ribbon->action(QStringLiteral("register.source"))) {
        connect(source, &QAction::triggered, this, &RegisterPageController::setSource);
    }
    if (QAction* target = ribbon->action(QStringLiteral("register.target"))) {
        connect(target, &QAction::triggered, this, &RegisterPageController::setTarget);
    }
}

void RegisterPageController::setSource() {
    const QString id = m_document->selectedId();
    if (id.isEmpty()) {
        emit statusMessage(QStringLiteral("请先在左侧数据树选中源点云"));
        return;
    }
    setInputEntity(id);
    emit statusMessage(QStringLiteral("源点云：") + id);
}

void RegisterPageController::setTarget() {
    const QString id = m_document->selectedId();
    if (id.isEmpty()) {
        emit statusMessage(QStringLiteral("请先在左侧数据树选中目标点云"));
        return;
    }
    setSecondaryEntity(id);
    emit statusMessage(QStringLiteral("目标点云：") + id);
}

void RegisterPageController::setOverlay(bool on) {
    for (auto* view : m_views->viewports()) {
        pcdv::render::RenderObject* obj = view->object();
        if (!obj) continue;
        // 红绿叠加：用同一 LUT 的定性 8 色表达两实体，视觉判定不写入导出数据。
        obj->colorMap = on ? pcdv::ColorMap::Qualitative8 : pcdv::ColorMap::Viridis;
        obj->shading = on ? pcdv::ShadingMode::Classify : pcdv::ShadingMode::ScalarLut;
    }
    pcdv::Log::info(QStringLiteral("UI").toStdString(), on ? "已开启叠加对比视图" : "已关闭叠加对比视图");
}

void RegisterPageController::exportTransform() {
    const QString path = QFileDialog::getSaveFileName(nullptr, QStringLiteral("导出 4×4 变换"),
                                                      QString(), QStringLiteral("JSON (*.json)"));
    if (path.isEmpty()) return;
    const pcdv::AlgorithmResult& r = m_runner->lastResult();
    QJsonObject root;
    QJsonArray m;
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) m.append(r.transform()(row, col));
    }
    root.insert(QStringLiteral("transform_row_major"), m);
    root.insert(QStringLiteral("algorithm_id"), QString::fromStdString(r.algorithmId()));
    QFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson());
        pcdv::Log::info(QStringLiteral("UI").toStdString(), "已导出 4×4 变换: " + path.toStdString());
    }
}

void RegisterPageController::checkScaleConsistency() {
    // GeoTransformer 基于 2.5cm 体素；尺度差异由后端 RegisterPreprocess 明示归一，
    // UI 只消费其 WARN，不在 UI 侧静默换算（AC-06）。此处保留扩展点。
}

}  // namespace pcdv::app
