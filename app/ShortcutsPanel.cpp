#include "ShortcutsPanel.h"

#include "Icons.h"
#include "ThemeTokens.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace pcdv::app {

ShortcutsPanel::ShortcutsPanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("shortcutsPanel"));
    setFrameShape(QFrame::NoFrame);
    setFixedWidth(820);
    const ThemeTokens& t = ThemeTokens::instance();
    setStyleSheet(QStringLiteral(
        "QFrame#shortcutsPanel { background: %1; border: 1px solid %2; border-radius: %3; }"
        "QFrame#shortcutCard { background: %4; border: 1px solid %5; border-radius: %3; }"
        "QLabel#shortcutsTitle { color: %6; font-size: 15px; font-weight: 600; }"
        "QLabel#shortcutGroup { color: %7; font-size: 12px; font-weight: 600; }"
        "QLabel#shortcutKey { background: %8; color: %6; border: 1px solid %5; border-radius: 4px;"
        " padding: 1px 6px; font-family: %9; font-size: 11px; }"
        "QLabel#shortcutDesc { color: %7; font-size: 12px; }"
        "QPushButton#shortcutsCloseBtn { background: %8; color: %6; border: 1px solid %5;"
        " border-radius: 4px; padding: 4px 12px; }"
        "QPushButton#shortcutsCloseBtn:hover { border-color: %10; color: %10; }")
                      .arg(t.value(QStringLiteral("surface")),
                           t.value(QStringLiteral("border")),
                           t.value(QStringLiteral("radius-md")),
                           t.value(QStringLiteral("bg")),
                           t.value(QStringLiteral("border-soft")),
                           t.value(QStringLiteral("fg")),
                           t.value(QStringLiteral("fg-2")),
                           t.value(QStringLiteral("surface-warm")),
                           t.value(QStringLiteral("font-mono")),
                           t.value(QStringLiteral("accent"))));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 14, 18, 14);
    root->setSpacing(10);

    auto* head = new QHBoxLayout;
    head->setSpacing(8);
    auto* icon = new QLabel(this);
    icon->setPixmap(Icons::get(QStringLiteral("file-text"), 20, QStringLiteral("accent")).pixmap(20));
    head->addWidget(icon);
    m_title = new QLabel(QStringLiteral("快捷键与操作帮助"), this);
    m_title->setObjectName(QStringLiteral("shortcutsTitle"));
    head->addWidget(m_title);
    head->addStretch(1);
    m_close = new QPushButton(QStringLiteral("关闭 (Esc)"), this);
    m_close->setObjectName(QStringLiteral("shortcutsCloseBtn"));
    head->addWidget(m_close);
    root->addLayout(head);

    auto* grid = new QGridLayout;
    grid->setSpacing(10);
    addCard(grid, 0, 0, QStringLiteral("文件与数据"), {
        {QStringLiteral("Ctrl+K / Ctrl+Shift+P"), QStringLiteral("命令面板：搜索全部动作与页签")},
        {QStringLiteral("1 … 6"), QStringLiteral("切换页签：文件 / 去噪 / 配准 / 缺陷 / 测量 / 智能分割")},
        {QStringLiteral("拖拽到窗口"), QStringLiteral("直接导入点云或深度图（PLY/PCD/ASC/XYZ/OBJ/STL/PNG）")},
        {QStringLiteral("拖拽树节点"), QStringLiteral("配准页签把实体拖到「目标」/「源」输入")},
        {QStringLiteral("分割：Shift+左键"), QStringLiteral("在画布上添加背景点（排除区域）· 滚轮缩放 / 中键平移 / 双击适应")},
    });
    addCard(grid, 0, 1, QStringLiteral("执行与面板"), {
        {QStringLiteral("Esc"), QStringLiteral("中止当前页签运行中的推理")},
        {QStringLiteral("Enter（指令框）"), QStringLiteral("执行短指令：俯视 / 去噪推理 / 缺陷高亮 / 导出指标")},
        {QStringLiteral("Ctrl+H"), QStringLiteral("运行历史与对比（底部 Dock，选两条后「对比所选」）")},
        {QStringLiteral("Ctrl+`"), QStringLiteral("展开 / 收起 Console 运行日志")},
        {QStringLiteral("Ctrl+J"), QStringLiteral("打开 / 收起 AI 助手面板")},
        {QStringLiteral("F1 / Ctrl+/"), QStringLiteral("本快捷键与操作帮助")},
    });
    addCard(grid, 1, 0, QStringLiteral("视图与相机"), {
        {QStringLiteral("左键拖动"), QStringLiteral("旋转视角")},
        {QStringLiteral("中键拖动 / Space+左键"), QStringLiteral("平移视图")},
        {QStringLiteral("滚轮"), QStringLiteral("缩放（以光标为中心）")},
        {QStringLiteral("双击视口 / F"), QStringLiteral("贴合包围盒")},
        {QStringLiteral("G"), QStringLiteral("网格显示开关")},
        {QStringLiteral("Alt+左键框选"), QStringLiteral("统计框选点云点数与包围盒")},
        {QStringLiteral("Ctrl+左键点选"), QStringLiteral("读取点坐标（HUD 与状态栏同步）")},
        {QStringLiteral("右键视口"), QStringLiteral("视图预设菜单：等轴测 / 俯视 / 前视 / 左视 / 网格 / 坐标轴")},
    });
    addCard(grid, 1, 1, QStringLiteral("AI 助手"), {
        {QStringLiteral("文件 → AI 助手"), QStringLiteral("打开助手面板：配置 / 多会话 / 工具调用")},
        {QStringLiteral("审批条"), QStringLiteral("写操作需点「批准」才执行；拒绝回填 USER_REJECTED 且不落盘")},
        {QStringLiteral("ui_action 白名单"), QStringLiteral("视图 / 布局 / 页签 / 深度伪彩 / 缺陷高亮")},
        {QStringLiteral("无密钥"), QStringLiteral("离线指令模式：俯视 / 四视口 / 解释最近运行 / 对比 / 快照")},
    });
    root->addLayout(grid);

    auto* foot = new QLabel(
        QStringLiteral("提示：命令面板（Ctrl+K）支持动作名与关键词模糊匹配；运行历史里 Ctrl 多选两条可对比 digest 三态。"),
        this);
    foot->setObjectName(QStringLiteral("shortcutFoot"));
    foot->setStyleSheet(QStringLiteral("color:%1; font-size:11px;").arg(t.value(QStringLiteral("muted"))));
    root->addWidget(foot);

    connect(m_close, &QPushButton::clicked, this, [this]() { hide(); emit closed(); });
    setFocusPolicy(Qt::StrongFocus);
}

void ShortcutsPanel::addCard(QGridLayout* grid, int col, int row, const QString& title,
                             const QList<QPair<QString, QString>>& rows) {
    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("shortcutCard"));
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(12, 10, 12, 10);
    lay->setSpacing(6);
    auto* head = new QLabel(title, card);
    head->setObjectName(QStringLiteral("shortcutGroup"));
    lay->addWidget(head);
    for (const auto& r : rows) {
        auto* line = new QHBoxLayout;
        line->setSpacing(8);
        auto* key = new QLabel(r.first, card);
        key->setObjectName(QStringLiteral("shortcutKey"));
        key->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        key->setFixedWidth(150);
        auto* desc = new QLabel(r.second, card);
        desc->setObjectName(QStringLiteral("shortcutDesc"));
        desc->setWordWrap(true);
        line->addWidget(key, 0, Qt::AlignTop);
        line->addWidget(desc, 1);
        lay->addLayout(line);
        m_keys.append(r.first);
        ++m_rows;
    }
    lay->addStretch(1);
    grid->addWidget(card, row, col);
}

QString ShortcutsPanel::titleText() const { return m_title ? m_title->text() : QString(); }

void ShortcutsPanel::popupCentered(QWidget* host) {
    if (!host) return;
    adjustSize();
    const QSize s = sizeHint().expandedTo(QSize(820, 0));
    resize(820, sizeHint().height());
    const QPoint topLeft = host->rect().center() - QPoint(width() / 2, height() / 2);
    move(QPoint(qMax(8, topLeft.x()), qMax(8, topLeft.y())));
    show();
    raise();
    setFocus(Qt::OtherFocusReason);
}

void ShortcutsPanel::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        hide();
        emit closed();
        event->accept();
        return;
    }
    QFrame::keyPressEvent(event);
}

}  // namespace pcdv::app
