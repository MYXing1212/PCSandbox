#pragma once

#include "AlgorithmPageController.h"

namespace pcdv::app {

/** 缺陷页签：逐点类别着色 + 缺陷高亮开关（800ms 功能性脉冲）+ 类别联动。 */
class DefectPageController : public AlgorithmPageController {
    Q_OBJECT
public:
    explicit DefectPageController(RibbonSetup* ribbon, SceneDocument* document,
                                  pcdv::render::ViewportLayoutWidget* views,
                                  AlgoJobRunner* runner, MetricsPanel* metrics,
                                  AlgorithmParamForm* form, StatusBarWidget* status,
                                  QHash<QString, pcdv::render::RenderObject*>* renderObjects,
                                  QObject* parent = nullptr);

public slots:
    void setHighlight(bool on);
    void showClassLegend();
    void showDefectCount();
    /** 主动学习样本回流：将选中点云导出为 out/active_learning/<uuid>.ply + 元数据 JSON。 */
    void saveReflowSample();
};

}  // namespace pcdv::app
