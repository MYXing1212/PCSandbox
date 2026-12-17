#pragma once

/**
 * RenderEngine.h — 绘制编排（架构 §3.1）。
 * 每帧：清屏(Token) → 深灰渐变背景 → 网格/坐标轴 → 点预算 LOD 选择 → VBO/SSBO → 一次批量绘制
 *      → 几何选择叠加。文字 HUD 不在此（由 Qt 覆盖层绘制）。
 */

#include "Camera.h"
#include "ColorMapLut.h"
#include "GridAxisRenderer.h"
#include "Palette.h"
#include "PointBufferPool.h"
#include "RenderObject.h"
#include "SelectionRenderer.h"
#include "ShaderManager.h"

#include <QOpenGLFunctions_4_3_Core>
#include <QString>

#include <cstdint>

namespace pcdv::render {

struct RenderStats {
    uint64_t drawnPoints = 0;
    uint64_t totalPoints = 0;
    int lodDepth = 0;
    float frameMs = 0.0f;
};

class RenderEngine {
public:
    bool initialize();
    void shutdown();
    bool isReady() const { return m_ready; }

    /** 从 design-tokens.json 注入色值（唯一入口，禁止裸色值）。 */
    void setPalette(const RendererPalette& palette);
    const RendererPalette& palette() const { return m_palette; }
    void setObject(RenderObject* object);
    RenderObject* object() const { return m_object; }

    /** 着色参数变化后刷新属性 SSBO（不动几何八叉树）。 */
    void refreshAttributes();
    void setViewportHeight(float h) { m_viewportHeight = h; }
    /** 设备像素比：gl_PointSize 单位是设备像素，1.5x 屏上要按比例放大才与设计像素一致。 */
    void setPixelRatio(float dpr) { m_pixelRatio = dpr > 0.0f ? dpr : 1.0f; }
    void setScalarRange(float vmin, float vmax) { m_vmin = vmin; m_vmax = vmax; }
    /**
     * LOD 全局点预算（点）。0 = 用满缓冲区容量。
     * 上限就是 PointBufferPool::kCapacity —— 池子按这个尺寸分配 VBO，
     * 传更大的值没有意义，会在 prepare() 里被截断。
     */
    void setPointBudget(uint32_t points) {
        m_pointBudget = (points == 0 || points > PointBufferPool::kCapacity)
                            ? PointBufferPool::kCapacity
                            : points;
    }
    uint32_t pointBudget() const { return m_pointBudget; }
    /** 法线线段开关（数据由 RenderObject 惰性构建，可能走拟合）。 */
    void setShowNormals(bool on) { m_showNormals = on; }
    bool showNormals() const { return m_showNormals; }
    void setPulseTime(float seconds) { m_time = seconds; }

    void render(const Camera& camera, float aspect, ViewportBackground background,
                bool showGrid, bool showAxes);
    /** 选择叠加（GL 几何层；文字 HUD 不在此）。 */
    void drawPickRing(const Camera& camera, float aspect, const glm::vec3& p,
                      float radius, float alpha);
    void drawBox(const Camera& camera, float aspect, const Aabb& box, float alpha = 0.7f);

    const RenderStats& stats() const { return m_stats; }
    const ColorMapLut& lut() const { return m_lut; }
    ColorMapLut& lut() { return m_lut; }
    QString shaderError() const { return m_shaders.lastError(); }

private:
    void updateLut(ColorMap map);
    /** 全屏三角形渐变（无 VBO，gl_VertexID 生成），画在点/网格之前。 */
    void drawGradientBackground(ViewportBackground background);

    ShaderManager m_shaders;
    PointBufferPool m_pool;
    GridAxisRenderer m_grid;
    SelectionRenderer m_selection;
    RendererPalette m_palette{};
    RenderObject* m_object = nullptr;
    ColorMapLut m_lut{ColorMap::Viridis};
    ColorMap m_lutMap = ColorMap::Viridis;
    /** LUT 纹理名：0 = 尚未上传。不能只靠 map==m_lutMap 判缓存——初始 m_lutMap
     *  就是 Viridis 但纹理从未创建，导致选 Viridis 时采样未绑定纹理全黑。 */
    unsigned m_lutTex = 0;
    QOpenGLFunctions_4_3_Core* gl = nullptr;
    unsigned m_bgVao = 0;
    RenderStats m_stats{};
    float m_viewportHeight = 900.0f;
    float m_pixelRatio = 1.0f;
    float m_vmin = 0.0f;
    float m_vmax = 1.0f;
    float m_time = 0.0f;
    uint32_t m_pointBudget = PointBufferPool::kCapacity;
    bool m_showNormals = false;
    bool m_ready = false;
};

}  // namespace pcdv::render
