#pragma once

/**
 * GlViewportWidget.h — QOpenGLWidget 视口（GL 4.3 core）。
 * 只做上下文/事件转发；绘制编排在 RenderEngine，文字 HUD 在 HudOverlay。
 */

#include "Camera.h"
#include "CameraController.h"
#include "ColorRulerWidget.h"
#include "HudOverlay.h"
#include "RenderEngine.h"

#include <QContextMenuEvent>
#include <QElapsedTimer>
#include <QOpenGLWidget>
#include <QTimer>
#include <QVector3D>

#include <cstdint>

namespace pcdv::render {

class GlViewportWidget : public QOpenGLWidget {
    Q_OBJECT
public:
    explicit GlViewportWidget(QWidget* parent = nullptr);

    void setObject(RenderObject* object);
    RenderObject* object() const { return m_object; }
    const Camera& camera() const { return m_camera; }
    void setCamera(const Camera& camera) { m_camera = camera; update(); }
    void applyPreset(ViewPreset preset);
    void fitToBounds();

    void setBackground(ViewportBackground bg) { m_background = bg; update(); }
    void setShowGrid(bool on) { m_showGrid = on; update(); }
    void setShowAxes(bool on) { m_showAxes = on; update(); }
    /** 法线线段：线段顶点由 RenderObject 惰性构建（点云无法线时按局部邻域拟合）。 */
    void setShowNormals(bool on) { m_engine.setShowNormals(on); update(); }
    /** LOD 全局点预算（点）。超容量会被引擎夹到 kCapacity。 */
    void setPointBudget(uint32_t points) { m_engine.setPointBudget(points); update(); }
    /** 当前生效的点预算（自检/状态栏读取；超容量已被引擎夹紧）。 */
    uint32_t pointBudget() const { return m_engine.pointBudget(); }
    void setHudVisible(bool on) { m_hud->setVisibleHud(on); }
    void setCameraLinked(bool on) { m_linked = on; }
    bool cameraLinked() const { return m_linked; }
    void applyHudStyle(const HudStyle& style);
    /** 从 design-tokens.json 注入渲染层配色（清屏/网格/轴/NaN/缺陷色）。 */
    void applyRendererPalette(const RendererPalette& palette);
    /** 处理中反馈：中央 spinner + 半透明遮罩（io/app 层可直接调用）。 */
    void setBusy(bool busy);

signals:
    void fpsChanged(double fps);
    void cameraChanged();
    void pointPicked(quint64 pointIndex, const QVector3D& worldPos);
    void boxSelected(const QRect& rect);
    void glError(const QString& message);
    /** 鼠标当前位置反投影到参考平面后的世界坐标（即使未拖拽也会发出）。 */
    void cursorWorldChanged(double x, double y, double z);
    /** 右键菜单 selects 的动作键，由 MainWindow 转发到对应 Ribbon QAction。 */
    void viewCommandRequested(const QString& key);

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeGL(int w, int h) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void keyReleaseEvent(QKeyEvent* e) override;

private:
    void updateHudText();
    /** 把 renderer palette 的轴色/异常色同步到 HudStyle 新字段（app 无需改动）。 */
    void syncHudStyleFromPalette();
    void emitCursorWorld(const QPoint& pos);

    RenderEngine m_engine;
    Camera m_camera;
    CameraController m_controller;
    RenderObject* m_object = nullptr;
    RenderObject* m_appliedObject = nullptr;
    HudOverlay* m_hud = nullptr;
    ColorRulerWidget* m_ruler = nullptr;
    HudStyle m_hudStyle{};
    QTimer m_busyTimer;
    QElapsedTimer m_clock;
    QElapsedTimer m_pickClock;
    QPoint m_pickScreenPos;
    quint64 m_pickedIndex = 0;
    QVector3D m_pickedWorld;
    QString m_fieldName;
    ViewportBackground m_background = ViewportBackground::Default;
    bool m_showGrid = true;
    bool m_showAxes = true;
    bool m_linked = true;
    bool m_initialized = false;
    bool m_busy = false;
    int m_frames = 0;
    qint64 m_lastFpsUpdate = 0;
    double m_lastFps = 0.0;
};

}  // namespace pcdv::render
