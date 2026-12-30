#include "CommandPalette.h"

#include "ThemeTokens.h"

#include "../common/Telemetry.h"

#include <QAction>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QScreen>
#include <QVBoxLayout>

#include <algorithm>

namespace pcdv::app {

namespace {

bool isSubsequence(const QString& needle, const QString& hay) {
    int j = 0;
    for (int i = 0; i < hay.size() && j < needle.size(); ++i)
        if (hay.at(i) == needle.at(j)) ++j;
    return j == needle.size();
}

int matchScore(const QString& q, const RibbonSetup::PaletteEntry& e) {
    if (q.isEmpty()) return 0;
    const QString title = e.title.toLower();
    const QString key = e.key.toLower();
    const QString cat = e.category.toLower();
    if (title.startsWith(q) || key.startsWith(q)) return 0;
    if (title.contains(q) || key.contains(q) || cat.contains(q)) return 1;
    if (isSubsequence(q, title)) return 2;
    return 99;
}

}  // namespace

CommandPalette::CommandPalette(RibbonSetup* ribbon, QWidget* parent)
    : QDialog(parent), m_ribbon(ribbon) {
    setObjectName(QStringLiteral("paletteFrame"));
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_DeleteOnClose, false);
    const ThemeTokens& t = ThemeTokens::instance();
    const int w = t.number(QStringLiteral("commandPaletteWidth")) > 0
                      ? static_cast<int>(t.number(QStringLiteral("commandPaletteWidth")))
                      : 560;
    setFixedWidth(w);
    setStyleSheet(QStringLiteral(
        "QDialog#paletteFrame{background:%1;border:1px solid %2;border-radius:6px;}"
        "QLineEdit#paletteInput{background:%3;color:%4;border:none;border-bottom:1px solid %2;"
        "padding:8px 10px;font-size:14px;}"
        "QListWidget#paletteList{background:transparent;color:%4;border:none;outline:none;}"
        "QListWidget#paletteList::item{padding:6px 10px;}"
        "QListWidget#paletteList::item:selected{background:%5;color:%6;}"
        "QLabel#paletteHint{color:%7;padding:4px 10px;font-size:12px;}")
                      .arg(t.value(QStringLiteral("surface")),
                           t.value(QStringLiteral("border-soft")),
                           t.value(QStringLiteral("bg")),
                           t.value(QStringLiteral("fg")),
                           t.value(QStringLiteral("accent")),
                           t.value(QStringLiteral("accent-on")),
                           t.value(QStringLiteral("muted"))));

    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(1, 1, 1, 1);
    lay->setSpacing(0);
    m_input = new QLineEdit(this);
    m_input->setObjectName(QStringLiteral("paletteInput"));
    m_input->setPlaceholderText(QStringLiteral("输入命令名或关键词（如：俯视 / 运行历史 / 缺陷推理）"));
    m_input->installEventFilter(this);
    lay->addWidget(m_input);

    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("paletteList"));
    m_list->setIconSize(QSize(16, 16));
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setMaximumHeight(8 * 34 + 4);
    m_list->installEventFilter(this);
    lay->addWidget(m_list);

    m_hint = new QLabel(QStringLiteral("↑↓ 选择 · Enter 执行 · Esc 关闭"), this);
    m_hint->setObjectName(QStringLiteral("paletteHint"));
    lay->addWidget(m_hint);

    connect(m_input, &QLineEdit::textChanged, this, [this](const QString&) { rebuild(); });
    connect(m_input, &QLineEdit::returnPressed, this, &CommandPalette::executeCurrent);
    connect(m_list, &QListWidget::itemActivated, this, [this](QListWidgetItem*) { executeCurrent(); });
}

void CommandPalette::openPalette() {
    m_input->clear();
    rebuild();
    if (QWidget* p = parentWidget()) {
        adjustSize();
        const QPoint topCenter = p->mapToGlobal(QPoint((p->width() - width()) / 2, 72));
        move(topCenter);
    }
    show();
    raise();
    activateWindow();
    m_input->setFocus(Qt::PopupFocusReason);
    pcdv::Telemetry::event("palette_opened", "ui");
}

void CommandPalette::closePalette() { hide(); }

void CommandPalette::setQuery(const QString& text) {
    m_input->setText(text);
    rebuild();
}

void CommandPalette::rebuild() {
    const QString q = m_input->text().trimmed().toLower();
    struct Scored {
        int score;
        RibbonSetup::PaletteEntry e;
    };
    QList<Scored> hits;
    if (m_ribbon) {
        for (const RibbonSetup::PaletteEntry& e : m_ribbon->paletteEntries()) {
            const int s = matchScore(q, e);
            if (s < 99) hits.append({s, e});
        }
    }
    std::sort(hits.begin(), hits.end(), [](const Scored& a, const Scored& b) {
        if (a.score != b.score) return a.score < b.score;
        if (a.e.category != b.e.category) return a.e.category < b.e.category;
        return a.e.title < b.e.title;
    });
    m_visible.clear();
    m_list->clear();
    for (const Scored& s : hits) {
        m_visible.append(s.e);
        auto* item = new QListWidgetItem(s.e.icon, QStringLiteral("%1    %2").arg(s.e.title, s.e.category));
        item->setData(Qt::UserRole, s.e.key);
        item->setToolTip(s.e.key);
        m_list->addItem(item);
    }
    if (!m_visible.isEmpty()) m_list->setCurrentRow(0);
    m_hint->setText(m_visible.isEmpty()
                        ? QStringLiteral("没有匹配的命令 — 换个关键词，或 Esc 关闭")
                        : QStringLiteral("↑↓ 选择 · Enter 执行 · Esc 关闭 · 共 %1 条").arg(m_visible.size()));
}

int CommandPalette::visibleCount() const { return static_cast<int>(m_visible.size()); }

QString CommandPalette::currentKey() const {
    const QListWidgetItem* it = m_list->currentItem();
    return it ? it->data(Qt::UserRole).toString() : QString();
}

QStringList CommandPalette::visibleKeys() const {
    QStringList keys;
    for (const RibbonSetup::PaletteEntry& e : m_visible) keys.append(e.key);
    return keys;
}

void CommandPalette::moveSelection(int delta) {
    if (m_visible.isEmpty()) return;
    int row = m_list->currentRow() + delta;
    if (row < 0) row = static_cast<int>(m_visible.size()) - 1;
    if (row >= m_visible.size()) row = 0;
    m_list->setCurrentRow(row);
}

void CommandPalette::executeCurrent() {
    const QString key = currentKey();
    if (key.isEmpty()) return;
    closePalette();
    if (m_ribbon) {
        if (QAction* a = m_ribbon->action(key)) a->trigger();  // 只 trigger，不手工翻转 checkable
    }
    emit commandTriggered(key);
    if (QWidget* p = parentWidget()) p->setFocus();
}

bool CommandPalette::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (ke->key() == Qt::Key_Down) {
            moveSelection(1);
            return true;
        }
        if (ke->key() == Qt::Key_Up) {
            moveSelection(-1);
            return true;
        }
        if (ke->key() == Qt::Key_Escape) {
            closePalette();
            if (QWidget* p = parentWidget()) p->setFocus();
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

void CommandPalette::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        closePalette();
        if (QWidget* p = parentWidget()) p->setFocus();
        return;
    }
    QDialog::keyPressEvent(event);
}

}  // namespace pcdv::app
