#pragma once

/**
 * MainWindow.h — 四区布局装配 + 快捷键（架构 §2 / UIUX §5）。
 * main.cpp 只做装配；业务逻辑全部在各 Controller / 渲染器中。
 */

#include "AlgorithmPageController.h"
#include "DenoisePageController.h"
#include "DefectPageController.h"
#include "FilePageController.h"
#include "GpuStatusMonitor.h"
#include "MeasurePageController.h"
#include "RegisterPageController.h"

#include <QHash>
#include <QJsonObject>
#include <QShortcut>
#include <QStackedWidget>
#include <SARibbonMainWindow.h>

class QDockWidget;
class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QTabWidget;
class QLineEdit;
class QResizeEvent;

namespace pcdv::app {
class ViewportControlsWidget;
class RunHistoryPanel;
class CommandPalette;
class FeatureListPanel;
class AiAssistantPanel;
class SegCanvasWidget;
class SegmentationPanel;
class SegmentationPageController;
class WorkContextBar;
class ToastHost;
class ShortcutsPanel;
class DBTreeWidget;
}

namespace pcdv::app {

class MainWindow : public SARibbonMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    /** 命令行/最近文件/拖放共用入口：把路径直接交给文件页控制器导入。 */
    void importPath(const QString& path);

    /** 运行历史 Dock（默认隐藏，独立底部 Dock；Ctrl+H / 文件页「记录」Panel 打开）。 */
    void showRunHistory(bool show);
    /** 特征列表 Dock（底部 Dock 标签组，默认隐藏；测量页签「特征列表」开关 / 特征结果产生后自动显示）。 */
    void showFeatureDock(bool show);
    FeatureListPanel* featurePanel() const { return m_featurePanel; }
    /** AI 助手 Dock（右栏 320px，默认隐藏；文件页签「AI 助手」/ Ctrl+J 打开）。 */
    void showAiDock(bool show);
    AiAssistantPanel* aiAssistantPanel() const { return m_aiPanel; }
    /** 把当前工作区状态写成 JSON 快照（默认 out/ai/context.json），供 AI 内核与外部 MCP 读取。 */
    bool writeAiContext(const QString& path = QString());
    QJsonObject workspaceContext() const;
    /** 执行 AI 请求的界面类工具（ui_action / ui_select_entity / ui_capture_view / ui_set_params）。 */
    QJsonObject handleAiUiTool(const QString& tool, const QJsonObject& args);
    /** 快捷键与操作帮助浮层（F1 / Ctrl+/，非模态内嵌）。 */
    void openShortcuts();
    /** 轻提示（右上角 toast；不拦截鼠标，自动消失）。 */
    void showToast(const QString& text, const QString& level = QStringLiteral("auto"));
    /** 命令面板（Ctrl+K / Ctrl+Shift+P）；探针与自动化可直接打开并注入查询。 */
    void openCommandPalette();
    /** 智能分割页签控制器 / 画布 / 右栏面板（自检与巡检脚本可直接驱动）。 */
    SegmentationPageController* segmentationController() const { return m_segController; }
    SegCanvasWidget* segCanvas() const { return m_segCanvas; }
    SegmentationPanel* segPanel() const { return m_segPanel; }
    RunHistoryPanel* runHistoryPanel() const { return m_runHistoryPanel; }
    CommandPalette* commandPalette() const { return m_commandPalette; }

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void onTabChanged(int index);
    void onEntitySelected(const QString& id);
    void onBackendChanged(const QString& id);
    void onRenderSettingsChanged();
    void refreshBackendStatus();
    /** Console 展开/收起（Ctrl+` 与探针同走这一条真实路径）。 */
    void toggleConsole(bool expanded);

private:
    void setupDockLayout();
    void setupControllers();
    void setupShortcuts();
    void setupViewportControls();
    void setupWindowButtons();
    /** 改完渲染参数后显式请求重绘：QOpenGLWidget 不会自己跟着状态变化刷新。 */
    void repaintViewports();
    /** 特征实例高亮：entityId 对应结果对象的 label 高亮，其余对象/点压暗；label<=0 清除。 */
    void applyFeatureHighlight(const QString& entityId, int label);
    /** 自然语言/短指令文本 → 动作键（本地规则，供 Ribbon 指令框与 AI 离线回退共用）。 */
    void runCommandText(const QString& text);
    /** 状态变化后刷新 out/ai/context.json（文件小、开销低，让外部 MCP/CLI 看到实时工作区）。 */
    void refreshAiContextFile();
    /** 把工作区快照映射到顶部上下文条（数据集 / 算法 / 后端 / 最近运行）。 */
    void applyContextToBar(const QJsonObject& ctx);
    /** 浮层（toast / 快捷键帮助）随窗口尺寸重新定位。 */
    void layoutOverlays();
    void updateSceneStats();
    /** 分割画布覆盖层随 3D 视口尺寸同步（子控件铺满 m_views）。 */
    void syncSegCanvasGeometry();
    AlgorithmPageController* activeController() const;

    SceneDocument* m_document = nullptr;
    QDockWidget* m_treeDock = nullptr;
    DBTreeWidget* m_tree = nullptr;
    QLineEdit* m_treeFilter = nullptr;
    QDockWidget* m_viewDock = nullptr;
    QDockWidget* m_propertiesDock = nullptr;
    QDockWidget* m_consoleDock = nullptr;
    QDockWidget* m_runHistoryDock = nullptr;
    RunHistoryPanel* m_runHistoryPanel = nullptr;
    QDockWidget* m_featureDock = nullptr;
    FeatureListPanel* m_featurePanel = nullptr;
    QDockWidget* m_aiDock = nullptr;
    AiAssistantPanel* m_aiPanel = nullptr;
    SegCanvasWidget* m_segCanvas = nullptr;
    SegmentationPanel* m_segPanel = nullptr;
    SegmentationPageController* m_segController = nullptr;
    QWidget* m_central = nullptr;
    WorkContextBar* m_contextBar = nullptr;
    ToastHost* m_toastHost = nullptr;
    ShortcutsPanel* m_shortcutsPanel = nullptr;
    CommandPalette* m_commandPalette = nullptr;
    QStackedWidget* m_rightStack = nullptr;
    pcdv::render::ViewportLayoutWidget* m_views = nullptr;
    ViewportControlsWidget* m_viewportControls = nullptr;
    RibbonSetup* m_ribbon = nullptr;
    bool m_consoleExpanded = false;
    StatusBarWidget* m_status = nullptr;
    GpuStatusMonitor* m_gpuMonitor = nullptr;
    FilePageController* m_fileController = nullptr;
    DenoisePageController* m_denoiseController = nullptr;
    RegisterPageController* m_registerController = nullptr;
    DefectPageController* m_defectController = nullptr;
    MeasurePageController* m_measureController = nullptr;
    QHash<QString, pcdv::render::RenderObject*> m_renderObjects;
    QString m_backendId = QStringLiteral("ort");
};

}  // namespace pcdv::app
