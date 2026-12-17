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
}

namespace pcdv::app {

class MainWindow : public SARibbonMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    /** 命令行/最近文件/拖放共用入口：把路径直接交给文件页控制器导入。 */
    void importPath(const QString& path);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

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
    void updateSceneStats();
    AlgorithmPageController* activeController() const;

    SceneDocument* m_document = nullptr;
    QDockWidget* m_treeDock = nullptr;
    QDockWidget* m_propertiesDock = nullptr;
    QDockWidget* m_consoleDock = nullptr;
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
