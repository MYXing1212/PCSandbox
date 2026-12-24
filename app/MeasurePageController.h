#pragma once

#include "AlgorithmPageController.h"

namespace pcdv::app {

class FeatureListPanel;

/** 测量页签：基元分割 / 尺寸测量 / 特征自动识别抽取 / OCCT 逆向建模结果入场景，
 *  特征列表面板联动高亮 + 导出测量报告（JSON）与 STEP。 */
class MeasurePageController : public AlgorithmPageController {
    Q_OBJECT
public:
    explicit MeasurePageController(RibbonSetup* ribbon, SceneDocument* document,
                                   pcdv::render::ViewportLayoutWidget* views,
                                   AlgoJobRunner* runner, MetricsPanel* metrics,
                                   AlgorithmParamForm* form, StatusBarWidget* status,
                                   QHash<QString, pcdv::render::RenderObject*>* renderObjects,
                                   FeatureListPanel* featurePanel = nullptr,
                                   QObject* parent = nullptr);

public slots:
    /** 一键特征抽取：切换到 measure.feature-extract 并执行（缺输入时取数据树选中点云/首个点云）。 */
    void extractFeatures();
    /** 一键逆向建模：切换到 measure.reverse-model 并执行（OCCT BRep → STEP + 预览点云）。 */
    void reverseModel();
    /** 将最近一次逆向建模写出的 STEP 复制到 out/exports/ 并校验 AP214 头。 */
    void exportStep();
    /** 会话级测量报告：汇总当前输入点云下各 measure.* 算法的最新结果（尺寸/基元/特征/逆向建模），
     *  写入 out/reports/measure_<时间戳>.json（含输入文件名、时间戳、results 与 feature_summary）。 */
    void exportReport();
    /** 算法结果入场景后：解析特征列表并刷新面板（仅 feature-extract / reverse-model 触发）。 */
    void onResultReady(const QString& entityId);

signals:
    /** 请求主窗口显示特征列表 Dock（特征结果产生时自动弹出）。 */
    void featurePanelRequested();

private:
    bool selectAlgo(const QString& algoId);
    bool ensureInput();
    QString latestReverseStepFile() const;

    FeatureListPanel* m_featurePanel = nullptr;
};

}  // namespace pcdv::app
