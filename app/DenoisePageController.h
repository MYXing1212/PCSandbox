#pragma once

#include "AlgorithmPageController.h"

namespace pcdv::app {

/** 去噪页签：双视口 before/after + Chamfer/P2P 指标（MVP 单 SOTA + SOR 基线）。 */
class DenoisePageController : public AlgorithmPageController {
    Q_OBJECT
public:
    explicit DenoisePageController(RibbonSetup* ribbon, SceneDocument* document,
                                   pcdv::render::ViewportLayoutWidget* views,
                                   AlgoJobRunner* runner, MetricsPanel* metrics,
                                   AlgorithmParamForm* form, StatusBarWidget* status,
                                   QHash<QString, pcdv::render::RenderObject*>* renderObjects,
                                   QObject* parent = nullptr);

public slots:
    void toggleCompareView();
    void chooseTrainingSet();
    void addSyntheticNoise();
};

}  // namespace pcdv::app
