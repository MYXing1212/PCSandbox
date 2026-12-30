#include "Telemetry.h"

#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace pcdv {

namespace {

std::mutex g_mu;
std::string& dirStorage() {
    static std::string dir = "out/telemetry";
    return dir;
}

std::string utcIsoNow() {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const std::time_t t = system_clock::to_time_t(now);
    std::tm tm{};
#ifdef _WIN32
    if (gmtime_s(&tm, &t) != 0) return std::string("1970-01-01T00:00:00.000Z");
#else
    if (gmtime_r(&t, &tm) == nullptr) return std::string("1970-01-01T00:00:00.000Z");
#endif
    const auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;
    char buf[40];
    const int n = std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
                                tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                                tm.tm_min, tm.tm_sec, static_cast<int>(ms.count()));
    if (n <= 0) return std::string("1970-01-01T00:00:00.000Z");
    return buf;
}

}  // namespace

void Telemetry::init(const std::string& dir) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (!dir.empty()) dirStorage() = dir;
}

std::string Telemetry::dir() {
    std::lock_guard<std::mutex> lk(g_mu);
    return dirStorage();
}

std::string Telemetry::escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (const char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (u < 0x20) {
                    char buf[8];
                    const int n = std::snprintf(buf, sizeof(buf), "\\u%04x", u);
                    if (n > 0) out += buf;
                } else {
                    out += c;
                }
        }
    }
    return out;
}

bool Telemetry::event(const std::string& name, const std::string& sessionId,
                      const std::string& propsJson) {
    std::string dirCopy;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        dirCopy = dirStorage();
    }
    std::error_code ec;
    std::filesystem::create_directories(dirCopy, ec);

    std::string props = propsJson.empty() ? std::string("{}") : propsJson;
    if (props.front() != '{' || props.back() != '}') props = "{}";
    // 去掉外层 {}，把 props 的成员平铺进事件对象
    std::string inner = props.size() >= 2 ? props.substr(1, props.size() - 2) : std::string();

    // 无账号体系：user_id 固定 local，可用环境变量 PCDV_USER_ID 覆盖（仅作审计归属）。
    const char* envUser = std::getenv("PCDV_USER_ID");
    const std::string userId = (envUser && *envUser) ? std::string(envUser) : std::string("local");
    std::string line = "{\"ts\":\"" + utcIsoNow() + "\",\"event\":\"" + escape(name) +
                       "\",\"version\":\"1.3.0\",\"user_id\":\"" + escape(userId) +
                       "\",\"session_id\":\"" + escape(sessionId) + "\"";
    if (!inner.empty()) line += "," + inner;
    line += "}\n";

    std::lock_guard<std::mutex> lk(g_mu);
    std::ofstream f(dirCopy + "/events.jsonl", std::ios::app | std::ios::binary);
    if (!f.is_open()) return false;
    f.write(line.data(), static_cast<std::streamsize>(line.size()));
    return f.good();
}

}  // namespace pcdv
