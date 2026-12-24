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
#include <QShortcut>
#include <QStackedWidget>
#include <SARibbonMainWindow.h>

class QDockWidget;
class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QTabWidget;

namespace pcdv::app {
class ViewportControlsWidget;
class RunHistoryPanel;
class CommandPalette;
class FeatureListPanel;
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
    /** 命令面板（Ctrl+K / Ctrl+Shift+P）；探针与自动化可直接打开并注入查询。 */
    void openCommandPalette();
    RunHistoryPanel* runHistoryPanel() const { return m_runHistoryPanel; }
    CommandPalette* commandPalette() const { return m_commandPalette; }

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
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
    void updateSceneStats();
    AlgorithmPageController* activeController() const;

    SceneDocument* m_document = nullptr;
    QDockWidget* m_treeDock = nullptr;
    QDockWidget* m_viewDock = nullptr;
    QDockWidget* m_propertiesDock = nullptr;
    QDockWidget* m_consoleDock = nullptr;
    QDockWidget* m_runHistoryDock = nullptr;
    RunHistoryPanel* m_runHistoryPanel = nullptr;
    QDockWidget* m_featureDock = nullptr;
    FeatureListPanel* m_featurePanel = nullptr;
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
