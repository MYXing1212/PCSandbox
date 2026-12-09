#pragma once

/**
 * Aabb.h — 轴对齐包围盒（header-only）。
 */

#include <Eigen/Core>

#include <cfloat>
#include <cstdint>

namespace pcdv {

class Aabb {
public:
    Aabb() : m_min(FLT_MAX, FLT_MAX, FLT_MAX), m_max(-FLT_MAX, -FLT_MAX, -FLT_MAX) {}

    bool isValid() const { return m_max.x() >= m_min.x(); }

    void reset() { m_min = Eigen::Vector3f(FLT_MAX, FLT_MAX, FLT_MAX); m_max = Eigen::Vector3f(-FLT_MAX, -FLT_MAX, -FLT_MAX); }

    void extend(const Eigen::Vector3f& p) {
        m_min = m_min.cwiseMin(p);
        m_max = m_max.cwiseMax(p);
    }
    void extend(const Aabb& b) {
        if (!b.isValid()) return;
        extend(b.m_min);
        extend(b.m_max);
    }

    const Eigen::Vector3f& min() const { return m_min; }
    const Eigen::Vector3f& max() const { return m_max; }
    Eigen::Vector3f center() const { return 0.5f * (m_min + m_max); }
    Eigen::Vector3f diagonal() const { return m_max - m_min; }
    float diagonalLength() const { return diagonal().norm(); }

    /** 包围球：center + radius（LOD 判据用，§3.2）。 */
    float boundingRadius() const { return 0.5f * diagonalLength(); }

    bool contains(const Eigen::Vector3f& p) const {
        return (p.array() >= m_min.array()).all() && (p.array() <= m_max.array()).all();
    }

    /** 点到盒的最短距离平方（视锥剔除/拾取剪枝）。 */
    float distance2To(const Eigen::Vector3f& p) const {
        const Eigen::Vector3f d = m_min - p;
        const Eigen::Vector3f e = p - m_max;
        const Eigen::Vector3f outside = d.cwiseMax(0.0f).cwiseMax(e);
        return outside.squaredNorm();
    }

private:
    Eigen::Vector3f m_min;
    Eigen::Vector3f m_max;
};

}  // namespace pcdv
