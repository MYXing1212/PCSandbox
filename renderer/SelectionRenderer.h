#pragma once

/**
 * SelectionRenderer.h — 几何叠加层（点选圆环 / 包围盒虚线）。
 * 文字 HUD 与框选矩形由 Qt 覆盖层绘制；这里只画真正的 3D 几何。
 */

#include "../common/Aabb.h"
#include "Camera.h"
#include "Palette.h"
#include "ShaderManager.h"

#include <QOpenGLFunctions_4_3_Core>

namespace pcdv::render {

class SelectionRenderer {
public:
    bool initialize(ShaderManager* shaders, const RendererPalette& palette);
    void setPalette(const RendererPalette& palette) { m_palette = palette; }
    void release();
    /** 6px 点选圆环，150ms 脉冲由调用方传入 alpha（0..1）。 */
    void drawPickRing(const glm::vec3& point, float radius, float alpha);
    /** 选中实体 AABB：12 条边 + 8 角点以线框表达。 */
    void drawBox(const Aabb& box, float alpha = 0.7f);
    /**
     * 任意线段批绘制（顶点已是成对的 (a,b)）。法线线段复用这条管线，
     * 不必为几万条短线再单独开一个 shader program。
     * 调用前需先 setViewProj（RenderEngine 是友元）。
     */
    void drawSegments(const float* data, int vertices, const Rgb& color, float alpha);

private:
    void upload(const float* data, int vertices);
    void drawLines(int vertices, const Rgb& color, float alpha, const glm::mat4& viewProj);
    void setViewProj(const glm::mat4& vp) { m_viewProj = vp; }
    friend class RenderEngine;

    QOpenGLFunctions_4_3_Core* gl = nullptr;
    ShaderManager* m_shaders = nullptr;
    RendererPalette m_palette{};
    glm::mat4 m_viewProj{1.0f};
    unsigned m_vao = 0;
    unsigned m_vbo = 0;
    bool m_ready = false;
};

}  // namespace pcdv::render
