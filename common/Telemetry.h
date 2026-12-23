#pragma once

/**
 * Telemetry.h — 本地事件日志（PRD v1.3 §11）：append-only JSONL，默认不上报。
 *
 * 落盘：<out>/telemetry/events.jsonl（与 out/logs、out/runs 同级）。
 * 每行：{"ts":"<UTC ISO8601>","event":"<对象_动作>","version":"1.3.0","session_id":"...",...props}
 * 纪律：不记录点云内容、文件绝对路径、指标原始数组（只记摘要与计数）。
 *
 * Qt-free：RunStore / CLI / UI / MCP 均可调用。
 */

#include <string>

namespace pcdv {

class Telemetry {
public:
    /** 初始化输出目录（空则默认相对当前目录 out/telemetry）。幂等。 */
    static void init(const std::string& dir);

    /** 当前输出目录（未 init 时为 out/telemetry）。 */
    static std::string dir();

    /**
     * 追加一条事件。name 采用「{对象}_{动作}」命名（如 run_created / verdict_unknown）。
     * propsJson 必须是一个 JSON 对象字符串（可为空 "{}"）；非法 JSON 会被忽略只写基础字段。
     * 写失败静默（埋点不得影响主流程），返回是否成功追加。
     */
    static bool event(const std::string& name, const std::string& sessionId,
                      const std::string& propsJson = "{}");

    /** JSON 字符串转义（按字节，保留 UTF-8 原样）。 */
    static std::string escape(const std::string& s);
};

}  // namespace pcdv
