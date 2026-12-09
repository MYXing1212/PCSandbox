#include "ConsoleWidget.h"

#include "ThemeTokens.h"

#include <QColor>
#include <QMetaObject>
#include <QTextCursor>

namespace pcdv::app {

ConsoleWidget* ConsoleWidget::s_instance = nullptr;

ConsoleWidget::ConsoleWidget(QWidget* parent) : QPlainTextEdit(parent) {
    setObjectName(QStringLiteral("console"));
    setReadOnly(true);
    setMaximumBlockCount(5000);
    s_instance = this;
    pcdv::Log::setPanelSink(&ConsoleWidget::panelSink);
}

ConsoleWidget::~ConsoleWidget() {
    pcdv::Log::clearPanelSink();
    if (s_instance == this) s_instance = nullptr;
}

void ConsoleWidget::panelSink(pcdv::LogLevel level, const std::string& time,
                              const std::string& module, const std::string& msg) {
    if (!s_instance) return;
    const int lvl = static_cast<int>(level);
    const QString t = QString::fromStdString(time);
    const QString m = QString::fromStdString(module);
    const QString text = QString::fromStdString(msg);
    QMetaObject::invokeMethod(s_instance, [lvl, t, m, text]() {
        if (s_instance) s_instance->appendLog(lvl, t, m, text);
    }, Qt::QueuedConnection);
}

void ConsoleWidget::appendLog(int level, const QString& time, const QString& module,
                              const QString& msg) {
    const ThemeTokens& t = ThemeTokens::instance();
    // 降饱和分级色：INFO 浅灰、WARN 暗橙、ERROR 暗红，避免早期 DOS 终端的刺眼感。
    QString color = t.value(QStringLiteral("fg-2"));
    if (level == static_cast<int>(pcdv::LogLevel::Info)) color = t.value(QStringLiteral("log-info"));
    if (level == static_cast<int>(pcdv::LogLevel::Warn)) color = t.value(QStringLiteral("log-warn"));
    if (level == static_cast<int>(pcdv::LogLevel::Error)) color = t.value(QStringLiteral("log-error"));
    const QString line = QStringLiteral("[") + time + QStringLiteral("] [") + module +
                         QStringLiteral("] ") + msg;
    appendHtml(QStringLiteral("<span style='color:%1'>%2</span>")
                   .arg(color, line.toHtmlEscaped()));
    QTextCursor cursor = textCursor();
    cursor.movePosition(QTextCursor::End);
    setTextCursor(cursor);
}

void ConsoleWidget::clearLog() { clear(); }

}  // namespace pcdv::app
