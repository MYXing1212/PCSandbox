#include "RenderEngine.h"

#include "GlCompat.h"

#include <QOpenGLContext>
#include <QOpenGLVersionFunctionsFactory>

namespace pcdv::render {
namespace {

Rgb blendRgb(const Rgb& a, const Rgb& b, float t) {
    return Rgb{a[0] + (b[0] - a[0]) * t,
               a[1] + (b[1] - a[1]) * t,
               a[2] + (b[2] - a[2]) * t};
}

}  // namespace

bool RenderEngine::initialize() {
    QOpenGLContext* ctx = QOpenGLContext::currentContext();
    if (!ctx) return false;
    gl = QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_4_3_Core>(ctx);
    if (!gl) return false;
    gl->initializeOpenGLFunctions();
    m_ready = m_shaders.initialize() && m_pool.initialize() &&
              m_grid.initialize(&m_shaders, m_palette) &&
              m_selection.initialize(&m_shaders, m_palette);
    if (m_ready) m_grid.rebuild(Aabb{});  // 空场景也有地面参考
    gl->glGenVertexArrays(1, &m_bgVao);  // 全屏三角形只需绑定空 VAO（core profile）
    gl->glEnable(GL_PROGRAM_POINT_SIZE);
    gl->glEnable(GL_DEPTH_TEST);
    gl->glDepthFunc(GL_LEQUAL);
    return m_ready;
}

void RenderEngine::shutdown() {
    if (gl && m_bgVao) gl->glDeleteVertexArrays(1, &m_bgVao);
    m_bgVao = 0;
    if (gl && m_lutTex) gl->glDeleteTextures(1, &m_lutTex);
    m_lutTex = 0;
    m_lutMap = ColorMap::Viridis;
    m_lut = ColorMapLut(ColorMap::Viridis);
    m_grid.release();
    m_selection.release();
    m_pool.release();
    m_object = nullptr;
    m_ready = false;
}

void RenderEngine::setPalette(const RendererPalette& palette) {
    m_palette = palette;
    if (m_ready) {
        m_grid.setPalette(m_palette);
        m_selection.setPalette(m_palette);
        // 无对象时也要重建：GridAxisRenderer 对无效 Aabb 有原点默认地面网格。
        m_grid.rebuild(m_object ? m_object->bounds() : Aabb{});
    }
}

void RenderEngine::setObject(RenderObject* object) {
    m_object = object;
    if (!m_ready) return;
    if (!m_object) {
        m_grid.rebuild(Aabb{});
        m_stats.totalPoints = 0;
        return;
    }
    m_pool.setCloud(object->cloud());
    m_grid.rebuild(object->bounds());
    m_stats.totalPoints = object->cloud().count();
}

void RenderEngine::refreshAttributes() {
    if (m_ready && m_object) m_pool.refreshAttributes(m_object->lod());
}

void RenderEngine::updateLut(ColorMap map) {
    // m_lutTex==0 表示纹理还没真正创建（首帧 / 上下文重建后）：即使 map 恰好等于
    // 初始值 Viridis 也必须上传，否则 u_lut 采样的是未绑定纹理，所有标量点渲染成全黑。
    if (m_lutTex != 0 && map == m_lutMap) return;
    m_lutMap = map;
    m_lut = ColorMapLut(map);
    if (!m_ready) return;
    auto* p = m_shaders.points();
    if (!p || !p->bind()) return;
    gl->glActiveTexture(GL_TEXTURE0);
    if (m_lutTex) gl->glDeleteTextures(1, &m_lutTex);  // 换色带时释放旧纹理，避免泄漏
    gl->glGenTextures(1, &m_lutTex);
    gl->glBindTexture(GL_TEXTURE_2D, m_lutTex);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, ColorMapLut::kEntries, 1, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, m_lut.data());
    p->setUniformValue("u_lut", 0);
    p->release();
}

void RenderEngine::drawGradientBackground(ViewportBackground background) {
    auto* p = m_shaders.background();
    if (!p || !p->bind()) return;
    // Default: viewportBg1(深) → 与 viewportBg2 轻微混合(略亮)，不再是纯黑。
    // Neutral: 保持中性档整体偏亮，底部为 viewportBg2。
    const Rgb top = (background == ViewportBackground::Neutral)
                        ? blendRgb(m_palette.viewportBg2, m_palette.viewportBg1, 0.25f)
                        : m_palette.viewportBg1;
    const Rgb bottom = (background == ViewportBackground::Neutral)
                           ? m_palette.viewportBg2
                           : blendRgb(m_palette.viewportBg1, m_palette.viewportBg2, 0.55f);
    p->setUniformValue("u_topColor", top[0], top[1], top[2]);
    p->setUniformValue("u_bottomColor", bottom[0], bottom[1], bottom[2]);

    gl->glDisable(GL_DEPTH_TEST);
    gl->glDepthMask(GL_FALSE);
    gl->glBindVertexArray(m_bgVao);
    gl->glDrawArrays(GL_TRIANGLES, 0, 3);
    gl->glBindVertexArray(0);
    gl->glDepthMask(GL_TRUE);
    gl->glEnable(GL_DEPTH_TEST);
    p->release();
}

void RenderEngine::render(const Camera& camera, float aspect, ViewportBackground background,
                          bool showGrid, bool showAxes) {
    if (!gl || !m_ready) return;
    const Rgb& bg = (background == ViewportBackground::Neutral) ? m_palette.viewportBg2
                                                                : m_palette.viewportBg1;
    gl->glClearColor(bg[0], bg[1], bg[2], 1.0f);
    gl->glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    drawGradientBackground(background);
    m_grid.draw(camera, aspect, showGrid, showAxes);

    if (!m_object || !m_object->visible || m_object->lod().empty()) {
        m_stats.drawnPoints = 0;
        return;
    }

    const auto ranges = m_object->lod().selectVisible(camera, aspect, m_pointBudget);
    m_pool.prepare(m_object->lod(), ranges);
    updateLut(m_object->colorMap);

    auto* p = m_shaders.points();
    if (!p || !p->bind()) return;
    p->setUniformValue("u_viewProj", toQtMatrix(camera.viewProjection(aspect)));
    p->setUniformValue("u_pointSize", m_object->pointSize);
    p->setUniformValue("u_pixelRatio", m_pixelRatio);
    p->setUniformValue("u_viewportHeight", m_viewportHeight);
    p->setUniformValue("u_mode", static_cast<int>(m_object->shading));
    p->setUniformValue("u_vmin", m_vmin);
    p->setUniformValue("u_vmax", m_vmax);
    p->setUniformValue("u_time", m_time);  // 缺陷脉冲由 widget 每帧推进
    p->setUniformValue("u_defectHighlight", m_object->defectHighlight);
    p->setUniformValue("u_nanColor", m_palette.nanPoint[0], m_palette.nanPoint[1], m_palette.nanPoint[2]);
    p->setUniformValue("u_defectNg", m_palette.defectNg[0], m_palette.defectNg[1], m_palette.defectNg[2]);
    p->setUniformValue("u_rgbGain", m_object->rgbGain);
    p->setUniformValue("u_highlightLabel", m_object->highlightLabel);
    p->setUniformValue("u_highlightColor", m_palette.selection[0], m_palette.selection[1],
                       m_palette.selection[2]);
    // 每帧显式绑定 LUT 纹理与采样器：paintGL 返回后 Qt 的 QOpenGLWidget 合成会用自己的
    // 纹理占住 0 号纹理单元，若只在 make/换色带时绑定一次，第二帧起 u_lut 采样到的是
    // 别的纹理 → 标量场点云整片变黑（左视口黑、新开右视口亮就是这原因）。
    gl->glActiveTexture(GL_TEXTURE0);
    if (m_lutTex) gl->glBindTexture(GL_TEXTURE_2D, m_lutTex);
    p->setUniformValue("u_lut", 0);
    m_pool.draw(ranges);
    p->release();

    uint64_t drawn = 0;
    for (const auto& r : ranges) drawn += r.count;
    m_stats.drawnPoints = drawn;

    // 法线线段画在点之后：GL_LINES 复用 selection 管线，深度测试已开，会被点正确遮挡。
    if (m_showNormals) {
        const std::vector<float>& seg = m_object->normalSegments();
        if (!seg.empty()) {
            m_selection.setViewProj(camera.viewProjection(aspect));
            m_selection.drawSegments(seg.data(), static_cast<int>(seg.size() / 3),
                                     m_palette.normalLine, 0.85f);
        }
    }
}

void RenderEngine::drawPickRing(const Camera& camera, float aspect, const glm::vec3& p,
                                float radius, float alpha) {
    if (!m_ready) return;
    m_selection.setViewProj(camera.viewProjection(aspect));
    m_selection.drawPickRing(p, radius, alpha);
}

void RenderEngine::drawBox(const Camera& camera, float aspect, const Aabb& box, float alpha) {
    if (!m_ready) return;
    m_selection.setViewProj(camera.viewProjection(aspect));
    m_selection.drawBox(box, alpha);
}

}  // namespace pcdv::render
