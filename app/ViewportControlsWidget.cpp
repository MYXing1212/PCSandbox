#include "ViewportControlsWidget.h"

#include "Icons.h"
#include "RibbonSetup.h"
#include "ThemeTokens.h"

#include <QAbstractButton>
#include <QAction>
#include <QButtonGroup>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

namespace pcdv::app {
namespace {

/**
 * 侧栏按钮与 Ribbon QAction 双向对齐。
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

/** 侧栏分组标题：11px 半粗体 + 顶部分隔线（除首个分组外）。 */
QLabel* makeSectionTitle(const QString& text, QWidget* parent) {
    auto* title = new QLabel(text, parent);
    title->setObjectName(QStringLiteral("sidePanelTitle"));
    return title;
}

}  // namespace

ViewportControlsWidget::ViewportControlsWidget(RibbonSetup* ribbon, QWidget* parent)
    : QWidget(parent), m_ribbon(ribbon) {
    setAttribute(Qt::WA_StyledBackground, true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(10);

    const int icon = Icons::size(QStringLiteral("icon-button"));

    // ---------- 视图：预设 + 网格/轴 ----------
    m_viewPanel = new QWidget(this);
    m_viewPanel->setObjectName(QStringLiteral("viewportSidePanel"));
    auto* viewLayout = new QVBoxLayout(m_viewPanel);
    viewLayout->setContentsMargins(8, 6, 8, 8);
    viewLayout->setSpacing(6);
    viewLayout->addWidget(makeSectionTitle(QStringLiteral("视图"), m_viewPanel));

    struct ViewBtn { const char* key; const char* text; const char* icon; };
    const ViewBtn presets[] = {
        {"view.iso", "等轴测", "box"},
        {"view.top", "俯视", "layers-3"},
        {"view.front", "前视", "square"},
        {"view.left", "左视", "columns-2"},
        {"view.fit", "贴合", "maximize-2"},
    };
    auto* presetGrid = new QGridLayout;
    presetGrid->setContentsMargins(0, 0, 0, 0);
    presetGrid->setHorizontalSpacing(4);
    presetGrid->setVerticalSpacing(4);
    int col = 0;
    int row = 0;
    for (const auto& spec : presets) {
        QAction* a = m_ribbon->action(QString::fromLatin1(spec.key));
        if (!a) continue;
        auto* btn = new QPushButton(Icons::get(QString::fromLatin1(spec.icon), icon),
                                    QString::fromUtf8(spec.text), m_viewPanel);
        btn->setObjectName(QStringLiteral("floatTool"));
        btn->setProperty("actionKey", QString::fromLatin1(spec.key));
        btn->setToolTip(a->toolTip());
        btn->setCursor(Qt::PointingHandCursor);
        btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(btn, &QPushButton::clicked, a, &QAction::trigger);
        bindToAction(btn, a);
        presetGrid->addWidget(btn, row, col);
        if (++col == 2) {
            col = 0;
            ++row;
        }
    }
    viewLayout->addLayout(presetGrid);

    auto* gridAction = m_ribbon->action(QStringLiteral("view.grid"));
    auto* axesAction = m_ribbon->action(QStringLiteral("view.axes"));
    if (gridAction && axesAction) {
        auto* toggles = new QWidget(m_viewPanel);
        auto* toggleRow = new QHBoxLayout(toggles);
        toggleRow->setContentsMargins(0, 0, 0, 0);
        toggleRow->setSpacing(4);
        auto* grid = new QPushButton(QStringLiteral("网格"), toggles);
        grid->setObjectName(QStringLiteral("floatTool"));
        grid->setProperty("actionKey", QStringLiteral("view.grid"));
        grid->setCheckable(true);
        grid->setChecked(gridAction->isChecked());
        grid->setCursor(Qt::PointingHandCursor);
        grid->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(grid, &QPushButton::clicked, gridAction, &QAction::trigger);
        bindToAction(grid, gridAction);
        auto* axes = new QPushButton(QStringLiteral("轴"), toggles);
        axes->setObjectName(QStringLiteral("floatTool"));
        axes->setProperty("actionKey", QStringLiteral("view.axes"));
        axes->setCheckable(true);
        axes->setChecked(axesAction->isChecked());
        axes->setCursor(Qt::PointingHandCursor);
        axes->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(axes, &QPushButton::clicked, axesAction, &QAction::trigger);
        bindToAction(axes, axesAction);
        toggleRow->addWidget(grid, 1);
        toggleRow->addWidget(axes, 1);
        viewLayout->addWidget(toggles);
    }
    root->addWidget(m_viewPanel);

    // ---------- 显示：着色 / 色带 / 点大小 / 法线线段 / LOD 点预算 ----------
    m_renderPanel = new QWidget(this);
    m_renderPanel->setObjectName(QStringLiteral("viewportSidePanel"));
    auto* renderLayout = new QVBoxLayout(m_renderPanel);
    renderLayout->setContentsMargins(8, 6, 8, 8);
    renderLayout->setSpacing(4);
    renderLayout->addWidget(makeSectionTitle(QStringLiteral("显示"), m_renderPanel));
    m_ribbon->createRenderControls(m_renderPanel);

    root->addWidget(m_renderPanel);
    root->addStretch(1);

    // 侧栏按钮不夺焦点：点完"网格/轴"后仍可直接 Space+左键平移视口。
    for (QAbstractButton* b : findChildren<QAbstractButton*>()) {
        b->setFocusPolicy(Qt::NoFocus);
    }

    applyStyle();
}

void ViewportControlsWidget::applyStyle() {
    const ThemeTokens& t = ThemeTokens::instance();
    const QString panelBg = t.value(QStringLiteral("surface"));
    const QString border = t.value(QStringLiteral("border"));
    const QString fg = t.value(QStringLiteral("fg"));
    const QString accent = t.value(QStringLiteral("accent"));
    const QString accentOn = t.value(QStringLiteral("accent-on"));
    const QString hoverBg = t.value(QStringLiteral("surface-warm"));
    const QString radius = t.value(QStringLiteral("radius-md"));
    const QString pad = QStringLiteral("5px 8px");

    // 常规侧栏面板：1px 边框 + 圆角，按钮默认透明底、悬停/选中才亮，
    // 避免整列按钮像表单一样厚重。全部颜色来自 Token，不写死色值。
    const QString sheet = QStringLiteral(
        "QWidget#viewportSidePanel { background: %1; border: 1px solid %2; "
        "border-radius: %3; }"
        "QLabel#sidePanelTitle { color: %4; font-size: 11px; font-weight: 600; "
        "padding: 0 0 2px 0; }"
        "QPushButton#floatTool { background: transparent; color: %4; border: 1px solid "
        "transparent; border-radius: %3; padding: %5; text-align: center; font-size: 12px; }"
        "QPushButton#floatTool:hover { background: %6; border-color: %2; }"
        "QPushButton#floatTool:checked { background: %7; color: %8; "
        "border-color: %7; font-weight: 600; }")
        .arg(panelBg, border, radius, fg, pad, hoverBg, accent, accentOn);
    m_viewPanel->setStyleSheet(sheet);
    m_renderPanel->setStyleSheet(sheet);
    if (m_layoutPanel) m_layoutPanel->setStyleSheet(sheet);
}

}  // namespace pcdv::app
