#pragma once

/**
 * MetricsContainer.h — 指标键值容器 + 达标判定（§4.4 / §7 类图）。
 *
 * 反序列化 DLL metrics_json，支持：
 *   - 阈值注入（设置面板可改，PRD §5.4）：setThreshold(key, value, higherIsBetter)
 *   - 三态判定：pass(key) → 达标/超标/无参考（TriState）
 * Qt-free：Qt 侧（MetricsPanel）自行转换展示。
 */

#include "PcdvTypes.h"

#include <map>
#include <string>
#include <vector>

namespace pcdv {

struct Metric {
    std::string key;          // 如 "chamfer" / "rmse" / "elapsed_ms"
    std::string unit;         // mm / ms / '' ...
    double value = 0.0;
    bool hasThreshold = false;
    double threshold = 0.0;
    bool higherIsBetter = false;  // false = 值越小越好
    int passState = -1;            // -1 无参考 / 0 超标 / 1 达标
};

class MetricsContainer {
public:
    /** 解析 §4.4 metrics_json 的 "metrics" 数组。返回 false + err。 */
    static bool fromMetricsJson(const std::string& metricsJson, MetricsContainer& out,
                                std::string& err);

    /** 注入/覆盖阈值并重算判定（PRD §5.4 可配置）。 */
    void setThreshold(const std::string& key, double threshold, bool higherIsBetter = false);

    /** 判定：有阈值 → 比较得出；无 → Unknown（报告值，muted 色）。 */
    TriState pass(const std::string& key) const;

    const Metric* find(const std::string& key) const;
    Metric* find(const std::string& key);
    const std::vector<Metric>& items() const { return m_items; }

    void add(Metric m) { m_items.push_back(std::move(m)); }

    /** 序列化为 §4.4 "metrics" 数组 JSON（写报告/历史用）。 */
    std::string toJson() const;

private:
    std::vector<Metric> m_items;
};

}  // namespace pcdv
