#pragma once

/**
 * PointCloud.h — 点云实体（SoA 内存，ARCHITECTURE §7 类图）。
 *
 * 所有权：全部缓冲归本对象所有（§11.6）；跨 DLL 只传只读视图。
 * 类图中的 QString 字段在本实现中取 std::string（见 common/CMakeLists 决策注释：
 * common 层 Qt-free，保证三个算法 DLL 可独立部署给 AOI 集成方）。
 */

#include "ScalarField.h"
#include "Point.h"

#include <cstdint>
#include <string>
#include <vector>

// 纯 C 契约头（零依赖叶子，主程序与 DLL 共用，不构成模块环）
#include "../algo_sdk/PcdvAlgoTypes.h"

namespace pcdv {

class PointCloud {
public:
    PointCloud() = default;

    // ---------- 容量与规模 ----------
    uint64_t count() const { return m_xyz.size() / 3; }
    void reserve(uint64_t n) {
        m_xyz.reserve(static_cast<size_t>(3 * n));
        if (!m_normals.empty()) m_normals.reserve(static_cast<size_t>(3 * n));
        if (!m_rgb.empty()) m_rgb.reserve(static_cast<size_t>(3 * n));
        if (!m_labels.empty()) m_labels.reserve(static_cast<size_t>(n));
    }
    void resize(uint64_t n) {
        m_xyz.resize(static_cast<size_t>(3 * n), 0.0f);
        if (!m_normals.empty()) m_normals.resize(static_cast<size_t>(3 * n), 0.0f);
        if (!m_rgb.empty()) m_rgb.resize(static_cast<size_t>(3 * n), 0);
        if (!m_labels.empty()) m_labels.resize(static_cast<size_t>(n), 0);
        for (auto& f : m_fields) f.resize(static_cast<size_t>(n));
    }

    // ---------- SoA 缓冲访问 ----------
    std::vector<float>& xyz() { return m_xyz; }
    const std::vector<float>& xyz() const { return m_xyz; }

    std::vector<float>& normals() { return m_normals; }
    const std::vector<float>& normals() const { return m_normals; }
    bool hasNormals() const { return !m_normals.empty(); }
    void ensureNormals() { if (m_normals.empty()) m_normals.resize(m_xyz.size(), 0.0f); }

    std::vector<uint8_t>& rgb() { return m_rgb; }
    const std::vector<uint8_t>& rgb() const { return m_rgb; }
    bool hasRgb() const { return !m_rgb.empty(); }
    void ensureRgb() { if (m_rgb.empty()) m_rgb.resize(m_xyz.size(), 0); }

    std::vector<uint8_t>& labels() { return m_labels; }
    const std::vector<uint8_t>& labels() const { return m_labels; }
    bool hasLabels() const { return !m_labels.empty(); }
    void ensureLabels() { if (m_labels.empty()) m_labels.resize(static_cast<size_t>(count()), 0); }

    // ---------- 标量场 ----------
    int appendScalarField(std::string name, size_t count) {
        m_fields.emplace_back(std::move(name), count);
        return static_cast<int>(m_fields.size()) - 1;
    }
    int appendScalarField(ScalarField field) {
        m_fields.push_back(std::move(field));
        return static_cast<int>(m_fields.size()) - 1;
    }
    const std::vector<ScalarField>& fields() const { return m_fields; }
    std::vector<ScalarField>& fields() { return m_fields; }
    ScalarField* field(int idx) {
        return (idx >= 0 && idx < static_cast<int>(m_fields.size())) ? &m_fields[static_cast<size_t>(idx)] : nullptr;
    }
    const ScalarField* field(int idx) const {
        return (idx >= 0 && idx < static_cast<int>(m_fields.size())) ? &m_fields[static_cast<size_t>(idx)] : nullptr;
    }

    // ---------- 元信息 ----------
    const std::string& name() const { return m_name; }
    void setName(std::string n) { m_name = std::move(n); }
    const std::string& sourcePath() const { return m_sourcePath; }
    void setSourcePath(std::string p) { m_sourcePath = std::move(p); }

    // ---------- DLL 契约视图 ----------
    /** 组装只读 PcdvPointBuffer（视图，不拷贝；生命周期归本对象）。 */
    PcdvPointBuffer toPcdvPointBuffer() const {
        PcdvPointBuffer buf{};
        buf.xyz = m_xyz.empty() ? nullptr : m_xyz.data();
        buf.normals = m_normals.empty() ? nullptr : m_normals.data();
        buf.labels = m_labels.empty() ? nullptr : m_labels.data();
        buf.scalar = activeScalarIdx >= 0 && activeScalarIdx < static_cast<int>(m_fields.size())
                         ? m_fields[static_cast<size_t>(activeScalarIdx)].data()
                         : nullptr;
        buf.count = count();
        return buf;
    }

    /** 当前激活标量场索引（渲染着色与 DLL 输入联动；-1 = 无）。 */
    int activeScalarIdx = -1;

private:
    std::string m_name;
    std::string m_sourcePath;
    std::vector<float> m_xyz;       // 3N 交错
    std::vector<float> m_normals;   // 3N 或空
    std::vector<uint8_t> m_rgb;     // 3N 或空
    std::vector<uint8_t> m_labels;  // N 或空
    std::vector<ScalarField> m_fields;
};

}  // namespace pcdv
