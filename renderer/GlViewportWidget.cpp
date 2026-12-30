#include "GlViewportWidget.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace pcdv::render {
namespace {

constexpr double kPi = 3.14159265358979323846;

/** 标量字段没有专门的单位元数据；按字段名做保守推断，其余用 a.u.（任意单位）。 */
QString inferScalarUnit(const QString& fieldName) {
    const QString n = fieldName.trimmed().toLower();
    if (n.contains(QStringLiteral("height")) || n.contains(QStringLiteral("elev")) ||
        n == QStringLiteral("z")) {
        return QStringLiteral("m");
    }
    return QStringLiteral("a.u.");
}

/** 世界坐标按米解释：1m / 10cm / 1mm 这类可读标尺。 */
QString formatWorldLength(double v) {
    if (v >= 1.0) return QString::number(v, 'g', 3) + QStringLiteral(" m");
    if (v >= 0.01) return QString::number(v * 100.0, 'g', 3) + QStringLiteral(" cm");
    return QString::number(v * 1000.0, 'g', 3) + QStringLiteral(" mm");
}

/** 1/2/5×10^n 中不超过 target 的最大值。 */
double niceLength(double target) {
    if (!(target > 0.0) || !std::isfinite(target)) return 1.0;
    const int exp10 = static_cast<int>(std::floor(std::log10(target)));
    const double base = std::pow(10.0, exp10);
    double pick = base;
    for (double m : {1.0, 2.0, 5.0, 10.0}) {
        if (m * base <= target * (1.0 + 1e-6)) pick = m * base;
    }
    return pick;
}

}  // namespace

GlViewportWidget::GlViewportWidget(QWidget* parent) : QOpenGLWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);  // Space+左键平移需要接收键盘事件
    setMouseTracking(true);  // 未按键时也上报世界坐标，状态栏不再停在旧值
    setCursor(Qt::OpenHandCursor);  // 明确提示"可拖拽轨道"
    m_hud = new HudOverlay(this);
    m_ruler = new ColorRulerWidget(this);
    m_ruler->setLut(&m_engine.lut());
    m_ruler->setVisible(false);  // 还没有标量场：先别摆一个 0.00~1.00 的假色标
    m_clock.start();
    m_busyTimer.setInterval(50);
    connect(&m_busyTimer, &QTimer::timeout, this, [this]() { m_hud->update(); });
}

void GlViewportWidget::setObject(RenderObject* object) {
    m_object = object;
    m_hud->setEmptyHint(object == nullptr);
    const ScalarField* field = object && object->cloud().field(object->cloud().activeScalarIdx)
                                   ? object->cloud().field(object->cloud().activeScalarIdx)
                                   : nullptr;
    m_fieldName = field ? QString::fromStdString(field->name()) : QString();
    float vmin = 0.0f;
    float vmax = 1.0f;
    const bool usable = field && std::isfinite(field->min()) && std::isfinite(field->max()) &&
                        field->max() > field->min();
    if (usable) {
        vmin = field->min();
        vmax = field->max();
    }
    m_engine.setScalarRange(vmin, vmax);  // 点着色与色标条共用同一物理范围
    m_ruler->setRange(vmin, vmax, inferScalarUnit(m_fieldName), m_fieldName);
    // 空场景没有标量场，色标条只剩 0.00~1.00 的假刻度（还带 NaN 标签），
    // 看起来像数据坏了。没有可用字段就直接隐藏。
    m_ruler->setVisible(usable);
    update();
}

void GlViewportWidget::applyPreset(ViewPreset preset) {
    m_camera.setPreset(preset, m_object ? m_object->bounds() : Aabb{});
    update();
    emit cameraChanged();
}

void GlViewportWidget::fitToBounds() {
    if (m_object) m_camera.fit(m_object->bounds());
    update();
    emit cameraChanged();
}

void GlViewportWidget::syncHudStyleFromPalette() {
    const RendererPalette& pal = m_engine.palette();
    const auto usable = [](const Rgb& c) {
        return c[0] + c[1] + c[2] > 0.02f;  // palette 未注入时全 0，保留语义默认值
    };
    const auto toQColor = [](const Rgb& c) {
        return QColor::fromRgbF(std::clamp(c[0], 0.0f, 1.0f), std::clamp(c[1], 0.0f, 1.0f),
                                std::clamp(c[2], 0.0f, 1.0f));
    };
    if (usable(pal.axisX)) m_hudStyle.gizmoX = toQColor(pal.axisX);
    if (usable(pal.axisY)) m_hudStyle.gizmoY = toQColor(pal.axisY);
    if (usable(pal.axisZ)) m_hudStyle.gizmoZ = toQColor(pal.axisZ);
    // nanHighlight 固定品红（异常语义色），不随主题灰色 NaN 点覆盖。
    m_hud->setStyleTokens(m_hudStyle);
    m_ruler->setStyleTokens(m_hudStyle);
}

void GlViewportWidget::applyHudStyle(const HudStyle& style) {
    m_hudStyle = style;
    syncHudStyleFromPalette();
}

void GlViewportWidget::applyRendererPalette(const RendererPalette& palette) {
    m_engine.setPalette(palette);
    syncHudStyleFromPalette();
}

void GlViewportWidget::setBusy(bool busy) {
    if (m_busy == busy) return;
    m_busy = busy;
    m_hud->setBusy(busy);
    if (busy) m_busyTimer.start();
    else m_busyTimer.stop();
    update();
}

void GlViewportWidget::initializeGL() {
    m_initialized = m_engine.initialize();
    if (!m_initialized) emit glError(m_engine.shaderError());
    else syncHudStyleFromPalette();
}

void GlViewportWidget::paintGL() {
    if (!m_initialized) return;
    if (m_appliedObject != m_object) {
        m_engine.setObject(m_object);
        m_appliedObject = m_object;
        if (m_object) m_camera.fit(m_object->bounds());
    }
    const float dpr = static_cast<float>(devicePixelRatioF());
    m_engine.setViewportHeight(static_cast<float>(height()) * dpr);
    m_engine.setPixelRatio(dpr);
    m_engine.setPulseTime(static_cast<float>(m_clock.elapsed()) / 1000.0f);
    m_engine.render(m_camera,
                    static_cast<float>(width()) / static_cast<float>(std::max(height(), 1)),
                    m_background, m_showGrid, m_showAxes);

    // 点选圆环：150ms 单次脉冲，由 GL 几何层绘制，与 HUD 文字层职责分离。
    if (m_pickClock.isValid() && m_pickClock.elapsed() < 150) {
        const float alpha = 1.0f - static_cast<float>(m_pickClock.elapsed()) / 150.0f;
        const float worldPerPixel = 2.0f * m_camera.distance() *
                                    std::tan(45.0f * 3.14159f / 360.0f) /
                                    static_cast<float>(std::max(height(), 1));
        QVector3D p = m_pickedWorld;
        m_engine.drawPickRing(
            m_camera, static_cast<float>(width()) / static_cast<float>(std::max(height(), 1)),
            glm::vec3(p.x(), p.y(), p.z()), 6.0f * worldPerPixel, alpha);
    }

    ++m_frames;
    const qint64 now = m_clock.elapsed();
    if (now - m_lastFpsUpdate >= 500) {
        m_lastFps = 1000.0 * m_frames / static_cast<double>(now - m_lastFpsUpdate);
        emit fpsChanged(m_lastFps);
        m_frames = 0;
        m_lastFpsUpdate = now;
    }
    m_hud->setGizmoOrientation(m_camera.yawDeg(), m_camera.pitchDeg());
    updateHudText();  // 缩放/相机变化后比例尺立即同步
    m_hud->raise();
    m_ruler->raise();
}

void GlViewportWidget::resizeGL(int w, int h) {
    const int barW = m_ruler->sizeHint().width();
    m_ruler->setGeometry(w - barW, 0, barW, h);
    m_hud->setGeometry(0, 0, w, h);
}

void GlViewportWidget::updateHudText() {
    const auto& s = m_engine.stats();
    const QString top = QStringLiteral("点数 %1 / %2  LOD %3  FPS %4")
                            .arg(s.drawnPoints)
                            .arg(s.totalPoints)
                            .arg(s.lodDepth)
                            .arg(QString::number(m_lastFps, 'f', 0));

    // 投影到屏幕中心的平面尺度：透视与正交均与 Camera::projection 一致。
    const double worldPerPixel =
        (2.0 * m_camera.distance() * std::tan(45.0 * kPi / 360.0)) /
        std::max(height(), 1);
    const double nice = niceLength(worldPerPixel * 80.0);  // 目标约 80px
    const int px = static_cast<int>(std::clamp(std::round(nice / std::max(worldPerPixel, 1e-9)),
                                               20.0, 180.0));
    m_hud->setScaleBarPixels(px);
    m_hud->setHudText(top, m_fieldName, formatWorldLength(nice));
}

void GlViewportWidget::emitCursorWorld(const QPoint& pos) {
    const float w = static_cast<float>(width());
    const float h = static_cast<float>(std::max(height(), 1));
    if (w <= 0.0f) return;
    const float aspect = w / h;
    const glm::vec2 ndc(2.0f * static_cast<float>(pos.x()) / w - 1.0f,
                        1.0f - 2.0f * static_cast<float>(pos.y()) / h);
    glm::vec3 origin, dir;
    m_camera.rayFromNdc(ndc, aspect, origin, dir);

    // 默认参考平面：点云中心高度（无点云时 y=0）；接近平行时退化为过 pivot 的视线垂直平面。
    const float planeY = (m_object && m_object->bounds().isValid())
                             ? m_object->bounds().center().y()
                             : 0.0f;
    float t = -1.0f;
    if (std::abs(dir.y) > 1e-5f) t = (planeY - origin.y) / dir.y;
    if (t <= 0.0f) {
        const glm::vec3 forward = m_camera.pivot() - m_camera.position();
        const float denom = glm::dot(dir, forward);
        if (std::abs(denom) > 1e-6f) {
            t = glm::dot(m_camera.pivot() - origin, forward) / denom;
        }
    }
    if (t > 0.0f && t < 1e9f) {
        const glm::vec3 p = origin + dir * t;
        emit cursorWorldChanged(static_cast<double>(p.x), static_cast<double>(p.y),
                                static_cast<double>(p.z));
    }
}

void GlViewportWidget::mousePressEvent(QMouseEvent* e) {
    e->accept();
    // 点击视口即抢回键盘焦点：悬浮面板按钮已设为 NoFocus，Space+左键平移始终可用。
    setFocus(Qt::OtherFocusReason);
    if (e->modifiers() & Qt::ControlModifier && e->button() == Qt::LeftButton) {
        if (m_object && !m_object->lod().empty()) {
            const float aspect =
                static_cast<float>(width()) / static_cast<float>(std::max(height(), 1));
            const glm::vec2 ndc(2.0f * e->position().x() / width() - 1.0f,
                                1.0f - 2.0f * e->position().y() / height());
            glm::vec3 origin, dir;
            m_camera.rayFromNdc(ndc, aspect, origin, dir);
            const float worldRadius = 6.0f * 2.0f * m_camera.distance() *
                                      std::tan(45.0f * 3.14159f / 360.0f) /
                                      static_cast<float>(std::max(height(), 1));
            quint64 idx = 0;
            if (m_object->lod().pick(origin, dir, worldRadius, idx)) {
                m_pickedIndex = idx;
                const float* xyz = m_object->cloud().xyz().data();
                m_pickedWorld = QVector3D(xyz[3 * idx], xyz[3 * idx + 1], xyz[3 * idx + 2]);
                m_pickScreenPos = e->position().toPoint();
                m_pickClock.restart();  // 3D 圆环由 RenderEngine 绘制，HUD 不重复画
                emit pointPicked(idx, m_pickedWorld);
            }
        }
        return;
    }
    m_controller.begin(e->button(), e->modifiers(), e->position().toPoint());
    setCursor(m_controller.isBoxSelecting() ? Qt::CrossCursor : Qt::OpenHandCursor);
}

void GlViewportWidget::mouseMoveEvent(QMouseEvent* e) {
    // 即使不拖拽也持续报告世界坐标（状态栏/跨模块契约）。
    emitCursorWorld(e->position().toPoint());
    if (m_controller.mode() == DragMode::None) return;
    const float h = static_cast<float>(height());
    m_controller.move(e->position().toPoint(), h, m_camera);
    if (m_controller.isBoxSelecting()) m_hud->setSelectionRect(m_controller.selectionRect());
    setCursor(m_controller.isBoxSelecting() ? Qt::CrossCursor : Qt::ClosedHandCursor);
    update();
    if (m_linked && !m_controller.isBoxSelecting()) emit cameraChanged();
}

void GlViewportWidget::mouseReleaseEvent(QMouseEvent*) {
    const QRect rect = m_controller.selectionRect();
    m_controller.end();
    m_hud->setSelectionRect({});
    setCursor(Qt::OpenHandCursor);
    // 过滤误触产生的几像素小框，避免拖动一下就误触发框选逻辑。
    if (rect.width() >= 4 && rect.height() >= 4) emit boxSelected(rect);
    update();
}

void GlViewportWidget::mouseDoubleClickEvent(QMouseEvent* e) {
    e->accept();
    fitToBounds();  // 双击空白处 Fit，和 CloudCompare 习惯一致
}

void GlViewportWidget::contextMenuEvent(QContextMenuEvent* e) {
    e->accept();
    QMenu menu(this);
    struct Item { const char* key; const char* text; };
    const Item items[] = {
        {"view.iso", "等轴测"}, {"view.top", "俯视"}, {"view.front", "前视"},
        {"view.left", "左视"}, {"view.fit", "贴合"},
        {"view.grid", "网格"}, {"view.axes", "坐标轴"},
    };
    for (const auto& item : items) {
        QAction* a = menu.addAction(QString::fromUtf8(item.text));
        connect(a, &QAction::triggered, this, [this, key = QString::fromLatin1(item.key)]() {
            emit viewCommandRequested(key);
        });
    }
    menu.exec(e->globalPos());
}

void GlViewportWidget::wheelEvent(QWheelEvent* e) {
    e->accept();
    const float steps = static_cast<float>(e->angleDelta().y()) / 120.0f;
    if (qFuzzyIsNull(steps)) return;
    m_camera.zoom(steps);
    update();
    if (m_linked) emit cameraChanged();
}

void GlViewportWidget::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Space && !e->isAutoRepeat()) {
        m_controller.setPanKeyHeld(true);
        setCursor(Qt::OpenHandCursor);
        return;
    }
    QOpenGLWidget::keyPressEvent(e);
}

void GlViewportWidget::keyReleaseEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Space && !e->isAutoRepeat()) {
        m_controller.setPanKeyHeld(false);
        setCursor(Qt::ArrowCursor);
        return;
    }
    QOpenGLWidget::keyReleaseEvent(e);
}

}  // namespace pcdv::render
