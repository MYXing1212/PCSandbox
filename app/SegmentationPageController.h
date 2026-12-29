#pragma once

/**
 * SegmentationPageController.h — 「智能分割」页签控制器。
 *
 * 串联：SegCanvasWidget（手势/叠加）↔ SegmentationPanel（参数/实例列表）↔ 引擎 segmentImage（DL + 传统）
 * ↔ SegOnnxRunner（ONNX 模型运行时）↔ 导出（io/SegmentationIO）↔ Ribbon 动作/下拉。
 * 交互约定：点/矩形/圆形/套索提示完成后自动分割；切换模型/辅助/参数后若已有结果则自动重算。
 */

#include "../common/ImageFrame.h"
#include "../common/ImageSegmentation.h"
#include "SegCanvasWidget.h"
#include "SegmentationPanel.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <memory>

namespace pcdv::app {

class RibbonSetup;
class StatusBarWidget;

class SegmentationPageController : public QObject {
    Q_OBJECT
public:
    SegmentationPageController(RibbonSetup* ribbon, SegCanvasWidget* canvas, SegmentationPanel* panel,
                               StatusBarWidget* status, QObject* parent = nullptr);

    // ---- 导入 ----
    bool importImageFile(const QString& path);
    bool importDepthRgbFiles(const QString& rgbPath, const QString& depthPath);
    bool loadSampleImage();
    bool importNextSample();

    // ---- 提示与执行 ----
    void addPointPrompt(const QPointF& imgPt, bool positive);
    void addRegionPrompt(const pcdv::seg::PromptRegion& region);
    void clearPrompts();
    void clearResult();
    void runSegmentation();
    void setTool(SegTool tool);
    SegTool tool() const { return m_tool; }

    // ---- 模型 / 选项 ----
    bool selectModel(const QString& id);
    bool selectAssist(const QString& id);
    void setFindSimilar(bool on);
    void setShowOverlay(bool on);
    pcdv::seg::SegOptions currentOptions() const;
    void populateCombos();

    // ---- 导出 ----
    QString exportPackage();
    bool exportToDir(const QString& dir, QString* err = nullptr);
    QString exportMask();
    bool exportMaskTo(const QString& path, QString* err = nullptr);
    QString exportOverlay();
    bool exportOverlayTo(const QString& path, QString* err = nullptr);

    // ---- 状态 ----
    const pcdv::seg::SegResult& result() const { return m_result; }
    const pcdv::seg::PromptSet& prompts() const { return m_prompts; }
    const std::shared_ptr<pcdv::ImageFrame>& frame() const { return m_frame; }
    SegCanvasWidget* canvas() const { return m_canvas; }
    SegmentationPanel* panel() const { return m_panel; }
    QJsonObject contextObject() const;
    QString statusLine() const;
    QString lastExportPath() const { return m_lastExport; }
    int selectedLabel() const { return m_selectedLabel; }
    void setSelectedLabel(int label);
    void setActive(bool active);
    bool autoRunEnabled() const { return m_autoRun; }
    void setAutoRunEnabled(bool on) { m_autoRun = on; }

signals:
    void statusMessage(const QString& text);
    /** 需要短暂停留提示（toast）的关键事件：导入/导出/失败/清除/显式执行。 */
    void toastMessage(const QString& text);
    void stateChanged();

private slots:
    void chooseAndImportImage();
    void chooseAndImportDepthRgb();
    void onModelComboChanged(int idx);
    void onAssistComboChanged(int idx);
    void onPanelOptionsChanged();
    void onPanelInstanceSelected(int label);
    void onPanelVisibilityChanged(int label, bool visible);
    void onPanelDisplayModeChanged(int mode);

private:
    void applyFrame(std::shared_ptr<pcdv::ImageFrame> frame);
    void updatePromptPanel();
    QString summaryTextFor(const pcdv::seg::SegResult& r) const;
    QString outRoot() const;
    QString samplesDir() const;
    QString timestamp() const;
    void autoRerun();
    pcdv::seg::SegMainModel selectedModel() const;
    pcdv::seg::SegAssist selectedAssist() const;
    void syncToolActions();
    void emitState() { emit stateChanged(); }

    RibbonSetup* m_ribbon = nullptr;
    SegCanvasWidget* m_canvas = nullptr;
    SegmentationPanel* m_panel = nullptr;
    StatusBarWidget* m_status = nullptr;

    std::shared_ptr<pcdv::ImageFrame> m_frame;
    pcdv::seg::PromptSet m_prompts;
    pcdv::seg::SegResult m_result;
    SegTool m_tool = SegTool::Point;
    bool m_findSimilar = true;
    bool m_showOverlay = true;
    bool m_autoRun = true;
    bool m_active = false;
    int m_selectedLabel = 0;
    int m_sampleCursor = 0;
    QString m_lastExport;
    bool m_populating = false;
};

}  // namespace pcdv::app
