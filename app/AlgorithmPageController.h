#pragma once

/**
 * AlgorithmPageController.h — 三个算法页签共用的控制器基类。
 * 职责：算法下拉（运行时来自 pcdv_list_algorithms）→ 参数 schema 表单 →
 * 后端选择 → 异步执行 → 结果入 SceneDocument + 双视口 + L1/L2/L3 面板。
 */

#include "AlgorithmParamForm.h"
#include "BackendSelector.h"
#include "MetricsPanel.h"
#include "RibbonSetup.h"
#include "SceneDocument.h"
#include "StatusBarWidget.h"
#include "AlgoJobRunner.h"

#include "../renderer/RenderObject.h"
#include "../renderer/ViewportLayoutWidget.h"

#include <QHash>
#include <QObject>
#include <QString>

namespace pcdv::app {

enum class AlgorithmKind { Denoise, Register, Defect, Measure };

class AlgorithmPageController : public QObject {
    Q_OBJECT
public:
    AlgorithmPageController(AlgorithmKind kind, RibbonSetup* ribbon, SceneDocument* document,
                            pcdv::render::ViewportLayoutWidget* views, AlgoJobRunner* runner,
                            MetricsPanel* metrics, AlgorithmParamForm* form,
                            StatusBarWidget* status,
                            QHash<QString, pcdv::render::RenderObject*>* renderObjects,
                            QObject* parent = nullptr);

    void activate();
    QString currentAlgoId() const;
    void setInputEntity(const QString& id);
    void setSecondaryEntity(const QString& id);
    QString inputEntity() const { return m_inputId; }
    QString secondaryEntity() const { return m_secondaryId; }
    /** 当前页算法表单的参数值快照（供 AI 工作区上下文读取）。 */
    QJsonObject currentParams() const;
    /** 把参数写回当前页表单（AI 恢复快照 / ui_set_params）；返回实际写入字段数。 */
    int applyParams(const QJsonObject& values);

public slots:
    void onAlgoChanged();
    void execute();
    void abort();
    void onProgress(int percent, const QString& stage);
    void onFinished(bool ok, const QString& message);
    void showAlgorithmInfo();
    void showParamsHint();
    void showMetricsHint();
    /** 通用 GT 通道（UX-02）：把数据树当前选中、带逐点标签的点云绑定为 secondary GT 实体。 */
    void bindGt();

signals:
    void statusMessage(const QString& text);
    void resultReady(const QString& entityId);

protected:
    QString kindKey() const;
    AlgorithmKind m_kind;
    RibbonSetup* m_ribbon = nullptr;
    SceneDocument* m_document = nullptr;
    pcdv::render::ViewportLayoutWidget* m_views = nullptr;
    AlgoJobRunner* m_runner = nullptr;
    MetricsPanel* m_metrics = nullptr;
    AlgorithmParamForm* m_form = nullptr;
    StatusBarWidget* m_status = nullptr;
    QHash<QString, pcdv::render::RenderObject*>* m_renderObjects = nullptr;
    QString m_inputId;
    QString m_secondaryId;
    /** 最近一次非当前输入的输入实体：若 tree 选中 GT 时连带把输入换成了 GT，绑定后可回滚输入。 */
    QString m_lastInputId;
    /** 三页签共享同一个 AlgoJobRunner，其 progress/finished 会广播给全部控制器。
     *  只有发起任务的控制器（owner）才允许消费进度与结果，避免一次推理三倍落库。 */
    bool m_jobActive = false;
};

}  // namespace pcdv::app
