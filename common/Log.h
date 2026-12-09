#pragma once

/**
 * Log.h — spdlog 封装：分级 + 文件滚动 sink + Console 面板回调 sink（§11.3）。
 *
 * 格式：[2026-12-03 14:22:01] [INFO] [模块] 消息
 * 双写：out/logs/pcdv.log（滚动 10MB × 5）+ Console 面板（经 setPanelSink 注册的回调）。
 * common 层 Qt-free：ConsoleWidget 侧把 Qt 信号投递包装成 std::function 注册进来。
 */

#include "PcdvTypes.h"

#include <functional>
#include <mutex>
#include <string>

namespace pcdv {

/** Console 面板回调签名：级别 + 时间戳字符串 + 模块 + 消息（接收方自行排队投 UI 线程）。 */
using PanelSinkFn = std::function<void(LogLevel level, const std::string& timeText,
                                       const std::string& module, const std::string& msg)>;

class Log {
public:
    /** 初始化日志系统（main() 最早调用一次；logDir 为空则只挂面板 sink）。 */
    static void init(const std::string& logDir);

    /** Console 面板注册/注销回调（析构方负责 clear）。 */
    static void setPanelSink(PanelSinkFn fn);
    static void clearPanelSink();

    static void debug(const std::string& module, const std::string& msg);
    static void info(const std::string& module, const std::string& msg);
    static void warn(const std::string& module, const std::string& msg);
    static void error(const std::string& module, const std::string& msg);

private:
    static void write(LogLevel lvl, const std::string& module, const std::string& msg);
};

}  // namespace pcdv
