#pragma once

#include "AlgorithmPageController.h"

namespace pcdv::app {

/** 配准页签：源/目标槽位 + 尺度归一明示 + 4×4 导出 + 红绿叠加。 */
class RegisterPageController : public AlgorithmPageController {
    Q_OBJECT
public:
    explicit RegisterPageController(RibbonSetup* ribbon, SceneDocument* document,
                                    pcdv::render::ViewportLayoutWidget* views,
                                    AlgoJobRunner* runner, MetricsPanel* metrics,
                                    AlgorithmParamForm* form, StatusBarWidget* status,
                                    QHash<QString, pcdv::render::RenderObject*>* renderObjects,
                                    QObject* parent = nullptr);

public slots:
    void setOverlay(bool on);
    void setSource();
    void setTarget();
    void exportTransform();
    void checkScaleConsistency();
    void toggleCompareView();
};

}  // namespace pcdv::app
