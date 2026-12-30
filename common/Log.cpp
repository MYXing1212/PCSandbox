#include "Log.h"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <vector>

#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/spdlog.h>
#include <spdlog/pattern_formatter.h>

namespace pcdv {

namespace {

std::mutex g_panelMutex;
PanelSinkFn g_panelSink;
std::mutex g_fileMutex;
/** 文件 logger 直接持有（不用 spdlog 全局 registry——2.x 已移除 get/register_logger 自由函数）。 */
std::shared_ptr<spdlog::logger> g_fileLogger;

/** 本地时间戳 [YYYY-MM-DD HH:MM:SS]；时间转换失败返回占位串，绝不读取未初始化 tm。 */
std::string timestamp() {
    using clock = std::chrono::system_clock;
    const std::time_t t = clock::to_time_t(clock::now());
    std::tm tm{};
    if (localtime_s(&tm, &t) != 0) return "0000-00-00 00:00:00";
    char buf[32];
    const int n = std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
                                tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                                tm.tm_min, tm.tm_sec);
    if (n <= 0) return "0000-00-00 00:00:00";
    return buf;
}

const char* levelName(LogLevel l) {
    switch (l) {
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO";
        case LogLevel::Warn:  return "WARN";
        case LogLevel::Error: return "ERROR";
    }
    return "INFO";
}

/** 双写文件（滚动 10MB × 5）。spdlog 记详细日志，
    这里独立追加同格式行，保证 Console/文件两边完全同构。 */
void writeToFile(LogLevel lvl, const std::string& ts, const std::string& module,
                 const std::string& msg) {
    std::lock_guard<std::mutex> lk(g_fileMutex);
    if (g_fileLogger) {
        try {
            const std::string line = "[" + ts + "] [" + levelName(lvl) + "] [" + module + "] " + msg;
            switch (lvl) {
                case LogLevel::Debug: g_fileLogger->debug(line); break;
                case LogLevel::Info:  g_fileLogger->info(line); break;
                case LogLevel::Warn:  g_fileLogger->warn(line); break;
                case LogLevel::Error: g_fileLogger->error(line); break;
            }
        } catch (...) {
            // 日志绝不向上抛（§11.2）；stderr 留痕避免静默吞掉写入故障
            (void)std::fprintf(stderr, "[pcdv][log] 写入文件日志失败\n");
        }
    }
}

}  // namespace

void Log::init(const std::string& logDir) {
    std::lock_guard<std::mutex> lk(g_fileMutex);
    try {
        if (!logDir.empty()) {
            std::filesystem::create_directories(logDir);
            const std::string path = logDir + "/pcdv.log";
            auto rot = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
                path, 10 * 1024 * 1024, 5);
            auto logger = std::make_shared<spdlog::logger>("pcdv_file", rot);
            logger->set_level(spdlog::level::debug);
            // spdlog 2.x：set_pattern 移除，改用 set_formatter(pattern_formatter)
            logger->set_formatter(std::make_unique<spdlog::pattern_formatter>("%v"));
            g_fileLogger = logger;  // 直接持有，跨 spdlog 1.x/2.x 一致
        }
    } catch (...) {
        // 初始化失败降级：只走面板 sink
        (void)std::fprintf(stderr, "[pcdv][log] 文件日志初始化失败，降级为仅面板输出\n");
    }
}

void Log::setPanelSink(PanelSinkFn fn) {
    std::lock_guard<std::mutex> lk(g_panelMutex);
    g_panelSink = std::move(fn);
}

void Log::clearPanelSink() {
    std::lock_guard<std::mutex> lk(g_panelMutex);
    g_panelSink = nullptr;
}

void Log::write(LogLevel lvl, const std::string& module, const std::string& msg) {
    const std::string ts = timestamp();
    writeToFile(lvl, ts, module, msg);
    PanelSinkFn sink;
    {
        std::lock_guard<std::mutex> lk(g_panelMutex);
        sink = g_panelSink;
    }
    if (sink) {
        try {
            sink(lvl, ts, module, msg);
        } catch (...) {
            // 面板回调异常不向上抛；stderr 留痕避免静默吞掉回调故障
            (void)std::fprintf(stderr, "[pcdv][log] 面板日志回调异常\n");
        }
    }
}

void Log::debug(const std::string& module, const std::string& msg) { write(LogLevel::Debug, module, msg); }
void Log::info(const std::string& module, const std::string& msg)  { write(LogLevel::Info, module, msg); }
void Log::warn(const std::string& module, const std::string& msg)  { write(LogLevel::Warn, module, msg); }
void Log::error(const std::string& module, const std::string& msg) { write(LogLevel::Error, module, msg); }

}  // namespace pcdv
