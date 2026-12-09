#pragma once

/**
 * OctreeLod.h — 免指针 LOD 八叉树（架构 §3.2）。
 *
 * 构建：Morton 码 → 基数/并行排序 → 按排序区间递归切分（叶 ≤4096 点，深度 ≤12）
 *       → 每节点预计算 AABB / 包围球 / ≤1024 点确定性代表集。
 * 每帧：视锥剔除 + 投影误差判据 → 全局点预算限流 → 可见节点绘制区间。
 *
 * 只依赖 common + glm，不依赖 Qt / Open3D / 推理库（Spec §11 硬约束）。
 */

#include "../common/Aabb.h"
#include "../common/PointCloud.h"
#include "Camera.h"
#include "Morton.h"

#include <functional>
#include <vector>

namespace pcdv::render {

struct LodNode {
    uint64_t begin = 0;        // 排序区间起点
    uint32_t count = 0;        // 排序区间点数
    uint64_t repBegin = 0;     // 代表集在 m_reps 中的起点
    uint32_t repCount = 0;     // 代表集点数
    Aabb aabb;
    float radius = 0.0f;
    int depth = 0;
    int parent = -1;
    int child[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
};

/** 一次绘制请求：从排序区间或代表集中取连续一段原始点索引。 */
struct DrawRange {
    int node = -1;
    uint64_t begin = 0;
    uint32_t count = 0;
    bool fromRepresentative = false;
};

class OctreeLod {
public:
    static constexpr uint32_t kLeafCapacity = 4096;
    static constexpr int kMaxDepth = 12;
    static constexpr uint32_t kRepCapacity = 1024;

    /** 构建树（工作线程调用；不触碰任何 Qt/GUI 对象）。 */
    void build(const PointCloud& cloud, const std::function<void(double)>& progress = nullptr);
    void clear();
    bool empty() const { return m_nodes.empty(); }

    const Aabb& bounds() const { return m_bounds; }
    const std::vector<LodNode>& nodes() const { return m_nodes; }
    /** 排序槽位 → 原始点索引。 */
    uint64_t sourceIndex(uint64_t slot) const { return m_order[slot]; }
    /** 代表集槽位 → 原始点索引。 */
    uint64_t repIndex(uint64_t slot) const { return m_reps[slot]; }

    /** 视锥剔除 + LOD 选择（budget = 全局点预算）。 */
    std::vector<DrawRange> selectVisible(const Camera& camera, float aspect,
                                         uint32_t budget) const;

    /** CPU 射线拾取：worldRadius = 6px 在当前视距下换算的世界半径。 */
    bool pick(const glm::vec3& origin, const glm::vec3& dir, float worldRadius,
              uint64_t& outIndex) const;

private:
    void split(int nodeIndex, const PointCloud& cloud);
    int makeChild(int parent, int octant, uint64_t begin, uint32_t count,
                  const PointCloud& cloud);
    Aabb aabbOf(uint64_t begin, uint32_t count, const PointCloud& cloud) const;
    void makeRepresentatives(int nodeIndex, const PointCloud& cloud);
    bool rayBox(const glm::vec3& o, const glm::vec3& invD,
                const Aabb& box, float& t) const;

    Aabb m_bounds;
    std::vector<LodNode> m_nodes;
    std::vector<uint64_t> m_order;   // 排序后槽位 → 原始点索引
    std::vector<uint64_t> m_reps;    // 所有节点的代表点（原始索引），按节点连续存放
    const std::vector<float>* m_xyz = nullptr;  // 借用 PointCloud::xyz()，生命周期由 RenderObject 保证
};

}  // namespace pcdv::render
