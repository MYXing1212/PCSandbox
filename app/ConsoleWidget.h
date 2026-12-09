#pragma once

/**
 * ConsoleWidget.h — 日志面板（分级着色：INFO fg-2 / WARN warn / ERROR danger）。
 * 注册到 common::Log 的 panel sink，工作线程日志经 queued 调用投回 GUI 线程。
 */

#include "../common/Log.h"

#include <QPlainTextEdit>

namespace pcdv::app {

class ConsoleWidget : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit ConsoleWidget(QWidget* parent = nullptr);
    ~ConsoleWidget() override;

public slots:
    void appendLog(int level, const QString& time, const QString& module, const QString& msg);
    void clearLog();

private:
    static void panelSink(pcdv::LogLevel level, const std::string& time,
                          const std::string& module, const std::string& msg);
    static ConsoleWidget* s_instance;
};

}  // namespace pcdv::app
