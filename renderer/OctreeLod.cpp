#include "OctreeLod.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#if __has_include(<execution>)
#  include <execution>
#  define PCDV_SORT_POLICY std::execution::par
#else
#  define PCDV_SORT_POLICY
#endif

namespace pcdv::render {
namespace {

// GLM 是列主序：第 i 行 = vec4(m[0][i], m[1][i], m[2][i], m[3][i])。
// 标准 GLM 无 glm::row()，必须按列主序手动提取（Gribb-Hartmann 需要行向量）。
glm::vec4 rowOf(const glm::mat4& m, int i) {
    return glm::vec4(m[0][i], m[1][i], m[2][i], m[3][i]);
}

// common::Aabb 用 Eigen，本层用 glm；Qt-free 的局部转换点。
glm::vec3 toGlm(const Eigen::Vector3f& v) { return glm::vec3(v.x(), v.y(), v.z()); }

/** Gribb-Hartmann 视锥平面提取：平面 [nx,ny,nz,d]，内侧 dot(n,p)+d >= 0。 */
struct Frustum {
    glm::vec4 planes[6];
    explicit Frustum(const glm::mat4& m) {
        planes[0] = rowOf(m, 3) + rowOf(m, 0);
        planes[1] = rowOf(m, 3) - rowOf(m, 0);
        planes[2] = rowOf(m, 3) + rowOf(m, 1);
        planes[3] = rowOf(m, 3) - rowOf(m, 1);
        planes[4] = rowOf(m, 3) + rowOf(m, 2);
        planes[5] = rowOf(m, 3) - rowOf(m, 2);
        for (auto& p : planes) p = glm::normalize(p);
    }
    bool intersects(const Aabb& b) const {
        const glm::vec3 c = toGlm(b.center());
        const glm::vec3 e = 0.5f * toGlm(b.diagonal());
        for (const auto& p : planes) {
            const float d = p.x * c.x + p.y * c.y + p.z * c.z + p.w;
            const float r = e.x * std::abs(p.x) + e.y * std::abs(p.y) + e.z * std::abs(p.z);
            if (d + r < 0.0f) return false;
        }
        return true;
    }
};

}  // namespace

void OctreeLod::clear() {
    m_nodes.clear();
    m_order.clear();
    m_reps.clear();
    m_xyz = nullptr;
    m_bounds.reset();
}

void OctreeLod::build(const PointCloud& cloud, const std::function<void(double)>& progress) {
    clear();
    const uint64_t n = cloud.count();
    if (n == 0) return;
    m_xyz = &cloud.xyz();
    const std::vector<float>& xyz = *m_xyz;

    const Eigen::Vector3f lo = Eigen::Vector3f::Constant(FLT_MAX);
    Eigen::Vector3f bmin = lo, bmax = -lo;
    for (uint64_t i = 0; i < n; ++i) {
        const Eigen::Vector3f p(xyz[3 * i], xyz[3 * i + 1], xyz[3 * i + 2]);
        bmin = bmin.cwiseMin(p);
        bmax = bmax.cwiseMax(p);
    }
    m_bounds.reset();
    m_bounds.extend(bmin);
    m_bounds.extend(bmax);
    if (progress) progress(0.15);

    const Eigen::Vector3f diag = m_bounds.diagonal().cwiseMax(Eigen::Vector3f::Constant(1e-9f));
    std::vector<std::pair<uint64_t, uint64_t>> codes;
    codes.reserve(static_cast<size_t>(n));
    for (uint64_t i = 0; i < n; ++i) {
        const Eigen::Vector3f q = (Eigen::Vector3f(xyz[3 * i], xyz[3 * i + 1], xyz[3 * i + 2])
                                   - m_bounds.min()).cwiseQuotient(diag);
        codes.emplace_back(morton3(quantize21(q.x()), quantize21(q.y()), quantize21(q.z())), i);
    }
    if (progress) progress(0.45);

    std::sort(PCDV_SORT_POLICY, codes.begin(), codes.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    m_order.resize(static_cast<size_t>(n));
    for (uint64_t i = 0; i < n; ++i) m_order[static_cast<size_t>(i)] = codes[static_cast<size_t>(i)].second;
    codes.clear();
    codes.shrink_to_fit();
    if (progress) progress(0.75);

    LodNode root;
    root.begin = 0;
    root.count = static_cast<uint32_t>(std::min<uint64_t>(n, UINT32_MAX));
    root.aabb = m_bounds;
    root.radius = m_bounds.boundingRadius();
    m_nodes.push_back(root);
    makeRepresentatives(0, cloud);
    split(0, cloud);
    if (progress) progress(1.0);
}

Aabb OctreeLod::aabbOf(uint64_t begin, uint32_t count, const PointCloud& cloud) const {
    const std::vector<float>& xyz = cloud.xyz();
    Aabb box;
    for (uint64_t i = begin; i < begin + count; ++i) {
        const uint64_t src = m_order[static_cast<size_t>(i)];
        box.extend(Eigen::Vector3f(xyz[3 * src], xyz[3 * src + 1], xyz[3 * src + 2]));
    }
    return box;
}

void OctreeLod::makeRepresentatives(int nodeIndex, const PointCloud& cloud) {
    (void)cloud;  // 代表点只按 m_order 取源索引，不需要访问坐标
    LodNode& node = m_nodes[static_cast<size_t>(nodeIndex)];
    node.repBegin = m_reps.size();
    const uint32_t stride = std::max<uint32_t>(1, node.count / kRepCapacity);
    uint32_t k = 0;
    for (uint64_t i = node.begin; i < node.begin + node.count && k < kRepCapacity; i += stride, ++k) {
        m_reps.push_back(m_order[static_cast<size_t>(i)]);
    }
    node.repCount = k;
}

int OctreeLod::makeChild(int parent, int octant, uint64_t begin, uint32_t count,
                         const PointCloud& cloud) {
    LodNode child;
    child.begin = begin;
    child.count = count;
    child.depth = m_nodes[static_cast<size_t>(parent)].depth + 1;
    child.parent = parent;
    child.aabb = aabbOf(begin, count, cloud);
    child.radius = child.aabb.boundingRadius();
    const int idx = static_cast<int>(m_nodes.size());
    m_nodes.push_back(child);
    m_nodes[static_cast<size_t>(parent)].child[octant] = idx;
    makeRepresentatives(idx, cloud);
    return idx;
}

// NOLINTNEXTLINE(misc-no-recursion) —— 递归深度受 node.depth >= kMaxDepth(12) 硬上限约束
void OctreeLod::split(int nodeIndex, const PointCloud& cloud) {
    LodNode& node = m_nodes[static_cast<size_t>(nodeIndex)];
    if (node.count <= kLeafCapacity || node.depth >= kMaxDepth) return;
    const Eigen::Vector3f mid = node.aabb.center();
    uint64_t cursor[8]{};
    const uint64_t end = node.begin + node.count;
    for (uint64_t i = node.begin; i < end; ++i) {
        const uint64_t src = m_order[static_cast<size_t>(i)];
        const auto& xyz = cloud.xyz();
        const int oct = (xyz[3 * src] >= mid.x() ? 1 : 0) |
                        (xyz[3 * src + 1] >= mid.y() ? 2 : 0) |
                        (xyz[3 * src + 2] >= mid.z() ? 4 : 0);
        ++cursor[oct];
    }
    uint64_t starts[8]{};
    uint64_t acc = node.begin;
    for (int o = 0; o < 8; ++o) { starts[o] = acc; acc += cursor[o]; }
    std::vector<uint64_t> bucketPos{starts[0], starts[1], starts[2], starts[3],
                                    starts[4], starts[5], starts[6], starts[7]};
    std::vector<uint64_t> arranged(static_cast<size_t>(node.count));
    const auto& xyz = cloud.xyz();
    for (uint64_t i = node.begin; i < end; ++i) {
        const uint64_t src = m_order[static_cast<size_t>(i)];
        const int oct = (xyz[3 * src] >= mid.x() ? 1 : 0) |
                        (xyz[3 * src + 1] >= mid.y() ? 2 : 0) |
                        (xyz[3 * src + 2] >= mid.z() ? 4 : 0);
        arranged[static_cast<size_t>(bucketPos[static_cast<size_t>(oct)] - node.begin)] = src;
        ++bucketPos[static_cast<size_t>(oct)];
    }
    std::copy(arranged.begin(), arranged.end(), m_order.begin() + static_cast<ptrdiff_t>(node.begin));
    for (int o = 0; o < 8; ++o) {
        if (cursor[o] == 0) continue;
        const int ci = makeChild(nodeIndex, o, starts[o], static_cast<uint32_t>(cursor[o]), cloud);
        split(ci, cloud);
    }
}

std::vector<DrawRange> OctreeLod::selectVisible(const Camera& camera, float aspect,
                                                uint32_t budget) const {
    std::vector<DrawRange> out;
    if (m_nodes.empty()) return out;
    const Frustum frustum(camera.viewProjection(aspect));
    const float camDist = camera.distance();
    uint64_t used = 0;
    std::vector<int> stack{0};
    while (!stack.empty()) {
        const int i = stack.back();
        stack.pop_back();
        const LodNode& n = m_nodes[static_cast<size_t>(i)];
        if (!frustum.intersects(n.aabb)) continue;
        const float projected = n.radius / std::max(camDist, 1e-3f);
        const bool mustCoarsen = used + n.count > budget;
        if (projected < 0.02f || mustCoarsen || n.child[0] < 0) {
            const bool rep = projected < 0.02f || mustCoarsen;
            const uint64_t begin = rep ? n.repBegin : n.begin;
            const uint32_t count = rep ? n.repCount : n.count;
            out.push_back({i, begin, count, rep});
            used += count;
        } else {
            for (int c = 7; c >= 0; --c) {
                if (n.child[c] >= 0) stack.push_back(n.child[c]);
            }
        }
    }
    return out;
}

bool OctreeLod::rayBox(const glm::vec3& o, const glm::vec3& invD,
                       const Aabb& box, float& t) const {
    const glm::vec3 lo(box.min().x(), box.min().y(), box.min().z());
    const glm::vec3 hi(box.max().x(), box.max().y(), box.max().z());
    glm::vec3 t0 = (lo - o) * invD;
    glm::vec3 t1 = (hi - o) * invD;
    glm::vec3 tmin = glm::min(t0, t1);
    glm::vec3 tmax = glm::max(t0, t1);
    const float nearT = std::max({tmin.x, tmin.y, tmin.z, 0.0f});
    const float farT = std::min({tmax.x, tmax.y, tmax.z});
    t = nearT;
    return nearT <= farT;
}

bool OctreeLod::pick(const glm::vec3& origin, const glm::vec3& dir, float worldRadius,
                     uint64_t& outIndex) const {
    if (m_nodes.empty()) return false;
    if (!m_xyz) return false;
    const glm::vec3 invD = 1.0f / glm::vec3(
        std::abs(dir.x) < 1e-9f ? 1e-9f : dir.x,
        std::abs(dir.y) < 1e-9f ? 1e-9f : dir.y,
        std::abs(dir.z) < 1e-9f ? 1e-9f : dir.z);
    const std::vector<float>& xyz = *m_xyz;

    float bestT = std::numeric_limits<float>::max();
    uint64_t best = 0;
    std::vector<int> stack{0};
    while (!stack.empty()) {
        const int i = stack.back();
        stack.pop_back();
        const LodNode& n = m_nodes[static_cast<size_t>(i)];
        float entryT = 0.0f;
        if (!rayBox(origin, invD, n.aabb, entryT) || entryT > bestT) continue;
        if (n.child[0] >= 0) {
            for (int c = 7; c >= 0; --c) {
                if (n.child[c] >= 0) stack.push_back(n.child[c]);
            }
            continue;
        }
        for (uint64_t s = n.begin; s < n.begin + n.count; ++s) {
            const uint64_t src = m_order[static_cast<size_t>(s)];
            const glm::vec3 p(xyz[3 * src], xyz[3 * src + 1], xyz[3 * src + 2]);
            const float t = glm::dot(p - origin, dir);
            if (t < 0.0f || t > bestT) continue;
            if (glm::length(p - (origin + t * dir)) > worldRadius) continue;
            bestT = t;
            best = src;
        }
    }
    if (bestT == std::numeric_limits<float>::max()) return false;
    outIndex = best;
    return true;
}

}  // namespace pcdv::render
