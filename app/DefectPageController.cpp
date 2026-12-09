#include "DefectPageController.h"

#include <QAction>
#include <QMessageBox>

namespace pcdv::app {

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
}

void DefectPageController::showClassLegend() {
    QMessageBox::information(
        nullptr, QStringLiteral("缺陷类别"),
        QStringLiteral("0  OK（合格）\n1  凹坑\n2  划痕\n3  气泡\n4  异物\n5  边缘缺损"));
}

void DefectPageController::showDefectCount() {
    const SceneEntity* e = m_document->find(m_document->selectedId());
    if (!e || !e->cloud || !e->cloud->hasLabels()) {
        emit statusMessage(QStringLiteral("请先选中带逐点标签的缺陷检测结果"));
        return;
    }
    const auto& labels = e->cloud->labels();
    quint64 defects = 0;
    for (uint8_t label : labels) if (label > 0) ++defects;
    emit statusMessage(QStringLiteral("缺陷点 %1 / 总点数 %2（类别 1–5）")
                           .arg(defects).arg(e->cloud->count()));
}

void DefectPageController::setHighlight(bool on) {
    for (auto* view : m_views->viewports()) {
        if (pcdv::render::RenderObject* obj = view->object()) {
            obj->defectHighlight = on;
            obj->shading = pcdv::ShadingMode::Classify;
            obj->colorMap = pcdv::ColorMap::Qualitative8;
        }
    }
    emit statusMessage(on ? QStringLiteral("缺陷高亮已开启") : QStringLiteral("缺陷高亮已关闭"));
}

}  // namespace pcdv::app
