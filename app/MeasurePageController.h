#pragma once

#include "AlgorithmPageController.h"

namespace pcdv::app {

/** 测量页签：基元分割 / 尺寸测量结果入场景 + 导出测量报告（JSON）。 */
class MeasurePageController : public AlgorithmPageController {
    Q_OBJECT
public:
    explicit MeasurePageController(RibbonSetup* ribbon, SceneDocument* document,
                                   pcdv::render::ViewportLayoutWidget* views,
                                   AlgoJobRunner* runner, MetricsPanel* metrics,
                                   AlgorithmParamForm* form, StatusBarWidget* status,
                                   QHash<QString, pcdv::render::RenderObject*>* renderObjects,
                                   QObject* parent = nullptr);

public slots:
    /** 将最近一次测量任务的指标导出为 out/reports/measure_<时间戳>.json。 */
    void exportReport();
};

}  // namespace pcdv::app
