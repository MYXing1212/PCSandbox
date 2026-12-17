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
    /** 会话级测量报告：汇总当前输入点云下各 measure.* 算法的最新结果（尺寸/基元等），
     *  写入 out/reports/measure_<时间戳>.json（含输入文件名、时间戳与 results 数组）。 */
    void exportReport();
};

}  // namespace pcdv::app
