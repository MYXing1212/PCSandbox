#include "RenderObject.h"

#include "../common/NormalEstimator.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace pcdv::render {

const std::vector<float>& RenderObject::normalSegments() const {
    if (m_normalsReady) return m_normalSegments;
    m_normalsReady = true;

    const uint64_t n = m_cloud.count();
    if (n == 0) return m_normalSegments;

    // 优先用点云自带法线（PCD/PLY 带 nx/ny/nz）；没有就拟合一份渲染专用的。
    const std::vector<float>* normals = &m_cloud.normals();
    std::vector<float> fitted;
    if (normals->size() != static_cast<size_t>(3 * n)) {
        fitted = estimateNormals(m_cloud);
        if (fitted.size() != static_cast<size_t>(3 * n)) return m_normalSegments;
        normals = &fitted;
    }

    // 线段长度取包围盒对角线的 0.6%：太短看不出朝向，太长会糊成一片。
    const float diag = bounds().diagonalLength();
    if (!(diag > 0.0f) || !std::isfinite(diag)) return m_normalSegments;
    const float len = diag * 0.006f;

    // 线段数量封顶：8M 点全画是 16M 顶点，既拖帧也不好看。
    constexpr uint64_t kMaxSegments = 120000;
    const uint64_t stride = std::max<uint64_t>(1, (n + kMaxSegments - 1) / kMaxSegments);

    const std::vector<float>& xyz = m_cloud.xyz();
    m_normalSegments.reserve(static_cast<size_t>((n / stride + 1) * 6));
    for (uint64_t i = 0; i < n; i += stride) {
        const float* p = &xyz[static_cast<size_t>(3 * i)];
        const float* v = &(*normals)[static_cast<size_t>(3 * i)];
        const float l2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
        if (!(l2 > 1e-12f)) continue;  // 没拟合出法线的点跳过
        m_normalSegments.push_back(p[0]);
        m_normalSegments.push_back(p[1]);
        m_normalSegments.push_back(p[2]);
        m_normalSegments.push_back(p[0] + v[0] * len);
        m_normalSegments.push_back(p[1] + v[1] * len);
        m_normalSegments.push_back(p[2] + v[2] * len);
    }
    return m_normalSegments;
}

}  // namespace pcdv::render
