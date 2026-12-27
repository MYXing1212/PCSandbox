#include "ToastHost.h"

#include "Icons.h"
#include "ThemeTokens.h"

#include <QDateTime>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QTimer>
#include <QVBoxLayout>

namespace pcdv::app {

ToastHost::ToastHost(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("toastHost"));
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAutoFillBackground(false);
    m_layout = new QVBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(6);
    m_layout->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
}

QString ToastHost::classify(const QString& text) const {
    const QString t = text.toLower();
    static const QStringList kErr{QStringLiteral("失败"), QStringLiteral("错误"), QStringLiteral("error"),
                                  QStringLiteral("无效"), QStringLiteral("无法"), QStringLiteral("不存在"),
                                  QStringLiteral("未就绪"), QStringLiteral("拒绝")};
    for (const QString& w : kErr)
        if (t.contains(w)) return QStringLiteral("error");
    static const QStringList kOk{QStringLiteral("已"), QStringLiteral("完成"), QStringLiteral("成功"),
                                 QStringLiteral("就绪"), QStringLiteral("通过")};
    for (const QString& w : kOk)
        if (t.contains(w)) return QStringLiteral("success");
    return QStringLiteral("info");
}

bool ToastHost::showMessage(const QString& text, const QString& level) {
    const QString clean = text.trimmed();
    if (clean.isEmpty()) return false;
    if (clean.contains(QStringLiteral("推理中"))) return false;  // 进度只走状态栏进度条
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    // 1s 内相同文案去重（多个控制器/状态栏同源广播时不刷屏）。
    if (clean == m_lastText && now - m_lastMs < 1000) return false;
    const QString lv = (level.isEmpty() || level == QStringLiteral("auto")) ? classify(clean) : level;
    addCard(clean, lv);
    m_lastText = clean;
    m_lastLevel = lv;
    m_lastMs = now;
    return true;
}

void ToastHost::addCard(const QString& text, const QString& level) {
    const ThemeTokens& t = ThemeTokens::instance();
    while (m_cards.size() >= 3) removeCard(m_cards.first());

    QString color = t.value(QStringLiteral("accent"));
    QString icon = QStringLiteral("circle-dot");
    if (level == QStringLiteral("success")) {
        color = t.value(QStringLiteral("success"));
        icon = QStringLiteral("circle-check");
    } else if (level == QStringLiteral("error")) {
        color = t.value(QStringLiteral("danger"));
        icon = QStringLiteral("circle-x");
    }

    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("toastCard"));
    card->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    card->setStyleSheet(QStringLiteral(
        "QFrame#toastCard { background: %1; border: 1px solid %2; border-left: 3px solid %3;"
        " border-radius: %4; }")
                            .arg(t.value(QStringLiteral("surface-warm")),
                                 t.value(QStringLiteral("border-soft")), color,
                                 t.value(QStringLiteral("radius-md"))));
    auto* lay = new QHBoxLayout(card);
    lay->setContentsMargins(10, 7, 12, 7);
    lay->setSpacing(8);
    const int iconSize = Icons::size(QStringLiteral("icon-button"));
    auto* ic = new QLabel(card);
    ic->setPixmap(Icons::get(icon, iconSize, level == QStringLiteral("success")
                                                   ? QStringLiteral("success")
                                                   : level == QStringLiteral("error")
                                                         ? QStringLiteral("danger")
                                                         : QStringLiteral("accent"))
                      .pixmap(iconSize));
    ic->setFixedSize(iconSize, iconSize);
    lay->addWidget(ic, 0, Qt::AlignTop);
    auto* label = new QLabel(text, card);
    label->setObjectName(QStringLiteral("toastText"));
    label->setWordWrap(true);
    label->setMaximumWidth(300);
    label->setStyleSheet(QStringLiteral("color:%1; font-size:12px;").arg(t.value(QStringLiteral("fg"))));
    lay->addWidget(label, 1);
    card->setMaximumWidth(420);
    m_layout->addWidget(card, 0, Qt::AlignHCenter);
    m_cards.append(card);
    card->show();
    updateGeometry();

    // QPointer 守卫：dismissAll() 提前销毁卡片后，旧计时器到点不会解引用悬垂指针。
    QPointer<QFrame> guard(card);
    QTimer::singleShot(3200, this, [this, guard]() {
        if (guard) removeCard(guard.data());
    });
}

void ToastHost::removeCard(QFrame* card) {
    if (!card) return;
    m_cards.removeAll(card);
    if (m_layout) m_layout->removeWidget(card);
    card->hide();
    card->deleteLater();
    updateGeometry();
}

void ToastHost::dismissAll() {
    const auto cards = m_cards;
    for (QFrame* c : cards) removeCard(c);
}

}  // namespace pcdv::app
