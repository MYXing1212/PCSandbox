#pragma once

/**
 * PointBufferPool.h — 几何 VBO + 属性 SSBO 驻留池（架构 §3.2/§3.5）。
 *
 * 单个大 VBO（全局点预算）按 LRU 分槽装载可见节点，glBufferSubData 增量上传；
 * 属性（标量/labels/rgb/法线）走独立 SSBO，算法结果刷新只重传属性不动树。
 * 每帧一次 glMultiDrawArrays 汇聚绘制，避免逐节点 draw call。
 *
 * MVP 不做 CUDA-OpenGL 零拷贝（Spec §3）；上传源为主机内存。
 */

#include "../common/PointCloud.h"
#include "OctreeLod.h"

#include <QOpenGLFunctions_4_3_Core>

#include <cstdint>
#include <vector>

namespace pcdv::render {

class PointBufferPool {
public:
    static constexpr uint32_t kCapacity = 8000000;  // 与 kDefaultPointBudget 对齐

    bool initialize();
    void release();
    bool isReady() const { return m_ready; }

    /** 切换点云：重置槽位，几何按需上传。 */
    void setCloud(const PointCloud& cloud);
    /** 活动标量场/labels 变化：只重传驻留节点的属性（不动几何树）。 */
    void refreshAttributes(const OctreeLod& lod);

    /** 确保 range 中节点驻留，返回可直接绘制的 (first,count) 对。 */
    void prepare(const OctreeLod& lod, const std::vector<DrawRange>& ranges);
    void draw(const std::vector<DrawRange>& ranges);

    uint64_t residentPoints() const { return m_resident; }
    uint64_t uploadedBytes() const { return m_uploadedBytes; }

private:
    struct Slot {
        uint64_t begin = 0;         // VBO/SSBO 目标槽起点
        uint64_t srcBegin = 0;      // 源索引起点（排序区间或代表集）
        uint32_t count = 0;
        bool fromRep = false;
        uint64_t stamp = 0;
    };

    int findSlot(const OctreeLod& lod, const DrawRange& range) const;
    bool uploadNode(const OctreeLod& lod, const DrawRange& range);
    void uploadAttribRange(uint64_t dst, const OctreeLod& lod, const DrawRange& range);
    uint64_t allocSlot(uint32_t count);

    QOpenGLFunctions_4_3_Core* gl = nullptr;
    const PointCloud* m_cloud = nullptr;
    std::vector<Slot> m_slots;             // 每节点一个槽
    std::vector<int> m_firsts;
    std::vector<int> m_counts;
    uint64_t m_cursor = 0;
    uint64_t m_clock = 0;
    uint64_t m_resident = 0;
    uint64_t m_uploadedBytes = 0;
    unsigned m_vao = 0;
    unsigned m_vbo = 0;
    unsigned m_ssbo = 0;
    bool m_ready = false;
};

}  // namespace pcdv::render
