#pragma once

/**
 * ScalarField.h — 命名标量场（CloudCompare 心智模型）。
 *
 * 用途：算法输出（残差/置信度/异常分/分割概率）与导入数据中的标量列；
 * 渲染走属性 SSBO（§3.2），ColorMap 联动用 min/max。
 */

#include <cstdint>
#include <string>
#include <vector>

namespace pcdv {

class ScalarField {
public:
    ScalarField() = default;
    explicit ScalarField(std::string name, size_t count = 0)
        : m_name(std::move(name)), m_data(count, 0.0f) {}

    const std::string& name() const { return m_name; }
    void setName(std::string n) { m_name = std::move(n); }

    size_t size() const { return m_data.size(); }
    void resize(size_t n) { m_data.resize(n, 0.0f); m_statsValid = false; }

    float* data() { return m_data.data(); }
    const float* data() const { return m_data.data(); }
    std::vector<float>& vector() { return m_data; }
    const std::vector<float>& vector() const { return m_data; }

    float& operator[](size_t i) { return m_data[i]; }
    float operator[](size_t i) const { return m_data[i]; }

    /** NaN 语义：缺测点渲染为中灰（UIUX §7），统计中剔除。 */
    void set(size_t i, float v) { m_data[i] = v; m_statsValid = false; }

    float min() const { ensureStats(); return m_min; }
    float max() const { ensureStats(); return m_max; }
    uint64_t nanCount() const { ensureStats(); return m_nanCount; }

    /** 强制重算（批量写入后调用或惰性触发）。 */
    void invalidateStats() const { m_statsValid = false; }

private:
    void ensureStats() const;

    std::string m_name;
    std::vector<float> m_data;
    mutable float m_min = 0.0f;
    mutable float m_max = 0.0f;
    mutable uint64_t m_nanCount = 0;
    mutable bool m_statsValid = false;
};

}  // namespace pcdv
