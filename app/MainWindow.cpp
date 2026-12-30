#include "MainWindow.h"

#include "../algo_sdk/ProviderRegistry.h"
#include "../common/CommandIntent.h"
#include "../common/Log.h"
#include "AiAssistantPanel.h"
#include "BackendStatusSource.h"
#include "CommandPalette.h"
#include "ConsoleWidget.h"
#include "FeatureListPanel.h"
#include "RunHistoryPanel.h"
#include "SegCanvasWidget.h"
#include "SegmentationPageController.h"
#include "SegmentationPanel.h"
#include "DBTreeWidget.h"
#include "Icons.h"
#include "MetricsPanel.h"
#include "PropertiesPanel.h"
#include "StatusBarWidget.h"
#include "ShortcutsPanel.h"
#include "ThemeManager.h"
#include "ToastHost.h"
#include "ViewportControlsWidget.h"
#include "WorkContextBar.h"

#include "../renderer/ViewportLayoutWidget.h"

#include <QAction>
#include <QAbstractButton>
#include <SARibbonBar.h>
#include <SARibbonSystemButtonBar.h>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMimeData>
#include <QPixmap>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QStringList>
#include <QUrl>
#include <QVBoxLayout>

namespace pcdv::app {

namespace {

/** 只接受本平台支持的本地点云后缀，忽略目录与其它拖入内容。 */
QStringList supportedDropPaths(const QMimeData* mime) {
    static const QStringList kSupported{
        QStringLiteral("ply"), QStringLiteral("pcd"), QStringLiteral("las"),
        QStringLiteral("laz"), QStringLiteral("obj"), QStringLiteral("stl"),
        QStringLiteral("txt"), QStringLiteral("asc"), QStringLiteral("xyz"),
        QStringLiteral("png"), QStringLiteral("tif"), QStringLiteral("tiff")};
    QStringList paths;
    if (!mime || !mime->hasUrls()) return paths;
    for (const QUrl& url : mime->urls()) {
        if (!url.isLocalFile()) continue;
        const QString path = url.toLocalFile();
        if (kSupported.contains(QFileInfo(path).suffix().toLower())) paths << path;
    }
    return paths;
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : SARibbonMainWindow(parent) {
    setWindowTitle(QStringLiteral("鉴云 CloudSentry · 点云算法验证平台"));
    setAcceptDrops(true);
    setWindowIcon(Icons::get(QStringLiteral("point-cloud"),
                             Icons::size(QStringLiteral("icon-standalone")),
                             QStringLiteral("accent")));
    resize(1600, 960);
    ThemeManager::instance().applyToApplication();

    m_document = new SceneDocument(this);
    m_views = new pcdv::render::ViewportLayoutWidget(this);
    m_views->applyHudStyle(ThemeManager::instance().hudStyle());
    m_views->applyRendererPalette(ThemeManager::instance().rendererPalette());
    // 中央区 = 工作上下文条（28px）+ 视口：数据集 / 算法 / 后端 / 最近运行常驻可见；
    // 浮层（toast / 快捷键帮助）挂在这个容器上按窗口尺寸定位，不遮挡 Ribbon 与停靠栏。
    m_central = new QWidget(this);
    m_central->setObjectName(QStringLiteral("centralContainer"));
    auto* centralLay = new QVBoxLayout(m_central);
    centralLay->setContentsMargins(0, 0, 0, 0);
    centralLay->setSpacing(0);
    m_contextBar = new WorkContextBar(m_central);
    centralLay->addWidget(m_contextBar);
    centralLay->addWidget(m_views, 1);
    setCentralWidget(m_central);
    m_toastHost = new ToastHost(m_central);
    m_shortcutsPanel = new ShortcutsPanel(m_central);
    m_shortcutsPanel->hide();

    m_ribbon = new RibbonSetup(ribbonBar(), this);
    m_status = new StatusBarWidget(this);
    setStatusBar(m_status);
    m_gpuMonitor = new GpuStatusMonitor(this);

    setupDockLayout();
    // 视口悬浮控件必须在 setupControllers 之前装配：createRenderControls 会创建
    // shadingCombo/colorMapCombo/pointSizeSlider 等，setupControllers 要连接它们。
    setupViewportControls();
    setupWindowButtons();
    setupControllers();
    setupShortcuts();

    connect(m_ribbon, &RibbonSetup::tabChanged, this, &MainWindow::onTabChanged);
    connect(m_ribbon, &RibbonSetup::backendChanged, this, &MainWindow::onBackendChanged);
    refreshBackendStatus();
    m_gpuMonitor->start();
    onTabChanged(0);
    updateSceneStats();
    layoutOverlays();
}

MainWindow::~MainWindow() {
    m_gpuMonitor->stop();
    qDeleteAll(m_renderObjects);
    m_renderObjects.clear();
}

void MainWindow::importPath(const QString& path) {
    if (m_fileController && !path.isEmpty()) m_fileController->importPath(path);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!event) return;
    if (!supportedDropPaths(event->mimeData()).isEmpty()) {
        m_status->setModeText(QStringLiteral("放开以导入"));
        event->acceptProposedAction();
        return;
    }
    SARibbonMainWindow::dragEnterEvent(event);
}

void MainWindow::dragMoveEvent(QDragMoveEvent* event) {
    if (!event) return;
    if (!supportedDropPaths(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
        return;
    }
    SARibbonMainWindow::dragMoveEvent(event);
}

void MainWindow::dropEvent(QDropEvent* event) {
    if (!event) return;
    const QStringList paths = supportedDropPaths(event->mimeData());
    if (!paths.isEmpty()) {
        event->acceptProposedAction();
        m_fileController->importPaths(paths);
        return;
    }
    SARibbonMainWindow::dropEvent(event);
}

void MainWindow::updateSceneStats() {
    if (!m_status || !m_document) return;
    quint64 points = 0;
    int entities = 0;
    const QVector<QString> ids = m_document->ids();
    for (const QString& id : ids) {
        const SceneEntity* entity = m_document->find(id);
        if (!entity) continue;
        ++entities;
        if (entity->cloud) points += entity->cloud->count();
    }
    // 平台只渲染点云/LOD，无三角面实体；面数固定 0。
    m_status->setSceneStats(points, 0, entities);
}

void MainWindow::setupDockLayout() {
    const ThemeTokens& t = ThemeTokens::instance();
    m_tree = new DBTreeWidget(m_document, this);
    auto* treePane = new QWidget(this);
    treePane->setObjectName(QStringLiteral("dbTreePane"));
    auto* treeLay = new QVBoxLayout(treePane);
    treeLay->setContentsMargins(0, 0, 0, 0);
    treeLay->setSpacing(0);
    // 数据树工具条：名称筛选（工业数据树实体一多就靠搜索定位）。
    auto* filterBar = new QWidget(treePane);
    filterBar->setObjectName(QStringLiteral("dbTreeFilterBar"));
    auto* filterLay = new QHBoxLayout(filterBar);
    filterLay->setContentsMargins(6, 4, 6, 4);
    filterLay->setSpacing(4);
    m_treeFilter = new QLineEdit(filterBar);
    m_treeFilter->setObjectName(QStringLiteral("dbTreeFilter"));
    m_treeFilter->setPlaceholderText(QStringLiteral("筛选名称…"));
    m_treeFilter->setToolTip(QStringLiteral("按名称筛选数据树实体；右侧眼睛图标切换显示/隐藏"));
    m_treeFilter->setClearButtonEnabled(true);
    m_treeFilter->addAction(Icons::get(QStringLiteral("scan-search"), 16, QStringLiteral("muted")),
                            QLineEdit::LeadingPosition);
    m_treeFilter->setStyleSheet(QStringLiteral(
        "QLineEdit { background:%1; color:%2; border: 1px solid %3; border-radius:%4; padding: 3px 4px;"
        " font-size:12px; }"
        "QLineEdit:focus { border-color:%5; }")
                                    .arg(t.value(QStringLiteral("bg")), t.value(QStringLiteral("fg")),
                                         t.value(QStringLiteral("border-soft")),
                                         t.value(QStringLiteral("radius-sm")),
                                         t.value(QStringLiteral("accent"))));
    filterLay->addWidget(m_treeFilter);
    treeLay->addWidget(filterBar);
    treeLay->addWidget(m_tree, 1);
    m_treeDock = new QDockWidget(QStringLiteral("数据树"), this);
    m_treeDock->setObjectName(QStringLiteral("dbTreeDock"));
    m_treeDock->setWidget(treePane);
    addDockWidget(Qt::LeftDockWidgetArea, m_treeDock);
    m_treeDock->setFixedWidth(static_cast<int>(t.number(QStringLiteral("db-tree-width"))));
    connect(m_treeFilter, &QLineEdit::textChanged, this,
            [this](const QString& text) { if (m_tree) m_tree->setFilter(text); });

    auto* properties = new PropertiesPanel(m_document, this);
    auto* algorithmStack = new QWidget(this);
    auto* algorithmLayout = new QVBoxLayout(algorithmStack);
    auto* form = new AlgorithmParamForm(algorithmStack);
    auto* metrics = new MetricsPanel(algorithmStack);
    algorithmLayout->addWidget(form, 1);
    algorithmLayout->addWidget(metrics, 2);
    algorithmStack->setLayout(algorithmLayout);
    m_rightStack = new QStackedWidget(this);
    m_rightStack->addWidget(properties);
    m_rightStack->addWidget(algorithmStack);
    // 智能分割页签右栏（第 3 页，切到第 6 页签时显示；参数/实例列表/导出提示）。
    m_segPanel = new SegmentationPanel(m_rightStack);
    m_rightStack->addWidget(m_segPanel);
    // 智能分割画布：覆盖在 3D 视口上的子控件（仅第 6 页签可见），尺寸随 m_views 同步。
    m_segCanvas = new SegCanvasWidget(m_views);
    m_segCanvas->setObjectName(QStringLiteral("segCanvas"));
    m_segCanvas->setVisible(false);
    m_views->installEventFilter(this);
    // 右栏内容（属性表 / 参数表单 / 指标卡片）高度随选中实体与算法变化：
    // 之前直接把 QStackedWidget 塞进 QDockWidget，参数一多（如基元分割 5 个参数）
    // 面板最小高度就把 1440 的主窗口顶到 1574，窗口"自己长高"且视口被挤变形。
    // 套一层无边框滚动区，内容超出时滚动而不是撑大窗口。
    auto* rightScroll = new QScrollArea(this);
    rightScroll->setObjectName(QStringLiteral("propertiesScroll"));
    rightScroll->setWidgetResizable(true);
    rightScroll->setFrameShape(QFrame::NoFrame);
    rightScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rightScroll->setWidget(m_rightStack);
    m_propertiesDock = new QDockWidget(QStringLiteral("属性 / 算法参数"), this);
    m_propertiesDock->setObjectName(QStringLiteral("propertiesDock"));
    m_propertiesDock->setWidget(rightScroll);
    addDockWidget(Qt::RightDockWidgetArea, m_propertiesDock);
    m_propertiesDock->setFixedWidth(static_cast<int>(t.number(QStringLiteral("property-panel-width"))));

    // 特征列表 Dock（迭代 5）：停靠在右栏下半区（与属性/算法参数上下分栏，同宽 320），
    // 不再浮在视口上、也不与 Console 争底部横向宽度；默认隐藏，测量页签「特征列表」或
    // 特征抽取/逆向建模产出结果后自动显示。宽度与右栏一致，避免窄表格把主窗口顶宽。
    m_featurePanel = new FeatureListPanel(this);
    m_featureDock = new QDockWidget(QStringLiteral("特征列表"), this);
    m_featureDock->setObjectName(QStringLiteral("featureListDock"));
    m_featureDock->setWidget(m_featurePanel);
    addDockWidget(Qt::RightDockWidgetArea, m_featureDock);
    splitDockWidget(m_propertiesDock, m_featureDock, Qt::Vertical);
    m_featureDock->setFixedWidth(static_cast<int>(t.number(QStringLiteral("property-panel-width"))));
    m_featureDock->hide();
    if (QAction* toggle = m_ribbon->action(QStringLiteral("measure.featureList"))) {
        connect(toggle, &QAction::toggled, m_featureDock, &QDockWidget::setVisible);
        connect(m_featureDock, &QDockWidget::visibilityChanged, this,
                [this, toggle](bool visible) {
                    if (!visible || !m_featureDock || m_featureDock->isHidden()) {
                        const QSignalBlocker block(toggle);
                        toggle->setChecked(visible);
                    }
                });
    }

    // AI 助手 Dock（v1.5）：停靠在属性栏右侧（右栏横向分栏，同宽 320），默认隐藏；
    // 文件页签「AI 助手」/ Ctrl+J 打开。模型配置、多会话、工具调用与写审批都在面板内完成。
    m_aiPanel = new AiAssistantPanel(this);
    m_aiDock = new QDockWidget(QStringLiteral("AI 助手  ·  Ctrl+J"), this);
    m_aiDock->setObjectName(QStringLiteral("aiAssistantDock"));
    m_aiDock->setWidget(m_aiPanel);
    addDockWidget(Qt::RightDockWidgetArea, m_aiDock);
    splitDockWidget(m_propertiesDock, m_aiDock, Qt::Horizontal);
    m_aiDock->setFixedWidth(static_cast<int>(t.number(QStringLiteral("property-panel-width"))));
    m_aiDock->hide();
    if (QAction* toggle = m_ribbon->action(QStringLiteral("ai.assistant"))) {
        connect(toggle, &QAction::toggled, this, &MainWindow::showAiDock);
        connect(m_aiDock, &QDockWidget::visibilityChanged, this, [this, toggle](bool visible) {
            if (!visible || !m_aiDock || m_aiDock->isHidden()) {
                const QSignalBlocker block(toggle);
                toggle->setChecked(visible);
            }
        });
    }

    auto* console = new ConsoleWidget(this);
    m_consoleDock = new QDockWidget(QStringLiteral("Console  ·  Ctrl+` 展开"), this);
    m_consoleDock->setObjectName(QStringLiteral("consoleDock"));
    m_consoleDock->setWidget(console);
    addDockWidget(Qt::BottomDockWidgetArea, m_consoleDock);
    // 默认收起：工业软件视口优先，仅保留标题栏高度；Ctrl+` 展开完整日志。
    m_consoleDock->setFixedHeight(static_cast<int>(t.number(QStringLiteral("console-collapsed-height"))));
    m_consoleExpanded = false;

    // 运行历史 Dock（v1.3 迭代 2）：独立底部 Dock、默认隐藏（不与 Console 合并页签，不碰其折叠逻辑）。
    m_runHistoryPanel = new RunHistoryPanel(this);
    m_runHistoryDock = new QDockWidget(QStringLiteral("运行记录  ·  Ctrl+H"), this);
    m_runHistoryDock->setObjectName(QStringLiteral("runHistoryDock"));
    m_runHistoryDock->setWidget(m_runHistoryPanel);
    addDockWidget(Qt::BottomDockWidgetArea, m_runHistoryDock);
    const double histH = t.number(QStringLiteral("run-history-panel-height"));
    m_runHistoryDock->setFixedHeight(static_cast<int>(histH > 0 ? histH : 320));
    m_runHistoryDock->hide();

    connect(m_tree, &DBTreeWidget::entitySelected, this, &MainWindow::onEntitySelected);
    m_propertiesDock->findChild<PropertiesPanel*>()->setVisible(true);
}

void MainWindow::setupViewportControls() {
    // 视图/显示控制停靠在左侧 Dock 列（数据树下方）：占布局空间、不叠在 GL 视口上，
    // 窗口变矮时由 QScrollArea 纵向滚动，不再出现"悬浮面板遮住点云/控件被裁切"。
    m_viewDock = new QDockWidget(QStringLiteral("视图与显示"), this);
    m_viewDock->setObjectName(QStringLiteral("viewControlDock"));
    m_viewportControls = new ViewportControlsWidget(m_ribbon);
    m_viewportControls->setObjectName(QStringLiteral("viewportControls"));

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("viewControlScroll"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(m_viewportControls);
    m_viewDock->setWidget(scroll);

    if (m_treeDock) {
        addDockWidget(Qt::LeftDockWidgetArea, m_viewDock);
        splitDockWidget(m_treeDock, m_viewDock, Qt::Vertical);
        resizeDocks({m_treeDock, m_viewDock}, {250, 440}, Qt::Vertical);
    } else {
        addDockWidget(Qt::LeftDockWidgetArea, m_viewDock);
    }

    // Ribbon 开关（文件 → 记录 → 视图面板）：决定侧栏是否占用左侧空间。
    if (QAction* toggle = m_ribbon->action(QStringLiteral("view.dock"))) {
        toggle->setChecked(true);
        connect(toggle, &QAction::toggled, m_viewDock, &QDockWidget::setVisible);
        connect(m_viewDock, &QDockWidget::visibilityChanged, this, [this, toggle](bool visible) {
            if (!visible || !m_viewDock || m_viewDock->isHidden()) {
                const QSignalBlocker block(toggle);
                toggle->setChecked(visible);
            }
        });
    }
}

/**
 * 标题栏右上角的最小化/最大化/关闭按钮由 SARibbonSystemButtonBar 自绘。
 * 它的图标走 Qt 风格内置图元，在深色主题下几乎不可见（实测只剩一块浅蓝方块，
 * 三个按钮互相糊在一起）。这里显式换成 Lucide 线性图标并统一尺寸，
 * 让按钮在任何主题下都有清晰可辨的图形。
 */
void MainWindow::setupWindowButtons() {
    SARibbonSystemButtonBar* bar = windowButtonBar();
    if (!bar) return;
    const ThemeTokens& t = ThemeTokens::instance();
    const int size = Icons::size(QStringLiteral("icon-inline"));
    // 三按钮等宽（46）才显得像 Windows 标题栏；宽度不一致时视觉重心会歪。
    const int btnW = 46;
    struct Spec { QAbstractButton* btn; const char* icon; const char* tip; };
    const Spec specs[] = {
        {bar->minimizeButton(), "minus", "最小化"},
        {bar->maximizeButton(), "square", "最大化 / 还原"},
        {bar->closeButton(), "x", "关闭"},
    };
    for (const Spec& s : specs) {
        if (!s.btn) continue;
        s.btn->setIcon(Icons::get(QString::fromLatin1(s.icon), size, QStringLiteral("fg")));
        s.btn->setIconSize(QSize(size, size));
        s.btn->setToolTip(QString::fromUtf8(s.tip));
        s.btn->setCursor(Qt::ArrowCursor);
        s.btn->setFixedWidth(btnW);
        s.btn->setStyleSheet(QStringLiteral(
            "QAbstractButton { background: transparent; border: 0; padding: 4px 0; }"
            "QAbstractButton:hover { background: %1; }"
            "QAbstractButton:pressed { background: %2; }")
            .arg(t.value(QStringLiteral("surface-warm")),
                 t.value(QStringLiteral("surface"))));
    }
    if (bar->closeButton()) {
        bar->closeButton()->setStyleSheet(QStringLiteral(
            "QAbstractButton { background: transparent; border: 0; padding: 4px 0; }"
            "QAbstractButton:hover { background: #C42B1C; }"
            "QAbstractButton:pressed { background: #9E2216; }"));
    }
}

void MainWindow::toggleConsole(bool expanded) {
    if (!m_consoleDock) return;
    m_consoleExpanded = expanded;
    const ThemeTokens& t = ThemeTokens::instance();
    const QString token = expanded ? QStringLiteral("console-height")
                                   : QStringLiteral("console-collapsed-height");
    m_consoleDock->setFixedHeight(static_cast<int>(t.number(token)));
    m_consoleDock->setWindowTitle(expanded ? QStringLiteral("Console  ·  Ctrl+` 收起")
                                           : QStringLiteral("Console  ·  Ctrl+` 展开"));
}

void MainWindow::setupControllers() {
    auto* form = m_propertiesDock->findChild<AlgorithmParamForm*>();
    auto* metrics = m_propertiesDock->findChild<MetricsPanel*>();
    // 三个算法页签共享一个 AlgoJobRunner（同时最多一个任务）。
    auto* runner = new AlgoJobRunner(m_document, this);
    m_fileController = new FilePageController(m_ribbon, m_document, m_views, m_status,
                                              &m_renderObjects, this);
    // run.json.session_id 与 CSV run_id 列同值（会话级批次号）。
    runner->setSessionId(m_fileController->sessionId());
    if (QAction* a = m_ribbon->action(QStringLiteral("record.history"))) {
        connect(a, &QAction::triggered, this, [this]() {
            showRunHistory(!m_runHistoryDock->isVisible());
        });
    }
    if (QAction* a = m_ribbon->action(QStringLiteral("record.compare"))) {
        connect(a, &QAction::triggered, this, [this]() {
            showRunHistory(true);
            if (m_runHistoryPanel) m_runHistoryPanel->compareLatestPair();
        });
    }
    m_denoiseController = new DenoisePageController(m_ribbon, m_document, m_views, runner,
                                                    metrics, form, m_status, &m_renderObjects, this);
    m_registerController = new RegisterPageController(m_ribbon, m_document, m_views, runner,
                                                      metrics, form, m_status, &m_renderObjects, this);
    m_defectController = new DefectPageController(m_ribbon, m_document, m_views, runner,
                                                  metrics, form, m_status, &m_renderObjects, this);
    m_measureController = new MeasurePageController(m_ribbon, m_document, m_views, runner,
                                                    metrics, form, m_status, &m_renderObjects,
                                                    m_featurePanel, this);
    // 特征列表 ↔ 视口高亮联动：选中行高亮对应 label，其余点压暗；清除恢复。
    if (m_featurePanel) {
        connect(m_featurePanel, &FeatureListPanel::featureSelected, this,
                [this](int label, const QString& entityId) {
                    applyFeatureHighlight(entityId, label);
                    m_status->setModeText(QStringLiteral("已高亮特征标签 #%1（其余点压暗，「清除高亮」恢复）")
                                              .arg(label));
                });
        connect(m_featurePanel, &FeatureListPanel::highlightCleared, this, [this]() {
            applyFeatureHighlight(QString(), 0);
            m_status->setModeText(QStringLiteral("已清除特征高亮"));
        });
    }
    connect(m_measureController, &MeasurePageController::featurePanelRequested, this,
            [this]() { showFeatureDock(true); });

    // 智能分割页签（v1.7）：DL 模型（PromptUNet/PromptASPP/SaliencyNet）+ 传统方法（图割/区域生长/分水岭）
    // + 传统辅助（引导滤波/区域生长/分水岭/图割融合/DeepRefine），画布覆盖 3D 视口。
    m_segController = new SegmentationPageController(m_ribbon, m_segCanvas, m_segPanel, m_status, this);
    connect(m_segController, &SegmentationPageController::statusMessage,
            m_status, &StatusBarWidget::setModeText);
    connect(m_segController, &SegmentationPageController::toastMessage, this,
            [this](const QString& text) { if (m_toastHost) m_toastHost->showMessage(text); });
    connect(m_segController, &SegmentationPageController::stateChanged, this,
            [this]() { refreshAiContextFile(); });

    // AI 助手（v1.5）：面板 ↔ 主窗口。上下文提供实时工作区快照；界面类工具由 handleAiUiTool 执行；
    // 内核不可用时回退本地离线指令（CommandIntent）。
    if (m_aiPanel) {
        m_aiPanel->setContextProvider([this]() { return workspaceContext(); });
        m_aiPanel->setUiToolHandler(
            [this](const QString& tool, const QJsonObject& args) { return handleAiUiTool(tool, args); });
        connect(m_aiPanel, &AiAssistantPanel::statusHint, this,
                [this](const QString& msg) { m_status->setModeText(msg); });
        connect(m_aiPanel, &AiAssistantPanel::fallbackCommand, this,
                [this](const QString& text) { runCommandText(text); });
    }

    // 导入完成后再灌一次渲染设置：新对象默认值可能与 Ribbon 当前选中项不一致
    // （着色模式/色带/点大小），不补这一步就会出现"界面说 RGB、画面按 LUT 近黑"。
    connect(m_fileController, &FilePageController::importFinished, this,
            [this](bool ok) { if (ok) onRenderSettingsChanged(); });
    connect(m_gpuMonitor, &GpuStatusMonitor::updated, m_status, &StatusBarWidget::setGpu);
    connect(m_views, &pcdv::render::ViewportLayoutWidget::fpsChanged,
            m_status, &StatusBarWidget::setFps);
    connect(m_views, &pcdv::render::ViewportLayoutWidget::cursorWorldChanged,
            m_status, &StatusBarWidget::setCursorWorld);
    // 3D 右键菜单只发语义键，由主窗口统一转发到 Ribbon action，避免渲染层反向依赖 app。
    for (pcdv::render::GlViewportWidget* v : m_views->viewports()) {
        connect(v, &pcdv::render::GlViewportWidget::viewCommandRequested,
                this, [this](const QString& key) {
                    if (QAction* a = m_ribbon->action(key)) a->trigger();
                });
    }
    connect(m_fileController, &FilePageController::statusMessage,
            m_status, &StatusBarWidget::setModeText);
    // 轻提示：文件页与算法页的完成/失败消息同时以 toast 形式短暂停留（状态栏仍保留最近一条）。
    if (m_toastHost) {
        connect(m_fileController, &FilePageController::statusMessage, this,
                [this](const QString& text) { if (m_toastHost) m_toastHost->showMessage(text); });
        for (AlgorithmPageController* c : std::initializer_list<AlgorithmPageController*>{
                 m_denoiseController, m_registerController, m_defectController, m_measureController}) {
            connect(c, &AlgorithmPageController::statusMessage, this,
                    [this](const QString& text) { if (m_toastHost) m_toastHost->showMessage(text); });
        }
    }
    // 快捷键与操作帮助（F1 / Ctrl+/ / 命令面板 help.shortcuts）。
    if (QAction* helpAct = m_ribbon->action(QStringLiteral("help.shortcuts"))) {
        connect(helpAct, &QAction::triggered, this, &MainWindow::openShortcuts);
    }
    connect(m_fileController, &FilePageController::importFinished, this,
            [this](bool) { updateSceneStats(); });
    connect(m_document, &SceneDocument::entityAdded, this,
            [this](const QString&) { updateSceneStats(); refreshAiContextFile(); });
    connect(m_document, &SceneDocument::entityRemoved, this,
            [this](const QString&) { updateSceneStats(); refreshAiContextFile(); });
    connect(m_document, &SceneDocument::selectionChanged, this,
            [this](const QString&) { refreshAiContextFile(); });
    // 实体移除后同步释放其 RenderObject（它持有 PointCloud 引用，实体销毁后即成悬垂引用；
    // 视口若还握着该对象会在下一次重绘时访问已释放内存）。注意要主动 take，不能 qDeleteAll。
    connect(m_document, &SceneDocument::entityRemoved, this, [this](const QString& id) {
        if (m_featurePanel && m_featurePanel->resultEntityId() == id) {
            m_featurePanel->clear(QStringLiteral("对应结果实体已删除 — 在「点云测量」页签重新执行「特征抽取」"));
        }
        pcdv::render::RenderObject* obj = m_renderObjects.take(id);
        if (!obj) return;
        for (pcdv::render::GlViewportWidget* v : m_views->viewports()) {
            if (v && v->object() == obj) v->setObject(nullptr);
        }
        delete obj;
    });
    for (AlgorithmPageController* c : std::initializer_list<AlgorithmPageController*>{
             m_denoiseController, m_registerController, m_defectController, m_measureController}) {
        connect(c, &AlgorithmPageController::statusMessage,
                m_status, &StatusBarWidget::setModeText);
    }
    connect(m_ribbon->shadingCombo(), QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onRenderSettingsChanged);
    connect(m_ribbon->colorMapCombo(), QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onRenderSettingsChanged);
    connect(m_ribbon->pointSizeSlider(), &QSlider::valueChanged,
            this, &MainWindow::onRenderSettingsChanged);
    if (QSlider* gain = m_ribbon->rgbGainSlider()) {
        connect(gain, &QSlider::valueChanged, this, &MainWindow::onRenderSettingsChanged);
    }
    // 这两个信号以前没有接收者，控件点了没反应。接上后它们才真正作用于渲染器。
    connect(m_ribbon, &RibbonSetup::normalsChanged, this, [this](bool on) {
        if (!m_views) return;
        for (pcdv::render::GlViewportWidget* v : m_views->viewports()) {
            if (v) v->setShowNormals(on);
        }
        repaintViewports();
    });
    connect(m_ribbon, &RibbonSetup::lodBudgetChanged, this, [this](int millions) {
        if (!m_views) return;
        const uint32_t budget = static_cast<uint32_t>(qBound(1, millions, 8)) * 1000000u;
        for (pcdv::render::GlViewportWidget* v : m_views->viewports()) {
            if (v) v->setPointBudget(budget);
        }
        repaintViewports();
    });

    m_ribbon->refreshAlgorithms();

    // 自然语言/短指令交互（P2）：文件页签「智能助手」输入框 → 意图键 → 页签/动作/中止。
    if (QLineEdit* edit = m_ribbon->commandEdit()) {
        connect(edit, &QLineEdit::returnPressed, this, [this, edit]() {
            runCommandText(edit->text());
            edit->clear();
        });
    }
}

void MainWindow::runCommandText(const QString& text) {
    const std::string key = pcdv::matchCommandIntent(text.toStdString());
    const QString qkey = QString::fromStdString(key);
    if (qkey.isEmpty()) {
        m_status->setModeText(QString::fromUtf8(pcdv::commandIntentHint()));
        return;
    }
    if (qkey == QStringLiteral("abort.active")) {
        if (AlgorithmPageController* c = activeController()) c->abort();
        return;
    }
    if (qkey.startsWith(QStringLiteral("tab."))) {
        static const QStringList order{QStringLiteral("tab.file"), QStringLiteral("tab.denoise"),
                                       QStringLiteral("tab.register"), QStringLiteral("tab.defect"),
                                       QStringLiteral("tab.measure"), QStringLiteral("tab.seg")};
        const int idx = static_cast<int>(order.indexOf(qkey));
        if (idx >= 0) ribbonBar()->setCurrentIndex(idx);
        else m_status->setModeText(QString::fromUtf8(pcdv::commandIntentHint()));
        return;
    }
    if (QAction* a = m_ribbon->action(qkey)) a->trigger();
    else m_status->setModeText(QString::fromUtf8(pcdv::commandIntentHint()));
}

void MainWindow::setupShortcuts() {
    const auto bind = [this](const QString& seq, int tab) {
        auto* shortcut = new QShortcut(QKeySequence(seq), this);
        connect(shortcut, &QShortcut::activated, this, [this, tab]() {
            ribbonBar()->setCurrentIndex(tab);
        });
    };
    bind(QStringLiteral("1"), 0);
    bind(QStringLiteral("2"), 1);
    bind(QStringLiteral("3"), 2);
    bind(QStringLiteral("4"), 3);
    bind(QStringLiteral("5"), 4);
    bind(QStringLiteral("6"), 5);
    auto* fit = new QShortcut(QKeySequence(QStringLiteral("F")), this);
    connect(fit, &QShortcut::activated, m_views, &pcdv::render::ViewportLayoutWidget::fitAll);
    auto* grid = new QShortcut(QKeySequence(QStringLiteral("G")), this);
    connect(grid, &QShortcut::activated, this, [this]() {
        // 只调 trigger()：可勾选动作的 trigger 自己就会翻转状态。
        // 之前先 setChecked(!checked) 再 trigger()，两次翻转相互抵消，G 键等于失效。
        if (QAction* a = m_ribbon->action(QStringLiteral("view.grid"))) a->trigger();
    });
    auto* esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(esc, &QShortcut::activated, this, [this]() {
        if (AlgorithmPageController* c = activeController()) c->abort();
    });
    // Ctrl+` 展开/收起 Console（工业软件视口优先：默认收起）。
    auto* consoleToggle = new QShortcut(QKeySequence(QStringLiteral("Ctrl+`")), this);
    connect(consoleToggle, &QShortcut::activated, this,
            [this]() { toggleConsole(!m_consoleExpanded); });

    // 命令面板（Ctrl+K / Ctrl+Shift+P）与运行历史（Ctrl+H）。
    m_commandPalette = new CommandPalette(m_ribbon, this);
    auto* paletteShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+K")), this);
    connect(paletteShortcut, &QShortcut::activated, this, &MainWindow::openCommandPalette);
    auto* paletteShortcut2 = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+P")), this);
    connect(paletteShortcut2, &QShortcut::activated, this, &MainWindow::openCommandPalette);
    auto* historyShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+H")), this);
    connect(historyShortcut, &QShortcut::activated, this, [this]() {
        showRunHistory(!m_runHistoryDock->isVisible());
    });
    // Ctrl+J：打开/收起 AI 助手面板（与 Ribbon「AI 助手」同一个开关动作）。
    auto* aiShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+J")), this);
    connect(aiShortcut, &QShortcut::activated, this, [this]() {
        showAiDock(!m_aiDock || !m_aiDock->isVisible());
    });
    // F1 / Ctrl+/：快捷键与操作帮助浮层。
    auto* helpShortcut = new QShortcut(QKeySequence(Qt::Key_F1), this);
    connect(helpShortcut, &QShortcut::activated, this, &MainWindow::openShortcuts);
    auto* helpShortcut2 = new QShortcut(QKeySequence(QStringLiteral("Ctrl+/")), this);
    connect(helpShortcut2, &QShortcut::activated, this, &MainWindow::openShortcuts);
    // QLineEdit 默认把 Ctrl+K 当 kill-line：指令框上装过滤器拦截后交给命令面板。
    if (QLineEdit* edit = m_ribbon ? m_ribbon->commandEdit() : nullptr) edit->installEventFilter(this);
}

void MainWindow::showFeatureDock(bool show) {
    if (!m_featureDock) return;
    if (QAction* toggle = m_ribbon ? m_ribbon->action(QStringLiteral("measure.featureList")) : nullptr) {
        const QSignalBlocker block(toggle);
        toggle->setChecked(show);
    }
    if (show) {
        m_featureDock->show();
        m_featureDock->raise();
        // 右栏上下分栏：属性/参数在上（约 60%），特征列表在下（240–380 px）；
        // 直接以视口高度估算右栏可用高度，避免依赖显示瞬间尚未布局的 dock 高度。
        if (m_propertiesDock && m_views) {
            const int avail = qMax(480, m_views->height());
            const int lower = qBound(260, avail * 45 / 100, 400);
            resizeDocks({m_propertiesDock, m_featureDock}, {avail - lower, lower}, Qt::Vertical);
        }
    } else {
        m_featureDock->hide();
    }
}

void MainWindow::showAiDock(bool show) {
    if (!m_aiDock) return;
    if (QAction* toggle = m_ribbon ? m_ribbon->action(QStringLiteral("ai.assistant")) : nullptr) {
        const QSignalBlocker block(toggle);
        toggle->setChecked(show);
    }
    if (show) {
        if (m_aiPanel) m_aiPanel->ensureBridge();
        m_aiDock->show();
        m_aiDock->raise();
        refreshAiContextFile();
    } else {
        m_aiDock->hide();
    }
}

namespace {

QString aiOutDir() {
    return QDir::cleanPath(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("..")));
}

/** 取文件尾部最多 maxBytes 字节并按行返回最后 maxLines 行（日志/索引读取用）。 */
QStringList tailLines(const QString& path, int maxBytes, int maxLines) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const qint64 size = f.size();
    if (size > maxBytes) f.seek(size - maxBytes);
    const QList<QByteArray> raw = f.readAll().split('\n');
    QStringList out;
    for (int i = static_cast<int>(raw.size()) - 1; i >= 0 && out.size() < maxLines; --i) {
        const QString line = QString::fromUtf8(raw.at(i)).trimmed();
        if (!line.isEmpty()) out.prepend(line);
    }
    return out;
}

QString layoutModeText(pcdv::render::ViewportLayout mode) {
    switch (mode) {
        case pcdv::render::ViewportLayout::Split: return QStringLiteral("split");
        case pcdv::render::ViewportLayout::Quad: return QStringLiteral("quad");
        default: return QStringLiteral("single");
    }
}

}  // namespace

QJsonObject MainWindow::workspaceContext() const {
    QJsonObject o;
    o.insert(QStringLiteral("schema"), QStringLiteral("pcdv.ai.workspace/1"));
    o.insert(QStringLiteral("updated_at"), QDateTime::currentDateTime().toString(Qt::ISODate));

    static const char* const kIds[] = {"file", "denoise", "register", "defect", "measure", "seg"};
    static const char* const kTitles[] = {"文件", "点云去噪", "点云配准", "缺陷检测", "点云测量", "智能分割"};
    const int tabIdx = ribbonBar() ? qBound(0, ribbonBar()->currentIndex(), 5) : 0;
    o.insert(QStringLiteral("tab"),
             QJsonObject{{QStringLiteral("index"), tabIdx},
                         {QStringLiteral("id"), QString::fromLatin1(kIds[tabIdx])},
                         {QStringLiteral("title"), QString::fromUtf8(kTitles[tabIdx])}});

    QString backendStatus = QStringLiteral("unknown");
    QString backendDevice;
    const BackendViewList bvs = BackendStatusSource::refresh();
    for (const BackendView& v : bvs) {
        if (v.id == m_backendId) {
            backendStatus = v.ready ? QStringLiteral("ready") : QStringLiteral("unavailable");
            backendDevice = v.device;
            break;
        }
    }
    o.insert(QStringLiteral("backend"),
             QJsonObject{{QStringLiteral("id"), m_backendId},
                         {QStringLiteral("label"), BackendStatusSource::displayName(m_backendId)},
                         {QStringLiteral("status"), backendStatus},
                         {QStringLiteral("device"), backendDevice}});

    QJsonArray ents;
    if (m_document) {
        for (const QString& id : m_document->ids()) {
            const SceneEntity* e = m_document->find(id);
            if (!e) continue;
            QString kind = QStringLiteral("pointcloud");
            if (e->kind == EntityKind::Result) kind = QStringLiteral("result");
            else if (e->kind == EntityKind::DepthImage) kind = QStringLiteral("depth");
            QJsonObject jo{{QStringLiteral("id"), e->id},
                           {QStringLiteral("name"), e->name},
                           {QStringLiteral("kind"), kind},
                           {QStringLiteral("group"), e->group},
                           {QStringLiteral("points"),
                            e->cloud ? static_cast<double>(e->cloud->count()) : 0.0}};
            if (!e->algoId.isEmpty()) jo.insert(QStringLiteral("algo_id"), e->algoId);
            if (!e->parentId.isEmpty()) jo.insert(QStringLiteral("parent_id"), e->parentId);
            if (!e->metricsJson.isEmpty()) jo.insert(QStringLiteral("has_metrics"), true);
            ents.append(jo);
        }
    }
    o.insert(QStringLiteral("entities"), ents);
    o.insert(QStringLiteral("selected_entity"), m_document ? m_document->selectedId() : QString());

    QJsonObject views;
    if (m_ribbon) {
        if (QComboBox* sc = m_ribbon->shadingCombo()) views.insert(QStringLiteral("shading"), sc->currentText());
        if (QComboBox* cm = m_ribbon->colorMapCombo()) views.insert(QStringLiteral("color_map"), cm->currentText());
        if (QSlider* ps = m_ribbon->pointSizeSlider()) views.insert(QStringLiteral("point_size"), ps->value());
        if (QSlider* rg = m_ribbon->rgbGainSlider())
            views.insert(QStringLiteral("rgb_gain"), rg->value() / 100.0);
        if (QSpinBox* lod = m_ribbon->lodBudgetSpin())
            views.insert(QStringLiteral("lod_budget_millions"), lod->value());
    }
    if (m_views) views.insert(QStringLiteral("layout"), layoutModeText(m_views->layoutMode()));
    o.insert(QStringLiteral("views"), views);

    QJsonObject algo;
    algo.insert(QStringLiteral("page"), QString::fromLatin1(kIds[tabIdx]));
    if (AlgorithmPageController* c = activeController()) {
        algo.insert(QStringLiteral("algo_id"), c->currentAlgoId());
        algo.insert(QStringLiteral("params"), c->currentParams());
        algo.insert(QStringLiteral("input_entity"), c->inputEntity());
        algo.insert(QStringLiteral("secondary_entity"), c->secondaryEntity());
    }
    o.insert(QStringLiteral("algorithm"), algo);

    if (m_featurePanel && m_featurePanel->rowCount() > 0) {
        o.insert(QStringLiteral("features"),
                 QJsonObject{{QStringLiteral("entity_id"), m_featurePanel->resultEntityId()},
                             {QStringLiteral("count"), m_featurePanel->rowCount()},
                             {QStringLiteral("summary"), m_featurePanel->summaryText()}});
    }

    // 最近一次界面/批处理运行（读 out/runs/index.jsonl 最后一行；缺失则省略）
    const QStringList runLines = tailLines(aiOutDir() + QStringLiteral("/runs/index.jsonl"), 32768, 1);
    if (!runLines.isEmpty()) {
        const QJsonDocument rd = QJsonDocument::fromJson(runLines.last().toUtf8());
        if (rd.isObject()) {
            const QJsonObject ro = rd.object();
            o.insert(QStringLiteral("last_run"),
                     QJsonObject{{QStringLiteral("run_id"), ro.value(QStringLiteral("run_id")).toString()},
                                 {QStringLiteral("algo_id"), ro.value(QStringLiteral("algo_id")).toString()},
                                 {QStringLiteral("status"), ro.value(QStringLiteral("status")).toString()},
                                 {QStringLiteral("verdict"), ro.value(QStringLiteral("verdict")).toString()}});
        }
    }
    if (m_segController) o.insert(QStringLiteral("segmentation"), m_segController->contextObject());
    const QStringList logLines = tailLines(aiOutDir() + QStringLiteral("/logs/pcdv.log"), 8192, 5);
    if (!logLines.isEmpty()) {
        QJsonArray logs;
        for (const QString& line : logLines) logs.append(line.left(180));
        o.insert(QStringLiteral("recent_log"), logs);
    }
    return o;
}

bool MainWindow::writeAiContext(const QString& path) {
    const QString target = path.isEmpty() ? (aiOutDir() + QStringLiteral("/ai/context.json")) : path;
    QDir().mkpath(QFileInfo(target).absolutePath());
    QFile f(target);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    const QJsonObject ctx = workspaceContext();
    f.write(QJsonDocument(ctx).toJson(QJsonDocument::Compact));
    f.close();
    return true;
}

void MainWindow::refreshAiContextFile() {
    // 小文件（数 KB）原子覆盖；外部 MCP/CLI 读同一份 out/ai/context.json。
    // 同一份快照同时驱动顶部工作上下文条，避免两套状态源漂移。
    const QJsonObject ctx = workspaceContext();
    applyContextToBar(ctx);
    const QString target = aiOutDir() + QStringLiteral("/ai/context.json");
    QDir().mkpath(QFileInfo(target).absolutePath());
    const QString tmp = target + QStringLiteral(".tmp");
    QFile f(tmp);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
    f.write(QJsonDocument(ctx).toJson(QJsonDocument::Compact));
    f.close();
    QFile::remove(target);
    QFile::rename(tmp, target);
}

void MainWindow::applyContextToBar(const QJsonObject& ctx) {
    if (!m_contextBar) return;
    const QJsonArray ents = ctx.value(QStringLiteral("entities")).toArray();
    const QString selId = ctx.value(QStringLiteral("selected_entity")).toString();
    const QLocale loc(QLocale::C);
    if (ents.isEmpty()) {
        m_contextBar->setDataset(QStringLiteral("未导入数据集 · 拖入点云或「导入点云」"));
    } else {
        quint64 total = 0;
        QJsonObject sel;
        for (const auto& v : ents) {
            const QJsonObject e = v.toObject();
            total += static_cast<quint64>(e.value(QStringLiteral("points")).toDouble());
            if (e.value(QStringLiteral("id")).toString() == selId) sel = e;
        }
        if (!sel.isEmpty()) {
            const QString name = sel.value(QStringLiteral("name")).toString();
            const QString points = loc.toString(
                static_cast<qulonglong>(sel.value(QStringLiteral("points")).toDouble()));
            QString text = QStringLiteral("%1 · %2 点").arg(name, points);
            if (ents.size() > 1)
                text += QStringLiteral(" · 共 %1 个实体").arg(ents.size());
            m_contextBar->setDataset(text);
        } else {
            m_contextBar->setDataset(QStringLiteral("场景 %1 个实体 · 合计 %2 点")
                                         .arg(ents.size())
                                         .arg(loc.toString(static_cast<qulonglong>(total))));
        }
    }
    const QJsonObject tab = ctx.value(QStringLiteral("tab")).toObject();
    const QJsonObject algo = ctx.value(QStringLiteral("algorithm")).toObject();
    const QString tabTitle = tab.value(QStringLiteral("title")).toString(QStringLiteral("文件"));
    const QString algoId = algo.value(QStringLiteral("algo_id")).toString();
    if (tab.value(QStringLiteral("id")).toString() == QStringLiteral("seg") && m_segController) {
        m_contextBar->setAlgorithm(QStringLiteral("智能分割 · ") + m_segController->statusLine());
    } else {
        m_contextBar->setAlgorithm(QStringLiteral("%1 · %2")
                                       .arg(tabTitle, algoId.isEmpty() ? QStringLiteral("未选择算法")
                                                                       : algoId));
    }
    const QJsonObject be = ctx.value(QStringLiteral("backend")).toObject();
    if (!be.isEmpty()) {
        QString bt = be.value(QStringLiteral("label")).toString();
        const QString dev = be.value(QStringLiteral("device")).toString();
        if (!dev.isEmpty()) bt += QStringLiteral(" · ") + dev;
        const bool ready = be.value(QStringLiteral("status")).toString() == QStringLiteral("ready");
        if (!ready) bt += QStringLiteral("（未就绪）");
        m_contextBar->setBackend(bt, ready);
    }
    const QJsonObject lr = ctx.value(QStringLiteral("last_run")).toObject();
    if (lr.isEmpty()) {
        m_contextBar->setLastRun(QStringLiteral("尚无运行记录"), QStringLiteral("none"));
    } else {
        const QString v = lr.value(QStringLiteral("verdict")).toString();
        const QString word = v == QStringLiteral("pass") ? QStringLiteral("合格")
                             : v == QStringLiteral("fail") ? QStringLiteral("不合格")
                             : v == QStringLiteral("unknown") ? QStringLiteral("未判定")
                                                              : QStringLiteral("—");
        m_contextBar->setLastRun(QStringLiteral("%1 · %2").arg(lr.value(QStringLiteral("run_id")).toString(), word), v);
    }
}

void MainWindow::openShortcuts() {
    if (!m_shortcutsPanel) return;
    if (m_shortcutsPanel->isVisible()) {
        m_shortcutsPanel->hide();
        return;
    }
    m_shortcutsPanel->popupCentered(m_central ? static_cast<QWidget*>(m_central) : this);
    m_shortcutsPanel->raise();
}

void MainWindow::showToast(const QString& text, const QString& level) {
    if (!m_toastHost) return;
    layoutOverlays();
    m_toastHost->showMessage(text, level);
    m_toastHost->raise();
}

void MainWindow::layoutOverlays() {
    if (!m_central) return;
    if (m_toastHost) {
        // 顶部居中：避开右侧色标条与左上 HUD 读数（toast 只做瞬时反馈，不遮数据）。
        const int w = qBound(260, m_central->width() / 3, 420);
        const int top = (m_contextBar ? m_contextBar->height() : 28) + 12;
        m_toastHost->setGeometry((m_central->width() - w) / 2, top, w, 300);
        m_toastHost->raise();
    }
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    SARibbonMainWindow::resizeEvent(event);
    layoutOverlays();
    if (m_shortcutsPanel && m_shortcutsPanel->isVisible() && m_central) {
        m_shortcutsPanel->popupCentered(m_central);
    }
    syncSegCanvasGeometry();
}

QJsonObject MainWindow::handleAiUiTool(const QString& tool, const QJsonObject& args) {
    if (tool == QStringLiteral("ui_action")) {
        const QString key = args.value(QStringLiteral("key")).toString();
        if (key.startsWith(QStringLiteral("tab."))) {
            static const QStringList order{QStringLiteral("tab.file"), QStringLiteral("tab.denoise"),
                                           QStringLiteral("tab.register"), QStringLiteral("tab.defect"),
                                           QStringLiteral("tab.measure"), QStringLiteral("tab.seg")};
            const int idx = static_cast<int>(order.indexOf(key));
            if (idx < 0) {
                return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error_code"), QStringLiteral("UI_ACTION_DENIED")},
                                   {QStringLiteral("error"), QStringLiteral("未知页签：") + key}};
            }
            ribbonBar()->setCurrentIndex(idx);
            return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("key"), key},
                               {QStringLiteral("summary"), QStringLiteral("已切换页签：") + key}};
        }
        QAction* a = m_ribbon ? m_ribbon->action(key) : nullptr;
        if (!a || !a->isEnabled()) {
            return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error_code"), QStringLiteral("UI_ACTION_NOT_FOUND")},
                               {QStringLiteral("error"), QStringLiteral("界面动作不存在或不可用：") + key}};
        }
        a->trigger();
        refreshAiContextFile();
        return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("key"), key},
                           {QStringLiteral("summary"), QStringLiteral("已执行：") + a->text()}};
    }
    if (tool == QStringLiteral("ui_select_entity")) {
        const QString target = args.value(QStringLiteral("entity")).toString().trimmed();
        QString hit;
        if (m_document) {
            for (const QString& id : m_document->ids()) {
                if (id == target) { hit = id; break; }
            }
            if (hit.isEmpty()) {
                for (const QString& id : m_document->ids()) {
                    const SceneEntity* e = m_document->find(id);
                    if (e && e->name == target) { hit = id; break; }
                }
            }
            if (hit.isEmpty()) {
                for (const QString& id : m_document->ids()) {
                    const SceneEntity* e = m_document->find(id);
                    if (e && e->name.contains(target, Qt::CaseInsensitive)) { hit = id; break; }
                }
            }
        }
        if (hit.isEmpty()) {
            return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error_code"), QStringLiteral("ENTITY_NOT_FOUND")},
                               {QStringLiteral("error"), QStringLiteral("未找到实体：") + target}};
        }
        const SceneEntity* e = m_document->find(hit);
        const QString name = e ? e->name : hit;
        m_document->setSelected(hit);
        if (auto* tree = m_treeDock ? m_treeDock->findChild<DBTreeWidget*>() : nullptr) tree->selectEntity(hit);
        else onEntitySelected(hit);
        refreshAiContextFile();
        return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("entity_id"), hit},
                           {QStringLiteral("name"), name},
                           {QStringLiteral("summary"), QStringLiteral("已选中实体：") + name}};
    }
    if (tool == QStringLiteral("ui_capture_view")) {
        QString label = args.value(QStringLiteral("label")).toString(QStringLiteral("view"));
        label.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]")), QStringLiteral("_"));
        if (label.isEmpty()) label = QStringLiteral("view");
        const QPixmap pix = grab();
        if (pix.isNull()) {
            return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error_code"), QStringLiteral("CAPTURE_FAILED")},
                               {QStringLiteral("error"), QStringLiteral("窗口抓取失败")}};
        }
        const QString name = QStringLiteral("%1_%2.png")
                                 .arg(label, QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz")));
        const QString dir = aiOutDir() + QStringLiteral("/ai/shots");
        QDir().mkpath(dir);
        const QString file = dir + QLatin1Char('/') + name;
        if (!pix.save(file)) {
            return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error_code"), QStringLiteral("CAPTURE_SAVE_FAILED")},
                               {QStringLiteral("error"), QStringLiteral("截图保存失败")}};
        }
        return QJsonObject{{QStringLiteral("ok"), true},
                           {QStringLiteral("path"), QStringLiteral("out/ai/shots/") + name},
                           {QStringLiteral("width"), pix.width()}, {QStringLiteral("height"), pix.height()},
                           {QStringLiteral("bytes"), static_cast<double>(QFileInfo(file).size())},
                           {QStringLiteral("summary"), QStringLiteral("已抓取视口截图 ") + name}};
    }
    if (tool == QStringLiteral("ui_set_params")) {
        AlgorithmPageController* c = activeController();
        if (!c) {
            return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error_code"), QStringLiteral("NO_ACTIVE_ALGO")},
                               {QStringLiteral("error"), QStringLiteral("当前页签没有算法参数表单")}};
        }
        const QString algoId = args.value(QStringLiteral("algo_id")).toString();
        if (c->currentAlgoId() != algoId) {
            return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error_code"), QStringLiteral("ALGO_MISMATCH")},
                               {QStringLiteral("error"), QStringLiteral("界面当前算法是 ") + c->currentAlgoId() + QStringLiteral("，不是 ") + algoId},
                               {QStringLiteral("current_algo_id"), c->currentAlgoId()}};
        }
        const int n = c->applyParams(args.value(QStringLiteral("params")).toObject());
        if (n == 0) {
            return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error_code"), QStringLiteral("NO_MATCHING_PARAMS")},
                               {QStringLiteral("error"), QStringLiteral("没有匹配的参数键被写入")}};
        }
        refreshAiContextFile();
        return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("algo_id"), algoId},
                           {QStringLiteral("applied"), n},
                           {QStringLiteral("summary"), QStringLiteral("已写回 %1 个参数").arg(n)}};
    }
    return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error_code"), QStringLiteral("UI_TOOL_UNKNOWN")},
                       {QStringLiteral("error"), QStringLiteral("未知界面工具：") + tool}};
}

void MainWindow::applyFeatureHighlight(const QString& entityId, int label) {    // 全局同一时刻只允许一个特征高亮：先清掉所有对象上的旧标签。
    for (auto* obj : m_renderObjects) {
        if (obj) obj->highlightLabel = 0;
    }
    if (!entityId.isEmpty() && label > 0) {
        pcdv::render::RenderObject* obj = m_renderObjects.value(entityId);
        if (obj) {
            obj->highlightLabel = label;
            // 视口此刻可能显示输入点云或别的实体：特征高亮强制切到该结果对象，
            // 否则点特征行画面毫无变化（单视口主视口；双/四视口同步右视口便于对比）。
            if (auto* primary = m_views->primary()) {
                if (primary->object() != obj) primary->setObject(obj);
            }
            if (m_views->layoutMode() != pcdv::render::ViewportLayout::Single) {
                if (auto* second = m_views->viewports().value(1)) second->setObject(obj);
            }
        }
    }
    repaintViewports();
}

void MainWindow::showRunHistory(bool show) {
    if (!m_runHistoryDock) return;
    if (show) {
        // 历史 Dock 高度随窗口高度伸缩（至少取 Token 320px）：对比面板展开时表格与 Δ 表都读得全。
        const ThemeTokens& t = ThemeTokens::instance();
        const double base = t.number(QStringLiteral("run-history-panel-height"));
        m_runHistoryDock->setFixedHeight(
            static_cast<int>(qMax(base > 0 ? base : 320.0, height() * 0.40)));
        if (m_runHistoryPanel) m_runHistoryPanel->refresh();
        m_runHistoryDock->show();
        m_runHistoryDock->raise();
    } else {
        m_runHistoryDock->hide();
    }
}

void MainWindow::openCommandPalette() {
    if (!m_commandPalette) return;
    m_commandPalette->openPalette();
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (m_views && watched == m_views && event &&
        (event->type() == QEvent::Resize || event->type() == QEvent::Move || event->type() == QEvent::Show)) {
        syncSegCanvasGeometry();
    }
    if (event && event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (ke->key() == Qt::Key_K && (ke->modifiers() & Qt::ControlModifier)) {
            openCommandPalette();
            return true;
        }
    }
    return SARibbonMainWindow::eventFilter(watched, event);
}

void MainWindow::onTabChanged(int index) {
    const bool segTab = (index == 5);
    m_rightStack->setCurrentIndex(index == 0 ? 0 : (segTab ? 2 : 1));
    if (m_propertiesDock)
        m_propertiesDock->setWindowTitle(segTab ? QStringLiteral("智能分割") : QStringLiteral("属性 / 算法参数"));
    if (m_segController) m_segController->setActive(segTab);
    if (m_segCanvas) {
        m_segCanvas->setVisible(segTab);
        if (segTab) {
            syncSegCanvasGeometry();
            m_segCanvas->raise();
        }
    }
    switch (index) {
        case 1: m_denoiseController->activate(); break;
        case 2: m_registerController->activate(); break;
        case 3: m_defectController->activate(); break;
        case 4: m_measureController->activate(); break;
        // 智能分割与其他页签统一用单视口承载（分割画布覆盖在视口之上）
        case 5:
        default: m_views->setLayoutMode(pcdv::render::ViewportLayout::Single); break;
    }
    refreshAiContextFile();
}

void MainWindow::syncSegCanvasGeometry() {
    if (!m_segCanvas || !m_views) return;
    m_segCanvas->setGeometry(m_views->rect());
    if (m_segCanvas->isVisible()) m_segCanvas->raise();
}

void MainWindow::onEntitySelected(const QString& id) {
    if (auto* properties = m_propertiesDock->findChild<PropertiesPanel*>()) {
        properties->showEntity(id);
    }
    // 文件页控制器负责深度图二维叠加层显示/隐藏（选中深度图显示，选回点云撤掉）。
    if (m_fileController) m_fileController->onEntitySelected(id);
    if (auto* controller = activeController()) controller->setInputEntity(id);
    refreshAiContextFile();
}

void MainWindow::onBackendChanged(const QString& id) {
    m_backendId = id;
    for (BackendSelector* selector : m_ribbon->backendSelectors()) {
        if (selector->currentBackend() != id) selector->setBackend(id);
    }
    refreshBackendStatus();
    refreshAiContextFile();
}

void MainWindow::refreshBackendStatus() {
    const BackendViewList views = BackendStatusSource::refresh();
    for (const BackendView& v : views) {
        if (v.id == m_backendId) {
            m_status->setBackend(v.id, v);
            return;
        }
    }
}

void MainWindow::onRenderSettingsChanged() {
    const auto shading = static_cast<pcdv::ShadingMode>(m_ribbon->shadingCombo()->currentIndex());
    const auto map = static_cast<pcdv::ColorMap>(m_ribbon->colorMapCombo()->currentIndex());
    const float size = static_cast<float>(m_ribbon->pointSizeSlider()->value());
    const float gain = m_ribbon->rgbGainSlider()
                           ? static_cast<float>(m_ribbon->rgbGainSlider()->value()) / 100.0f
                           : 1.0f;
    for (auto* obj : m_renderObjects) {
        obj->shading = shading;
        obj->colorMap = map;
        obj->pointSize = size;
        obj->rgbGain = gain;
    }
    // QOpenGLWidget 不会因为"数据变了"自动重绘：paintGL 只在收到 update()/遮挡变化时跑。
    // 之前这里只改字段不请求重绘，于是拖点大小滑块画面纹丝不动，
    // 必须在视口里点一下（触发一次重绘）才看到效果——这就是"不即时生效"的根因。
    repaintViewports();
    refreshAiContextFile();
}

void MainWindow::repaintViewports() {
    if (!m_views) return;
    // 单/双/四视口共用同一批 RenderObject，四个 GL 控件都要各自刷新。
    const auto ports = m_views->viewports();
    for (pcdv::render::GlViewportWidget* v : ports) {
        if (v) v->update();
    }
    m_views->update();
}

AlgorithmPageController* MainWindow::activeController() const {
    switch (ribbonBar()->currentIndex()) {
        case 1: return m_denoiseController;
        case 2: return m_registerController;
        case 3: return m_defectController;
        case 4: return m_measureController;
        default: return nullptr;
    }
}

}  // namespace pcdv::app
