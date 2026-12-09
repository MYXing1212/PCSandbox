#pragma once

/**
 * GridAxisRenderer.h — 地面网格 + 三色坐标轴（UIUX §7.1，G 键切换）。
 * 颜色全部来自注入的 RendererPalette（Token），不新造颜色。
 */

#include "../common/Aabb.h"
#include "Camera.h"
#include "Palette.h"
#include "ShaderManager.h"

#include <QOpenGLFunctions_4_3_Core>

#include <vector>

namespace pcdv::render {

class GridAxisRenderer {
public:
    bool initialize(ShaderManager* shaders, const RendererPalette& palette);
    void setPalette(const RendererPalette& palette) { m_palette = palette; }
    void release();
    /** 点云 AABB 变化时重建线与颜色（20×20 网格 + 三轴）。 */
    void rebuild(const Aabb& bounds);
    void draw(const Camera& camera, float aspect, bool showGrid, bool showAxes);

private:
    void pushLine(std::vector<float>& out, float ax, float ay, float az,
                  float bx, float by, float bz, const Rgb& color, float alpha = 1.0f);

    QOpenGLFunctions_4_3_Core* gl = nullptr;
    ShaderManager* m_shaders = nullptr;
    RendererPalette m_palette{};
    unsigned m_vao = 0;
    unsigned m_vbo = 0;
    int m_gridVertices = 0;
    int m_axisVertices = 0;
    bool m_ready = false;
};

}  // namespace pcdv::render
