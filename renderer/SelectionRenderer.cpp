#include "SelectionRenderer.h"

#include "GlCompat.h"

#include <QOpenGLContext>
#include <QOpenGLVersionFunctionsFactory>

#include <array>
#include <cmath>
#include <utility>

namespace pcdv::render {

bool SelectionRenderer::initialize(ShaderManager* shaders, const RendererPalette& palette) {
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
    gl->glEnableVertexAttribArray(0);
    gl->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
    gl->glBindVertexArray(0);
    m_ready = true;
    return true;
}

void SelectionRenderer::release() {
    if (!gl) return;
    if (m_vbo) gl->glDeleteBuffers(1, &m_vbo);
    if (m_vao) gl->glDeleteVertexArrays(1, &m_vao);
    m_vbo = m_vao = 0;
    m_ready = false;
}

void SelectionRenderer::upload(const float* data, int vertices) {
    gl->glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    gl->glBufferData(GL_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(static_cast<size_t>(vertices) * 3 * sizeof(float)),
                     data, GL_DYNAMIC_DRAW);
}

void SelectionRenderer::drawLines(int vertices, const Rgb& color, float alpha,
                                  const glm::mat4& viewProj) {
    auto* p = m_shaders->selection();
    if (!p || !p->bind()) return;
    p->setUniformValue("u_viewProj", toQtMatrix(viewProj));
    p->setUniformValue("u_color", color[0], color[1], color[2], alpha);
    gl->glBindVertexArray(m_vao);
    gl->glEnable(GL_BLEND);
    gl->glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    gl->glDrawArrays(GL_LINES, 0, vertices);
    gl->glDisable(GL_BLEND);
    gl->glBindVertexArray(0);
    p->release();
}

void SelectionRenderer::drawPickRing(const glm::vec3& point, float radius, float alpha) {
    if (!gl || !m_ready) return;
    constexpr int kSegments = 32;
    std::array<float, static_cast<size_t>(kSegments) * 2 * 3> data{};
    for (int i = 0; i < kSegments; ++i) {
        const float a0 = 2.0f * 3.14159265f * static_cast<float>(i) / kSegments;
        const float a1 = 2.0f * 3.14159265f * static_cast<float>(i + 1) / kSegments;
        const size_t o = static_cast<size_t>(i) * 6;
        data[o]     = point.x + radius * std::cos(a0);
        data[o + 1] = point.y + radius * std::sin(a0);
        data[o + 2] = point.z;
        data[o + 3] = point.x + radius * std::cos(a1);
        data[o + 4] = point.y + radius * std::sin(a1);
        data[o + 5] = point.z;
    }
    upload(data.data(), kSegments * 2);
    drawLines(kSegments * 2, m_palette.selection, alpha, m_viewProj);
}

void SelectionRenderer::drawBox(const Aabb& box, float alpha) {
    if (!gl || !m_ready || !box.isValid()) return;
    const glm::vec3 lo(box.min().x(), box.min().y(), box.min().z());
    const glm::vec3 hi(box.max().x(), box.max().y(), box.max().z());
    std::array<glm::vec3, 8> c{
        lo, {hi.x, lo.y, lo.z}, {hi.x, hi.y, lo.z}, {lo.x, hi.y, lo.z},
        {lo.x, lo.y, hi.z}, {hi.x, lo.y, hi.z}, hi, {lo.x, hi.y, hi.z}
    };
    constexpr std::array<std::pair<int, int>, 12> edges{{
        {0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7}
    }};
    std::array<float, static_cast<size_t>(12) * 2 * 3> data{};
    for (size_t e = 0; e < edges.size(); ++e) {
        const glm::vec3& a = c[static_cast<size_t>(edges[e].first)];
        const glm::vec3& b = c[static_cast<size_t>(edges[e].second)];
        const size_t o = e * 6;
        data[o] = a.x; data[o + 1] = a.y; data[o + 2] = a.z;
        data[o + 3] = b.x; data[o + 4] = b.y; data[o + 5] = b.z;
    }
    upload(data.data(), 24);
    drawLines(24, m_palette.selection, alpha, m_viewProj);
}

void SelectionRenderer::drawSegments(const float* data, int vertices, const Rgb& color,
                                     float alpha) {
    if (!gl || !m_ready || !data || vertices <= 0) return;
    upload(data, vertices);
    drawLines(vertices, color, alpha, m_viewProj);
}

}  // namespace pcdv::render
