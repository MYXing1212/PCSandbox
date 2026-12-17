#include "ThemeManager.h"

#include "Icons.h"

#include <QApplication>
#include <QFont>
#include <QPalette>
#include <QRegularExpression>
#include <QTimer>
#include <QWidget>

#include <SARibbonGlobal.h>
#include <SARibbonMainWindow.h>

namespace pcdv::app {
namespace {

/** 设计 Token 的 rgba 第四位是 CSS 0-1 小数；Qt QSS 需要 0-255 或百分比。 */
QString qssColor(const QString& tokenValue) {
    static const QRegularExpression rx(
        QStringLiteral("^rgba\\(\\s*(\\d+)\\s*,\\s*(\\d+)\\s*,\\s*(\\d+)\\s*,\\s*([0-9.]+)\\s*\\)$"));
    const QRegularExpressionMatch m = rx.match(tokenValue);
    if (!m.hasMatch()) return tokenValue;
    bool ok = false;
    const double alpha = m.captured(4).toDouble(&ok);
    if (!ok || alpha > 1.0) return tokenValue;
    return QStringLiteral("rgba(%1,%2,%3,%4%)")
        .arg(m.captured(1), m.captured(2), m.captured(3))
        .arg(QString::number(qRound(alpha * 100.0)));
}

}  // namespace

ThemeManager& ThemeManager::instance() {
    static ThemeManager instance;
    return instance;
}

bool ThemeManager::initialize() {
    m_ready = ThemeTokens::instance().load();
    return m_ready;
}

void ThemeManager::applyToApplication() {
    if (!m_ready) return;
    const ThemeTokens& t = ThemeTokens::instance();

    // 1) 调色板打底：SARibbon / 原生控件里有大量不经过 QSS 的 palette 绘制，
    //    只设 stylesheet 会留下浅灰底与黑字（截图里的浅色 Ribbon 即由此而来）。
    QPalette pal = QApplication::palette();
    pal.setColor(QPalette::Window, t.color(QStringLiteral("bg")));
    pal.setColor(QPalette::WindowText, t.color(QStringLiteral("fg")));
    pal.setColor(QPalette::Base, t.color(QStringLiteral("bg")));
    pal.setColor(QPalette::AlternateBase, t.color(QStringLiteral("surface")));
    pal.setColor(QPalette::Text, t.color(QStringLiteral("fg")));
    pal.setColor(QPalette::Button, t.color(QStringLiteral("surface-warm")));
    pal.setColor(QPalette::ButtonText, t.color(QStringLiteral("fg")));
    pal.setColor(QPalette::Highlight, t.color(QStringLiteral("accent")));
    pal.setColor(QPalette::HighlightedText, t.color(QStringLiteral("accent-on")));
    pal.setColor(QPalette::Link, t.color(QStringLiteral("accent")));
    pal.setColor(QPalette::ToolTipBase, t.color(QStringLiteral("surface-warm")));
    pal.setColor(QPalette::ToolTipText, t.color(QStringLiteral("fg")));
    pal.setColor(QPalette::Disabled, QPalette::WindowText, t.color(QStringLiteral("meta")));
    pal.setColor(QPalette::Disabled, QPalette::Text, t.color(QStringLiteral("meta")));
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, t.color(QStringLiteral("meta")));
    QApplication::setPalette(pal);

    // 2) 全局字体统一：QSS 的 font-family 逗号列表在 Qt 上解析不稳定，
    //    这里用 token 的首个字体族直接设应用字体，未显式声明的控件一律继承。
    QString family = t.value(QStringLiteral("font-display"));
    static const QRegularExpression firstFamily(QStringLiteral("\"([^\"]+)\""));
    const QRegularExpressionMatch familyMatch = firstFamily.match(family);
    if (familyMatch.hasMatch()) family = familyMatch.captured(1);
    if (!family.isEmpty()) {
        QFont font = QApplication::font();
        font.setFamily(family);
        font.setPointSizeF(9.0);  // 12px @96dpi
        QApplication::setFont(font);
    }

    // 3) 全局 QSS（细部样式）
    qApp->setStyleSheet(stylesheet());

    // 4) SARibbon 自身默认走 Office2013 浅色主题。头文件明确要求构造函数里
    //    用 QTimer 延后设置，否则不完全生效；随后把我们的 QSS 挂到主窗口，
    //    确保覆盖 SARibbon 内置 QSS（控件级 stylesheet 优先级高于 application 级）。
    QTimer::singleShot(0, qApp, []() {
        const QString qss = ThemeManager::instance().stylesheet();
        const QWidgetList windows = QApplication::topLevelWidgets();
        for (QWidget* w : windows) {
            auto* mw = qobject_cast<SARibbonMainWindow*>(w);
            if (!mw) continue;
            mw->setRibbonTheme(SARibbonTheme::RibbonThemeDark);
            mw->setStyleSheet(qss);
        }
    });
}

QString ThemeManager::fontFamily(const QString& kind) const {
    const QString key = (kind == QStringLiteral("mono")) ? QStringLiteral("font-mono")
                                                         : QStringLiteral("font-display");
    return ThemeTokens::instance().value(key);
}

QString ThemeManager::fontDecl(const QString& sizeToken, const QString& weightToken,
                               bool mono) const {
    const ThemeTokens& t = ThemeTokens::instance();
    // Qt QSS 的 font 简写不接受逗号分隔的字体族列表，必须分列声明。
    return QStringLiteral("font-family: %1; font-size: %2; font-weight: %3;")
        .arg(t.value(mono ? QStringLiteral("font-mono") : QStringLiteral("font-display")),
             t.value(sizeToken), t.value(weightToken));
}

QString ThemeManager::iconPath(const QString& name) const {
    // 扩展语义由 Icons 层明确指定前缀；这里只做默认官方库映射。
    return QStringLiteral(":/icons/lucide/") + name + QStringLiteral(".svg");
}

pcdv::render::RendererPalette ThemeManager::rendererPalette() const {
    using pcdv::render::RendererPalette;
    const ThemeTokens& t = ThemeTokens::instance();
    auto rgb = [&t](const char* key) {
        return RendererPalette::fromHex(t.value(QString::fromLatin1(key)).toStdString());
    };
    RendererPalette p;
    p.viewportBg1 = rgb("viewport-bg-1");
    p.viewportBg2 = rgb("viewport-bg-2");
    p.gridLine = rgb("grid-line");
    p.axisX = rgb("axis-x");
    p.axisY = rgb("axis-y");
    p.axisZ = rgb("axis-z");
    p.normalLine = rgb("normal-line");
    p.nanPoint = rgb("nan-point");
    p.selection = RendererPalette::fromHex(t.value("selection-solid").toStdString());
    p.defectOk = rgb("defect-ok");
    p.defectNg = rgb("defect-ng");
    return p;
}

pcdv::render::HudStyle ThemeManager::hudStyle() const {
    const ThemeTokens& t = ThemeTokens::instance();
    pcdv::render::HudStyle s;
    s.text = t.color("fg-2");
    s.meta = t.color("meta");
    s.accent = t.color("accent");
    s.boxFill = t.color("box-select-fill");
    s.boxBorder = t.color("accent");
    s.monoFamily = fontFamily(QStringLiteral("mono"));
    return s;
}

void ThemeManager::appendRibbonRules(QStringList& qss) const {
    const ThemeTokens& t = ThemeTokens::instance();
    qss << QStringLiteral("SARibbonBar { background: %1; border: 0; }")
               .arg(t.value("surface"));
    qss << QStringLiteral("SARibbonTabBar { background: %1; border-bottom: 1px solid %2; }")
               .arg(t.value("bg"), t.value("border"));
    // 标题栏（含右上角最小化/最大化/关闭）：与页签条同底，避免出现浅色隔离条。
    qss << QStringLiteral("SARibbonSystemButtonBar { background: %1; border: 0; }")
               .arg(t.value("bg"));
    qss << QStringLiteral("SARibbonButtonGroupWidget#SASystemButtonGroup { background: %1; }")
               .arg(t.value("bg"));
    // 未选中页签保留同宽隐形底线，切换时不跳动；选中用 token 的 3px accent 蓝线。
    qss << QStringLiteral("SARibbonTabBar::tab { background: %1; color: %2; padding: %3 %4; "
                          "margin-right: %5; border: 0; border-bottom: 3px solid %1; %6 }")
               .arg(t.value("bg"), t.value("fg-2"), t.value("space-2"), t.value("space-4"),
                    t.value("space-1"), fontDecl("text-md", "weight-medium", false));
    qss << QStringLiteral("SARibbonTabBar::tab:hover { background: %1; color: %2; "
                          "border-bottom-color: %3; }")
               .arg(t.value("surface-warm"), t.value("fg"), t.value("muted"));
    qss << QStringLiteral("SARibbonTabBar::tab:selected { background: %1; color: %2; "
                          "border-bottom: %3; %4 }")
               .arg(t.value("surface"), t.value("accent"),
                    t.value("ribbon-tab-active-underline"),
                    fontDecl("text-md", "weight-semibold", false));
    qss << QStringLiteral("SARibbonCategory { background: %1; }").arg(t.value("surface"));
    // Panel 之间的竖向物理分隔：border-left 用比外框更亮的 border，模块一眼可分。
    // 注意不能用 margin/padding：SARibbon 自己管理面板内边距，QSS 再叠加会挤掉
    // 大按钮的图标高度，导致图标被拉伸压扁。
    qss << QStringLiteral("SARibbonPanel { background: %1; border: 1px solid %2; "
                          "border-left: 1px solid %3; border-radius: %4; }")
               .arg(t.value("surface"), t.value("border-soft"), t.value("border"),
                    t.value("radius-md"));
    qss << QStringLiteral("SARibbonPanel > QLabel { color: %1; font-size: %2; }")
               .arg(t.value("fg-2"), t.value("text-xs"));
    // Ribbon 按钮的 hover / checked / disabled 反馈（SARibbonToolButton 为自定义按钮类）。
    qss << QStringLiteral("SARibbonToolButton { background: transparent; border: 1px solid "
                          "transparent; border-radius: %1; }")
               .arg(t.value("radius-sm"));
    qss << QStringLiteral("SARibbonToolButton:hover { background: %1; border-color: %2; }")
               .arg(t.value("surface-warm"), t.value("border"));
    qss << QStringLiteral("SARibbonToolButton:checked { background: %1; border-color: %2; }")
               .arg(qssColor(t.value("selection-bg")), t.value("accent"));
    qss << QStringLiteral("SARibbonToolButton:disabled { color: %1; }")
               .arg(t.value("meta"));
    // 每页签唯一主按钮：accent 实底 + 白字，建立操作层级。
    qss << QStringLiteral("SARibbonToolButton#primary { background: %1; color: %2; "
                          "border: 1px solid %1; border-radius: %3; }")
               .arg(t.value("accent"), t.value("accent-on"), t.value("radius-md"));
    qss << QStringLiteral("SARibbonToolButton#primary:hover { background: %1; "
                          "border-color: %1; }")
               .arg(t.value("accent-hover"));
    qss << QStringLiteral("SARibbonToolButton#primary:pressed { background: %1; "
                          "border-color: %1; }")
               .arg(t.value("accent-active"));
    qss << QStringLiteral("SARibbonToolButton#primary:disabled { background: %1; "
                          "color: %2; border-color: %1; }")
               .arg(t.value("surface"), t.value("meta"));
}

void ThemeManager::appendControlRules(QStringList& qss) const {
    const ThemeTokens& t = ThemeTokens::instance();

    // ---------- 基础层 / 层次 ----------
    qss << QStringLiteral("QWidget { %1 color: %2; }")
               .arg(fontDecl("text-sm", "weight-regular", false), t.value("fg"));
    qss << QStringLiteral("QMainWindow, QWidget#centralWidget { background: %1; color: %2; }")
               .arg(t.value("bg"), t.value("fg"));

    // 面板之间的物理分隔：Dock 之间用更宽的 separator + 加粗标题底线，
    // 让“数据树 / 视口 / 属性 / Console”四块一眼可分，不再糊成一片。
    qss << QStringLiteral("QMainWindow::separator { background: %1; width: %2; height: %2; "
                          "border: 0; }")
               .arg(t.value("border"), t.value("splitter-width"));
    qss << QStringLiteral("QDockWidget { background: %1; color: %2; }")
               .arg(t.value("surface"), t.value("fg"));
    qss << QStringLiteral("QDockWidget::title { background: %1; color: %2; text-align: left; "
                          "padding: %3 %4; border-bottom: %5 solid %6; %7 }")
               .arg(t.value("surface-warm"), t.value("fg"), t.value("space-1"),
                    t.value("space-3"), t.value("panel-border-width"), t.value("border"),
                    fontDecl("text-sm", "weight-semibold", false));
    qss << QStringLiteral("QDockWidget > QFrame { background: %1; }").arg(t.value("surface"));
    // Console 用更深的底色与独立标题色，收起时也像一条工业控制台窄条。
    qss << QStringLiteral("QDockWidget#consoleDock, QDockWidget#consoleDock > QFrame "
                          "{ background: %1; }")
               .arg(t.value("bg"));
    qss << QStringLiteral("QDockWidget#consoleDock::title { background: %1; color: %2; "
                          "text-align: left; padding: %3 %4; }")
               .arg(t.value("bg"), t.value("fg-2"), t.value("space-1"), t.value("space-3"));

    // ---------- 数据树 ----------
    qss << QStringLiteral("QTreeWidget, QTreeView, QListView { background: %1; "
                          "alternate-background-color: %2; color: %3; border: 1px solid %4; "
                          "border-radius: %5; %6 }")
               .arg(t.value("surface"), t.value("surface-warm"), t.value("fg"),
                    t.value("border"), t.value("radius-sm"),
                    fontDecl("text-sm", "weight-regular", false));
    qss << QStringLiteral("QTreeWidget::item, QTreeView::item, QListView::item { "
                          "padding: %1 %2; border-bottom: 1px solid %3; }")
               .arg(t.value("space-1"), t.value("space-2"), t.value("border-soft"));
    qss << QStringLiteral("QTreeWidget::item:hover, QTreeView::item:hover, "
                          "QListView::item:hover { background: %1; }")
               .arg(t.value("surface-warm"));
    // 选中整行深蓝实底（不是半透明叠加），层级层级一眼可辨。
    qss << QStringLiteral("QTreeWidget::item:selected, QTreeView::item:selected, "
                          "QListView::item:selected { background: %1; color: %2; }")
               .arg(t.value("tree-selection-bg"), t.value("fg"));
    // 树节点缩进引导线：只给有兄弟/子节点的分支画竖线，避免整列都是线。
    qss << QStringLiteral("QTreeView::branch:has-siblings:adjoins-item, "
                          "QTreeView::branch:!has-children:has-siblings { "
                          "border: 0; border-left: 1px solid %1; background: %2; }")
               .arg(t.value("branch-line"), t.value("surface"));
    qss << QStringLiteral("QTreeView::branch:has-children:!has-siblings:closed, "
                          "QTreeView::branch:closed:has-children:has-siblings { "
                          "border: 0; background: %1; }")
               .arg(t.value("surface"));
    // 表头比面板更深一档 + 加粗底线，且由 DBTreeWidget 固定高度、禁止拖动。
    // 关掉 stretchLastSection 后，最后一列右侧会露出一块默认白色的空白，
    // 必须把 QHeaderView 本体也刷成表头底色。
    qss << QStringLiteral("QHeaderView { background: %1; border: 0; }")
               .arg(t.value("tree-header-bg"));
    qss << QStringLiteral("QHeaderView::section { background: %1; color: %2; "
                          "padding: %3 %4; border: 0; border-bottom: %5 solid %6; %7 }")
               .arg(t.value("tree-header-bg"), t.value("fg-2"), t.value("space-1"),
                    t.value("space-2"), t.value("panel-border-width"), t.value("border"),
                    fontDecl("text-xs", "weight-medium", false));

    // ---------- 输入控件 ----------
    qss << QStringLiteral("QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox { background: %1; "
                          "color: %2; border: 1px solid %3; border-radius: %4; "
                          "padding: %5 %6; selection-background-color: %7; %8 }")
               .arg(t.value("bg"), t.value("fg"), t.value("border"), t.value("radius-sm"),
                    t.value("space-1"), t.value("space-2"), qssColor(t.value("selection-bg")),
                    fontDecl("text-sm", "weight-regular", false));
    qss << QStringLiteral("QLineEdit:hover, QSpinBox:hover, QDoubleSpinBox:hover "
                          "{ border: 1px solid %1; }")
               .arg(t.value("muted"));
    qss << QStringLiteral("QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus "
                          "{ border: 1px solid %1; }")
               .arg(t.value("accent"));
    qss << QStringLiteral("QComboBox QAbstractItemView { background: %1; color: %2; "
                          "border: 1px solid %3; selection-background-color: %4; "
                          "padding: %5; }")
               .arg(t.value("surface-warm"), t.value("fg"), t.value("border"),
                    qssColor(t.value("selection-bg")), t.value("space-1"));
    qss << QStringLiteral("QCheckBox, QRadioButton { color: %1; spacing: %2; }")
               .arg(t.value("fg"), t.value("space-1"));
    qss << QStringLiteral("QCheckBox::indicator, QRadioButton::indicator { width: %1; "
                          "height: %1; border: 1px solid %2; border-radius: %3; "
                          "background: %4; }")
               .arg(t.value("icon-inline"), t.value("border"), t.value("radius-sm"),
                    t.value("bg"));
    qss << QStringLiteral("QRadioButton::indicator { border-radius: %1; }")
               .arg(t.value("radius-pill"));
    qss << QStringLiteral("QCheckBox::indicator:checked, "
                          "QRadioButton::indicator:checked { background: %1; "
                          "border-color: %1; }")
               .arg(t.value("accent"));

    // ---------- 按钮 ----------
    qss << QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %3; "
                          "border-radius: %4; padding: %5 %6; %7 }")
               .arg(t.value("surface-warm"), t.value("fg"), t.value("border"),
                    t.value("radius-md"), t.value("space-1"), t.value("space-3"),
                    fontDecl("text-sm", "weight-medium", false));
    qss << QStringLiteral("QPushButton:hover { background: %1; border-color: %2; }")
               .arg(t.value("surface"), t.value("muted"));
    qss << QStringLiteral("QPushButton:pressed { background: %1; border-color: %2; }")
               .arg(t.value("bg"), t.value("accent"));
    qss << QStringLiteral("QPushButton:checked { background: %1; border-color: %2; "
                          "color: %3; }")
               .arg(qssColor(t.value("selection-bg")), t.value("accent"), t.value("fg"));
    qss << QStringLiteral("QPushButton:disabled { background: %1; color: %2; "
                          "border-color: %1; }")
               .arg(t.value("surface"), t.value("meta"));
    qss << QStringLiteral("QPushButton#primary { background: %1; color: %2; border: 0; "
                          "border-radius: %3; padding: %4 %5; %6 }")
               .arg(t.value("accent"), t.value("accent-on"), t.value("radius-md"),
                    t.value("space-1"), t.value("space-4"),
                    fontDecl("text-sm", "weight-medium", false));
    qss << QStringLiteral("QPushButton#primary:hover { background: %1; }")
               .arg(t.value("accent-hover"));
    qss << QStringLiteral("QPushButton#primary:pressed { background: %1; }")
               .arg(t.value("accent-active"));
    qss << QStringLiteral("QPushButton#primary:disabled { background: %1; color: %2; }")
               .arg(t.value("surface"), t.value("meta"));

    // ---------- 可交互反馈：ComboBox / 分段按钮 / 滑轨 ----------
    // QComboBox 必须有明确的 hover / focus / 下拉箭头区反馈，避免被误读为纯文本。
    qss << QStringLiteral("QComboBox:hover { border: 1px solid %1; background: %2; }")
               .arg(t.value("muted"), t.value("surface-warm"));
    qss << QStringLiteral("QComboBox:focus, QComboBox:on { border: 1px solid %1; }")
               .arg(t.value("accent"));
    // 一旦用 QSS 接管 drop-down，Qt 就不再画原生箭头——必须显式给 ::down-arrow 指定
    // 着色后的图标，否则下拉框看起来就是个纯文本框（不易发现可点，也没有展开暗示）。
    const QString chevron = Icons::qssUrl(QStringLiteral("chevron-down"),
                                          QStringLiteral("fg-2"));
    qss << QStringLiteral("QComboBox::drop-down { border: 0; border-left: 1px solid %1; "
                          "width: %2; }")
               .arg(t.value("border"), t.value("icon-button"));
    if (!chevron.isEmpty()) {
        const int arrow = static_cast<int>(t.number(QStringLiteral("icon-inline"))) - 2;
        qss << QStringLiteral("QComboBox::down-arrow { image: url(\"%1\"); "
                              "width: %2px; height: %2px; }")
                   .arg(chevron)
                   .arg(arrow);
    }
    qss << QStringLiteral("QComboBox::drop-down:hover { background: %1; "
                          "border-left-color: %2; }")
               .arg(t.value("surface-warm"), t.value("accent"));
    qss << QStringLiteral("QComboBox QAbstractItemView::item:hover { background: %1; }")
               .arg(t.value("surface-warm"));
    // QSpinBox 的上下箭头由原生 style 画，深色主题下是一对发亮的小三角 + 一块黑底，
    // 很像坏掉的控件。这里直接收掉按钮宽度，数值仍可键盘输入/滚轮调整。
    qss << QStringLiteral("QSpinBox::up-button, QSpinBox::down-button { width: 0; "
                          "border: 0; }");

    // 分段按钮（QButtonGroup + checkable QPushButton#segmented）：选中为 accent 实底。
    qss << QStringLiteral("QPushButton#segmented { background: %1; color: %2; "
                          "border: 1px solid %3; border-radius: %4; padding: %5 %6; %7 }")
               .arg(t.value("surface"), t.value("fg-2"), t.value("border"),
                    t.value("radius-sm"), t.value("space-1"), t.value("space-2"),
                    fontDecl("text-xs", "weight-medium", false));
    qss << QStringLiteral("QPushButton#segmented:hover { background: %1; color: %2; "
                          "border-color: %3; }")
               .arg(t.value("surface-warm"), t.value("fg"), t.value("muted"));
    qss << QStringLiteral("QPushButton#segmented:checked { background: %1; color: %2; "
                          "border-color: %1; }")
               .arg(t.value("accent"), t.value("accent-on"));
    qss << QStringLiteral("QPushButton#segmented:checked:hover { background: %1; "
                          "border-color: %1; }")
               .arg(t.value("accent-hover"));
    qss << QStringLiteral("QPushButton#segmented:disabled { background: %1; color: %2; "
                          "border-color: %3; }")
               .arg(t.value("surface"), t.value("meta"), t.value("border-soft"));

    // 滑轨：4px groove + accent 已走段 + 圆形 handle。
    // 之前 handle 是 16px 白底 + 2px 蓝边，在深色面板上像一块白方块；改为 accent 实心圆
    // 加深色描边，直径收到 14px，与 4px 轨道比例正常。
    const int groove = qMax(4, static_cast<int>(t.number(QStringLiteral("space-1"))));
    // handle 的 width/height 是内容盒，还要加上 2px 描边才是实际直径。
    const int handle = 12;
    const int total = handle + 4;
    const int margin = qMax(0, (total - groove) / 2);
    const QString groovePx = QString::number(groove) + QStringLiteral("px");
    const QString handlePx = QString::number(handle) + QStringLiteral("px");
    const QString marginPx = QString::number(-margin) + QStringLiteral("px 0");
    // Qt QSS 的滑块有两个坑，踩过就别再改回去了：
    //  1) groove 一旦写了 height，它的 background 会被底层 style 顶掉（画出满高的宽槽）；
    //     但 height 仍然决定了 sub-page/add-page 的几何高度 —— 所以细轨道必须靠它们画。
    //  2) handle 的 width/height 是内容盒，实际直径 = 尺寸 + 2×描边；圆角要按实际直径取半，
    //     用 radius-pill(9999px) 会被判无效退化成方块。
    qss << QStringLiteral("QSlider::groove:horizontal { height: %1; background: %2; "
                          "border: 0; }")
               .arg(groovePx, t.value("surface-warm"));
    qss << QStringLiteral("QSlider::sub-page:horizontal { background: %1; "
                          "border-radius: %2; }")
               .arg(t.value("accent"), QStringLiteral("2px"));
    qss << QStringLiteral("QSlider::add-page:horizontal { height: %1; background: %2; "
                          "border-radius: 2px; }")
               .arg(groovePx, t.value("border-soft"));
    qss << QStringLiteral("QSlider::handle:horizontal { width: %1; height: %1; "
                          "margin: %2; border: 2px solid %3; border-radius: %4; "
                          "background: %5; }")
               .arg(handlePx, marginPx, t.value("surface-warm"), QStringLiteral("8px"),
                    t.value("accent"));
    qss << QStringLiteral("QSlider::handle:horizontal:hover, "
                          "QSlider::handle:horizontal:pressed { background: %1; }")
               .arg(t.value("accent-hover"));
    qss << QStringLiteral("QSlider:disabled::handle:horizontal { background: %1; "
                          "border-color: %1; }")
               .arg(t.value("meta"));

    // ---------- 进度 / 分隔 ----------
    qss << QStringLiteral("QProgressBar { background: %1; border: 1px solid %2; "
                          "border-radius: %3; height: %4; text-align: center; color: %5; }")
               .arg(t.value("bg"), t.value("border-soft"), t.value("radius-pill"),
                    t.value("space-2"), t.value("fg-2"));
    qss << QStringLiteral("QProgressBar::chunk { background: %1; border-radius: %2; }")
               .arg(t.value("accent"), t.value("radius-pill"));
    qss << QStringLiteral("QSplitter::handle { background: %1; width: %2; }")
               .arg(t.value("border"), t.value("splitter-width"));
    qss << QStringLiteral("QSplitter::handle:hover { background: %1; }")
               .arg(t.value("accent"));

    // ---------- Console ----------
    qss << QStringLiteral("QPlainTextEdit#console { background: %1; color: %2; "
                          "border: 1px solid %3; border-radius: %4; padding: %5; %6 }")
               .arg(t.value("bg"), t.value("fg-2"), t.value("border"), t.value("radius-sm"),
                    t.value("space-2"), fontDecl("text-xs", "weight-regular", true));

    // ---------- 指标 / 属性 / 表单 ----------
    qss << QStringLiteral("QWidget#metricsPanel, QWidget#propertiesPanel { background: %1; }")
               .arg(t.value("surface"));
    // 22px 等宽数值：达标绿 / 超标红，只染数值不加彩色左边框。
    qss << QStringLiteral("QLabel#metricValue { color: %1; %2 }")
               .arg(t.value("fg"), fontDecl("text-xl", "weight-semibold", true));
    qss << QStringLiteral("QLabel#metricPass { color: %1; %2 }")
               .arg(t.value("success"), fontDecl("text-xl", "weight-semibold", true));
    qss << QStringLiteral("QLabel#metricFail { color: %1; %2 }")
               .arg(t.value("danger"), fontDecl("text-xl", "weight-semibold", true));
    qss << QStringLiteral("QLabel#metricBadgePass, QLabel#metricBadgeFail { %1 "
                          "padding: %2 %3; }")
               .arg(fontDecl("text-md", "weight-semibold", false), t.value("space-1"),
                    t.value("space-2"));
    qss << QStringLiteral("QLabel#metricBadgePass { color: %1; }")
               .arg(t.value("success"));
    qss << QStringLiteral("QLabel#metricBadgeFail { color: %1; }")
               .arg(t.value("danger"));
    qss << QStringLiteral("QLabel#metricBadgeWarn { color: %1; %2 "
                          "padding: %3 %4; }")
               .arg(t.value("warn"), fontDecl("text-md", "weight-semibold", false),
                    t.value("space-1"), t.value("space-2"));
    qss << QStringLiteral("QLabel#metricWarnNote { color: %1; font-size: %2; }")
               .arg(t.value("warn"), t.value("text-xs"));
    qss << QStringLiteral("QLabel#emptyHint { color: %1; font-size: %2; "
                          "padding: %3 %4; }")
               .arg(t.value("muted"), t.value("text-xs"), t.value("space-2"),
                    t.value("space-1"));
    // 属性面板空状态：深灰卡片 + accent 左引导条，替代散落的一行灰字。
    qss << QStringLiteral("QLabel#emptyHintBox { background: %1; color: %2; "
                          "border: 1px solid %3; border-left: 3px solid %4; "
                          "border-radius: %5; padding: %6 %7; min-width: 200px; }")
               .arg(t.value("surface-warm"), t.value("fg-2"), t.value("border-soft"),
                    t.value("accent"), t.value("radius-md"), t.value("space-4"),
                    t.value("space-3"));
    // 卡片式分组 + accent 左竖线标题。
    qss << QStringLiteral("QFrame#metricCard { background: %1; border: 1px solid %2; "
                          "border-radius: %3; }")
               .arg(t.value("surface-warm"), t.value("border-soft"), t.value("radius-md"));
    qss << QStringLiteral("QLabel#sectionTitle { color: %1; border-left: 3px solid %2; "
                          "padding-left: %3; %4 }")
               .arg(t.value("fg"), t.value("accent"), t.value("space-2"),
                    fontDecl("text-sm", "weight-semibold", false));
    qss << QStringLiteral("QLabel#formLabel { color: %1; %2 }")
               .arg(t.value("fg-2"), fontDecl("text-xs", "weight-medium", false));
    qss << QStringLiteral("QLabel#formValue { color: %1; padding: %2 0; %3 }")
               .arg(t.value("fg"), t.value("space-1"),
                    fontDecl("text-xs", "weight-regular", true));
    // 算法适用域/口径提示（UX-01/UX-06）：参数表单顶部 notice 卡片（info 左引导条）。
    qss << QStringLiteral("QLabel#formNotice { background: %1; color: %2; "
                          "border: 1px solid %3; border-left: 3px solid %4; "
                          "border-radius: %5; padding: %6 %7; font-size: %8; }")
               .arg(t.value("surface-warm"), t.value("fg-2"), t.value("border-soft"),
                    t.value("info"), t.value("radius-md"), t.value("space-2"),
                    t.value("space-3"), t.value("text-xs"));
    // 基元分割孔特征提示（UX-11）。
    qss << QStringLiteral("QLabel#metricPrimitiveHint { color: %1; font-size: %2; "
                          "background: %3; border-left: 3px solid %4; padding: %5 %6; "
                          "border-radius: %7; }")
               .arg(t.value("fg-2"), t.value("text-xs"), t.value("surface-warm"),
                    t.value("info"), t.value("space-1"), t.value("space-2"),
                    t.value("radius-sm"));

    // ---------- 状态栏：信息分组 + 坐标/场景统计 + 日志条 ----------
    qss << QStringLiteral("QStatusBar { background: %1; color: %2; "
                          "border-top: 1px solid %3; }")
               .arg(t.value("surface"), t.value("fg-2"), t.value("border"));
    qss << QStringLiteral("QStatusBar QLabel { color: %1; font-size: %2; }")
               .arg(t.value("fg-2"), t.value("text-xs"));
    qss << QStringLiteral("QStatusBar QLabel#statusSep { color: %1; padding: 0 %2; }")
               .arg(t.value("meta"), t.value("space-1"));
    qss << QStringLiteral("QStatusBar QLabel#statusCoord { color: %1; %2 }")
               .arg(t.value("fg"), fontDecl("text-xs", "weight-regular", true));
    qss << QStringLiteral("QStatusBar QLabel#statusStats { color: %1; }")
               .arg(t.value("fg-2"));
    // 日志条：独立圆点 + 等宽文本；失败/成功按语义色染色。
    qss << QStringLiteral("QStatusBar QLabel#logDot { background: %1; border-radius: %2; }")
               .arg(t.value("muted"), t.value("radius-pill"));
    qss << QStringLiteral("QStatusBar QLabel#logDotError { background: %1; "
                          "border-radius: %2; }")
               .arg(t.value("danger"), t.value("radius-pill"));
    qss << QStringLiteral("QStatusBar QLabel#logDotSuccess { background: %1; "
                          "border-radius: %2; }")
               .arg(t.value("success"), t.value("radius-pill"));
    qss << QStringLiteral("QStatusBar QLabel#statusLog { color: %1; %2 }")
               .arg(t.value("fg-2"), fontDecl("text-xs", "weight-regular", true));
    qss << QStringLiteral("QStatusBar QLabel#statusLogError { color: %1; %2 }")
               .arg(t.value("danger"), fontDecl("text-xs", "weight-regular", true));
    qss << QStringLiteral("QStatusBar QLabel#statusLogSuccess { color: %1; %2 }")
               .arg(t.value("success"), fontDecl("text-xs", "weight-regular", true));
    qss << QStringLiteral("QStatusBar QProgressBar { background: %1; border: 0; "
                          "height: %2; border-radius: %3; }")
               .arg(t.value("bg"), t.value("space-3"), t.value("radius-pill"));
    qss << QStringLiteral("QStatusBar QProgressBar::chunk { background: %1; "
                          "border-radius: %2; }")
               .arg(t.value("success"), t.value("radius-pill"));

    // ---------- 滚动条 ----------
    qss << QStringLiteral("QScrollBar:vertical { background: %1; width: %2; border: 0; "
                          "margin: 0; }")
               .arg(t.value("bg"), t.value("space-3"));
    qss << QStringLiteral("QScrollBar::handle:vertical { background: %1; "
                          "border-radius: %2; min-height: %3; }")
               .arg(t.value("border"), t.value("radius-sm"), t.value("space-4"));
    qss << QStringLiteral("QScrollBar::handle:vertical:hover { background: %1; }")
               .arg(t.value("muted"));
    qss << QStringLiteral("QScrollBar:horizontal { background: %1; height: %2; border: 0; "
                          "margin: 0; }")
               .arg(t.value("bg"), t.value("space-3"));
    qss << QStringLiteral("QScrollBar::handle:horizontal { background: %1; "
                          "border-radius: %2; min-width: %3; }")
               .arg(t.value("border"), t.value("radius-sm"), t.value("space-4"));
    qss << QStringLiteral("QScrollBar::handle:horizontal:hover { background: %1; }")
               .arg(t.value("muted"));
    qss << QStringLiteral("QScrollBar::add-line, QScrollBar::sub-line, "
                          "QScrollBar::add-page, QScrollBar::sub-page { background: %1; "
                          "border: 0; height: 0; width: 0; }")
               .arg(t.value("bg"));

    // ---------- 浮层 ----------
    qss << QStringLiteral("QToolTip { background: %1; color: %2; border: 1px solid %3; "
                          "padding: %4 %5; %6 }")
               .arg(t.value("surface-warm"), t.value("fg"), t.value("border"),
                    t.value("space-1"), t.value("space-2"),
                    fontDecl("text-xs", "weight-regular", false));
    qss << QStringLiteral("QMenu { background: %1; color: %2; border: 1px solid %3; "
                          "padding: %4 0; }")
               .arg(t.value("surface-warm"), t.value("fg"), t.value("border"),
                    t.value("space-1"));
    qss << QStringLiteral("QMenu::item { padding: %1 %2; }")
               .arg(t.value("space-1"), t.value("space-4"));
    qss << QStringLiteral("QMenu::item:selected { background: %1; color: %2; }")
               .arg(qssColor(t.value("selection-bg")), t.value("fg"));
    qss << QStringLiteral("QMenu::separator { height: 1px; background: %1; "
                          "margin: %2 %3; }")
               .arg(t.value("border"), t.value("space-1"), t.value("space-2"));
}

QString ThemeManager::stylesheet() const {
    if (!m_ready) return QString();
    QStringList qss;
    appendRibbonRules(qss);
    appendControlRules(qss);
    return qss.join(QLatin1Char('\n'));
}

}  // namespace pcdv::app
