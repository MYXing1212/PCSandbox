#include "GridAxisRenderer.h"

#include "GlCompat.h"

#include <QOpenGLContext>
#include <QOpenGLVersionFunctionsFactory>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace pcdv::render {
namespace {

/** 取 1/2/5×10^n 中不超过 raw 的最大值，保证网格间距是“好看”的数。 */
float niceStep(float raw) {
    if (!(raw > 0.0f) || !std::isfinite(raw)) return 1.0f;
    const int exp10 = static_cast<int>(std::floor(std::log10(raw)));
    const float scale = std::pow(10.0f, static_cast<float>(exp10));
    const float mantissa = raw / scale;
    float pick = 1.0f;
    for (float m : {1.0f, 2.0f, 5.0f, 10.0f}) {
        if (m <= mantissa + 1e-6f) pick = m;
    }
    return pick * scale;
}

}  // namespace

bool GridAxisRenderer::initialize(ShaderManager* shaders, const RendererPalette& palette) {
    m_shaders = shaders;
    m_palette = palette;
    QOpenGLContext* ctx = QOpenGLContext::currentContext();
    gl = ctx ? QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_4_3_Core>(ctx) : nullptr;
    if (!gl || !shaders) return false;
    gl->initializeOpenGLFunctions();
    gl->glGenVertexArrays(1, &m_vao);
    gl->glGenBuffers(1, &m_vbo);
    gl->glBindVertexArray(m_vao);
    gl->glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    constexpr GLsizei stride = 7 * static_cast<GLsizei>(sizeof(float));
    gl->glEnableVertexAttribArray(0);
    gl->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);
    gl->glEnableVertexAttribArray(1);
    // OpenGL 约定：glVertexAttribPointer 的指针实参编码的是缓冲区字节偏移，必须整数转指针。
    // NOLINTNEXTLINE(performance-no-int-to-ptr)
    const void* colorOffset = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(3 * sizeof(float)));
    gl->glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, colorOffset);
    gl->glBindVertexArray(0);
    m_ready = true;
    return true;
}

void GridAxisRenderer::release() {
    if (!gl) return;
    if (m_vbo) gl->glDeleteBuffers(1, &m_vbo);
    if (m_vao) gl->glDeleteVertexArrays(1, &m_vao);
    m_vbo = m_vao = 0;
    m_gridVertices = m_axisVertices = 0;
    m_ready = false;
}

void GridAxisRenderer::pushLine(std::vector<float>& out, float ax, float ay, float az,
                                float bx, float by, float bz, const Rgb& color, float alpha) {
    for (const auto& p : {std::array<float, 3>{ax, ay, az}, std::array<float, 3>{bx, by, bz}}) {
        out.push_back(p[0]); out.push_back(p[1]); out.push_back(p[2]);
        out.push_back(color[0]); out.push_back(color[1]); out.push_back(color[2]);
        out.push_back(alpha);
    }
}

void GridAxisRenderer::rebuild(const Aabb& bounds) {
    if (!gl || !m_ready) return;
    std::vector<float> data;
    m_gridVertices = 0;
    m_axisVertices = 0;

    // 无点云（空场景/加载中）也保留地面参考，避免视口只有纯背景。
    const bool valid = bounds.isValid();
    const Eigen::Vector3f c = valid ? bounds.center() : Eigen::Vector3f(0.0f, 0.0f, 0.0f);
    const float span = valid ? std::max(bounds.diagonalLength(), 1.0f) : 10.0f;
    const float groundY = valid ? bounds.min().y() : 0.0f;
    const float step = niceStep(span / 20.0f);
    const int steps = 10;  // -10..10 → 20 格
    const float half = step * steps;

    // 次网格弱、主网格（每 5 格）亮且用微偏移双线增加“粗感”。
    const float minorAlpha = 0.24f;
    const float majorAlpha = 0.78f;
    const float thick = step * 0.012f;
    for (int i = -steps; i <= steps; ++i) {
        const float t = static_cast<float>(i) * step;
        const bool major = (i % 5 == 0);
        const float alpha = major ? majorAlpha : minorAlpha;
        pushLine(data, c.x() + t, groundY, c.z() - half,
                 c.x() + t, groundY, c.z() + half, m_palette.gridLine, alpha);
        pushLine(data, c.x() - half, groundY, c.z() + t,
                 c.x() + half, groundY, c.z() + t, m_palette.gridLine, alpha);
        if (major) {
            pushLine(data, c.x() + t + thick, groundY, c.z() - half,
                     c.x() + t + thick, groundY, c.z() + half, m_palette.gridLine, majorAlpha);
            pushLine(data, c.x() - half, groundY, c.z() + t + thick,
                     c.x() + half, groundY, c.z() + t + thick, m_palette.gridLine, majorAlpha);
        }
    }
    m_gridVertices = static_cast<int>(data.size() / 7);

    // XYZ 三轴与箭头：颜色全部来自 palette，末端用四根短线段组成锥形箭头。
    const float len = half * 0.92f;
    const float arrow = std::max(len * 0.055f, step * 0.35f);
    const float barb = arrow * 0.42f;
    auto arrowHead = [this, &data](float px, float py, float pz,
                                   float ux, float uy, float uz,
                                   float s1x, float s1y, float s1z,
                                   float s2x, float s2y, float s2z,
                                   float arrowLen, float barbLen, const Rgb& color) {
        const float bx = px - ux * arrowLen;
        const float by = py - uy * arrowLen;
        const float bz = pz - uz * arrowLen;
        pushLine(data, px, py, pz, bx + s1x * barbLen, by + s1y * barbLen, bz + s1z * barbLen,
                 color, 1.0f);
        pushLine(data, px, py, pz, bx - s1x * barbLen, by - s1y * barbLen, bz - s1z * barbLen,
                 color, 1.0f);
        pushLine(data, px, py, pz, bx + s2x * barbLen, by + s2y * barbLen, bz + s2z * barbLen,
                 color, 1.0f);
        pushLine(data, px, py, pz, bx - s2x * barbLen, by - s2y * barbLen, bz - s2z * barbLen,
                 color, 1.0f);
    };

    pushLine(data, c.x(), groundY, c.z(), c.x() + len, groundY, c.z(), m_palette.axisX, 1.0f);
    arrowHead(c.x() + len, groundY, c.z(), 1.0f, 0.0f, 0.0f,
              0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, arrow, barb, m_palette.axisX);

    pushLine(data, c.x(), groundY, c.z(), c.x(), groundY + len, c.z(), m_palette.axisY, 1.0f);
    arrowHead(c.x(), groundY + len, c.z(), 0.0f, 1.0f, 0.0f,
              1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, arrow, barb, m_palette.axisY);

    pushLine(data, c.x(), groundY, c.z(), c.x(), groundY, c.z() + len, m_palette.axisZ, 1.0f);
    arrowHead(c.x(), groundY, c.z() + len, 0.0f, 0.0f, 1.0f,
              1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, arrow, barb, m_palette.axisZ);

    // 原点小十字，增强“地面参考系”的可读性。
    const float o = step * 0.25f;
    pushLine(data, c.x() - o, groundY, c.z(), c.x() + o, groundY, c.z(), m_palette.gridLine, 0.9f);
    pushLine(data, c.x(), groundY, c.z() - o, c.x(), groundY, c.z() + o, m_palette.gridLine, 0.9f);

    m_axisVertices = static_cast<int>(data.size() / 7) - m_gridVertices;

    gl->glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    gl->glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(data.size() * sizeof(float)),
                     data.data(), GL_STATIC_DRAW);
}

void GridAxisRenderer::draw(const Camera& camera, float aspect, bool showGrid, bool showAxes) {
    if (!gl || !m_ready || (!showGrid && !showAxes)) return;
    auto* p = m_shaders->grid();
    if (!p || !p->bind()) return;
    p->setUniformValue("u_viewProj", toQtMatrix(camera.viewProjection(aspect)));
    p->setUniformValue("u_cameraPos", toQtVector(camera.position()));
    p->setUniformValue("u_fadeDistance", camera.distance() * 8.0f);
    gl->glBindVertexArray(m_vao);
    gl->glEnable(GL_BLEND);
    gl->glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    if (showGrid && m_gridVertices) gl->glDrawArrays(GL_LINES, 0, m_gridVertices);
    if (showAxes && m_axisVertices) gl->glDrawArrays(GL_LINES, m_gridVertices, m_axisVertices);
    gl->glDisable(GL_BLEND);
    gl->glBindVertexArray(0);
    p->release();
}

}  // namespace pcdv::render
