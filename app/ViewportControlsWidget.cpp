#include "ViewportControlsWidget.h"

#include "Icons.h"
#include "RibbonSetup.h"
#include "ThemeTokens.h"

#include <QAbstractButton>
#include <QAction>
#include <QButtonGroup>
#include <QComboBox>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QResizeEvent>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

namespace pcdv::app {
namespace {

/**
 * 悬浮按钮与 Ribbon QAction 双向对齐。
 * QAction 被 setEnabled(false) 后 trigger() 是空操作，而按钮不会自动跟着变灰——
 * 于是就出现"按钮看着能点、点下去毫无反应"。这里把可用态/勾选态/提示都同步过来。
 */
void bindToAction(QPushButton* btn, QAction* action) {
    if (!btn || !action) return;
    const auto sync = [btn, action]() {
        btn->setEnabled(action->isEnabled());
        if (btn->isCheckable()) btn->setChecked(action->isChecked());
        const QString tip = action->toolTip().isEmpty() ? action->text() : action->toolTip();
        if (btn->toolTip() != tip) btn->setToolTip(tip);
    };
    sync();
    QObject::connect(action, &QAction::changed, btn, sync);
}

}  // namespace

ViewportControlsWidget::ViewportControlsWidget(RibbonSetup* ribbon, QWidget* viewport,
                                               QWidget* parent)
    : QWidget(parent), m_ribbon(ribbon) {
    // 不能给容器设 WA_TransparentForMouseEvents：Qt 的命中测试会跳过带该属性的
    // 控件及其整棵子树，子面板即使显式设回 false 也永远收不到鼠标事件——
    // 这正是"左侧工具栏按钮点不动"的根因。
    // 改为容器只覆盖两个面板的实际外接矩形，空白区域不拦截视口交互。
    setAttribute(Qt::WA_NoSystemBackground, true);

    const int icon = Icons::size(QStringLiteral("icon-button"));
    const ThemeTokens& t = ThemeTokens::instance();

    // ---------- 左上：视图预设 ----------
    m_viewPanel = new QWidget(this);
    m_viewPanel->setObjectName(QStringLiteral("viewportFloatPanel"));
    m_viewPanel->setAttribute(Qt::WA_TransparentForMouseEvents, false);
    auto* viewLayout = new QVBoxLayout(m_viewPanel);
    viewLayout->setContentsMargins(5, 5, 5, 5);
    viewLayout->setSpacing(1);
    auto* viewTitle = new QLabel(QStringLiteral("视图"), m_viewPanel);
    viewTitle->setObjectName(QStringLiteral("floatPanelTitle"));
    viewLayout->addWidget(viewTitle);

    struct ViewBtn { const char* key; const char* text; const char* icon; };
    const ViewBtn presets[] = {
        {"view.iso", "等轴测", "box"},
        {"view.top", "俯视", "layers-3"},
        {"view.front", "前视", "square"},
        {"view.left", "左视", "columns-2"},
        {"view.fit", "贴合", "maximize-2"},
    };
    for (const auto& spec : presets) {
        QAction* a = m_ribbon->action(QString::fromLatin1(spec.key));
        if (!a) continue;
        auto* btn = new QPushButton(Icons::get(QString::fromLatin1(spec.icon), icon),
                                    QString::fromUtf8(spec.text), m_viewPanel);
        btn->setObjectName(QStringLiteral("floatTool"));
        btn->setProperty("actionKey", QString::fromLatin1(spec.key));
        btn->setToolTip(a->toolTip());
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QPushButton::clicked, a, &QAction::trigger);
        bindToAction(btn, a);
        viewLayout->addWidget(btn);
    }
    auto* gridAction = m_ribbon->action(QStringLiteral("view.grid"));
    auto* axesAction = m_ribbon->action(QStringLiteral("view.axes"));
    if (gridAction && axesAction) {
        auto* toggles = new QWidget(m_viewPanel);
        auto* row = new QHBoxLayout(toggles);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(2);
        auto* grid = new QPushButton(QStringLiteral("网格"), toggles);
        grid->setObjectName(QStringLiteral("floatTool"));
        grid->setProperty("actionKey", QStringLiteral("view.grid"));
        grid->setCheckable(true);
        grid->setChecked(gridAction->isChecked());
        grid->setCursor(Qt::PointingHandCursor);
        connect(grid, &QPushButton::clicked, gridAction, &QAction::trigger);
        bindToAction(grid, gridAction);
        auto* axes = new QPushButton(QStringLiteral("轴"), toggles);
        axes->setObjectName(QStringLiteral("floatTool"));
        axes->setProperty("actionKey", QStringLiteral("view.axes"));
        axes->setCheckable(true);
        axes->setChecked(axesAction->isChecked());
        axes->setCursor(Qt::PointingHandCursor);
        connect(axes, &QPushButton::clicked, axesAction, &QAction::trigger);
        bindToAction(axes, axesAction);
        row->addWidget(grid);
        row->addWidget(axes);
        viewLayout->addWidget(toggles);
    }

    // ---------- 左上偏下：渲染设置（复用 RibbonSetup 已创建的控件） ----------
    m_renderPanel = new QWidget(this);
    m_renderPanel->setObjectName(QStringLiteral("viewportFloatPanel"));
    m_renderPanel->setAttribute(Qt::WA_TransparentForMouseEvents, false);
    auto* renderLayout = new QVBoxLayout(m_renderPanel);
    renderLayout->setContentsMargins(5, 5, 5, 5);
    renderLayout->setSpacing(3);
    auto* renderTitle = new QLabel(QStringLiteral("渲染"), m_renderPanel);
    renderTitle->setObjectName(QStringLiteral("floatPanelTitle"));
    renderLayout->addWidget(renderTitle);
    m_ribbon->createRenderControls(m_renderPanel);

    // 右上角的视口布局分段由 ViewportLayoutWidget 自带并已加深灰圆角底框，
    // 此处不再重复创建，避免与色标条/布局条互相遮挡。

    // 悬浮面板按钮不夺焦点：点完"网格/轴"后仍可直接 Space+左键平移视口。
    for (QAbstractButton* b : findChildren<QAbstractButton*>()) {
        b->setFocusPolicy(Qt::NoFocus);
    }

    applyStyle();
    Q_UNUSED(t);

    // 覆盖层铺满宿主视口，并跟随其尺寸变化。
    if (viewport) {
        viewport->installEventFilter(this);
        syncToHost();
        // 样式表要在 polish 之后才影响尺寸，再补一次，确保首帧就是最终高度。
        QTimer::singleShot(0, this, [this]() { syncToHost(); });
    }
}

void ViewportControlsWidget::applyStyle() {
    const ThemeTokens& t = ThemeTokens::instance();
    const QString panelBg = t.value(QStringLiteral("surface-warm"));
    const QString border = t.value(QStringLiteral("border"));
    const QString fg = t.value(QStringLiteral("fg"));
    const QString accent = t.value(QStringLiteral("accent"));
    const QString radius = t.value(QStringLiteral("radius-md"));
    // 悬浮面板是盖在视口上的，行高要压紧：8px 上下内边距会让 7 个按钮撑到 550px，
    // 占掉 3/4 视口高度。3px 上下 + 8px 左右，观感不变但整体矮一大截。
    const QString pad = QStringLiteral("3px 8px");

    const QString sheet = QStringLiteral(
        "QWidget#viewportFloatPanel { background: %1; border: 1px solid %2; "
        "border-radius: %3; }"
        "QLabel#floatPanelTitle { color: %4; font-size: 11px; font-weight: 600; "
        "padding: 0 2px 2px 2px; }"
        "QPushButton#floatTool { background: transparent; color: %4; border: 1px solid "
        "transparent; border-radius: %3; padding: %5; text-align: left; font-size: 11px; }"
        "QPushButton#floatTool:hover { background: %6; border-color: %2; }"
        "QPushButton#floatTool:checked { background: %7; color: #FFFFFF; "
        "border-color: %7; }")
        .arg(panelBg, border, radius, fg, pad, t.value(QStringLiteral("surface")), accent);
    m_viewPanel->setStyleSheet(sheet);
    m_renderPanel->setStyleSheet(sheet);
    if (m_layoutPanel) m_layoutPanel->setStyleSheet(sheet);
}

void ViewportControlsWidget::syncToHost() {
    QWidget* host = parentWidget();
    if (!host) return;
    // 只覆盖两个面板的外接矩形：容器若铺满整个视口，即使背景透明也会吃掉
    // 视口的左键轨道 / 滚轮缩放。这里按面板实际尺寸收缩，空白区域不拦截。
    const int margin = 10;
    // 先激活布局再取 sizeHint：面板内容是布局算出来的，布局没激活时 sizeHint 偏小，
    // 最后一两行（LOD 点预算）就会被面板底边裁掉。
    if (auto* l = m_viewPanel->layout()) l->activate();
    if (auto* l = m_renderPanel->layout()) l->activate();
    const int w = qMax(m_viewPanel->sizeHint().width(), m_renderPanel->sizeHint().width());
    m_viewPanel->resize(w, m_viewPanel->sizeHint().height());
    m_renderPanel->resize(w, m_renderPanel->sizeHint().height());
    m_viewPanel->move(margin, margin);
    m_renderPanel->move(margin, margin + m_viewPanel->height() + 8);
    const int totalH = margin + m_viewPanel->height() + 8 + m_renderPanel->height() + margin;
    resize(w + margin * 2, qMin(totalH, host->height()));
    move(0, 0);
    raise();
}

bool ViewportControlsWidget::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Resize && watched == parentWidget()) {
        syncToHost();
    }
    return QWidget::eventFilter(watched, event);
}

void ViewportControlsWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    m_viewPanel->raise();
    m_renderPanel->raise();
}

}  // namespace pcdv::app
