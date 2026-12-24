#pragma once

/**
 * RenderObject.h — 一个可视实体 = PointCloud + LOD 树 + 着色状态（类图 §7）。
 * 几何变化（新结果点云）→ 新 RenderObject；属性变化 → 只刷 SSBO。
 */

#include "../common/PointCloud.h"
#include "../common/PcdvTypes.h"
#include "OctreeLod.h"

#include <functional>

namespace pcdv::render {

class RenderObject {
public:
    explicit RenderObject(const PointCloud& cloud) : m_cloud(cloud) {}

    const PointCloud& cloud() const { return m_cloud; }
    OctreeLod& lod() { return m_lod; }
    const OctreeLod& lod() const { return m_lod; }
    const Aabb& bounds() const { return m_lod.bounds(); }

    /** 工作线程建树，不触碰 Qt/GUI。 */
    void buildLod(const std::function<void(double)>& progress = nullptr) {
        m_lod.build(m_cloud, progress);
    }

    // 着色状态（UI 经控制器修改，不写死在渲染器里）
    // 与 Ribbon「着色」下拉的默认项（顶点 RGB）保持一致，否则界面说 RGB、实际走 LUT。
    pcdv::ShadingMode shading = pcdv::ShadingMode::Rgb;
    pcdv::ColorMap colorMap = pcdv::ColorMap::Viridis;
    float pointSize = 2.0f;
    float rgbGain = 1.0f;   // 顶点 RGB 亮度增益（侧栏「RGB 增益」滑块，1.0 = 原始）
    bool defectHighlight = false;
    /** 特征实例高亮：>0 时仅 label 等于该值的点保持高亮（其余压暗）；0=关闭。
     *  供测量页签特征列表选中行联动视口（measure.feature-extract / reverse-model 标签=特征 label）。 */
    int highlightLabel = 0;
    bool visible = true;

    /**
     * 法线线段顶点（每点 2 个：起点 p、终点 p + n·len）。
     * 点云自带法线就直接用；没有就按局部体素 PCA 拟合一份**仅用于渲染**的，
     * 不回写 PointCloud（算法输入必须保持原始数据）。
     * 首次调用构建，之后缓存；换对象/换数据时由调用方 invalidateNormals()。
     */
    const std::vector<float>& normalSegments() const;
    void invalidateNormals() const {
        m_normalSegments.clear();
        m_normalsReady = false;
    }

private:
    const PointCloud& m_cloud;   // 生命周期归 SceneDocument 实体
    OctreeLod m_lod;
    mutable std::vector<float> m_normalSegments;
    mutable bool m_normalsReady = false;
};

}  // namespace pcdv::render
