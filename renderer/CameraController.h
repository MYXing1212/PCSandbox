#pragma once

/**
 * CameraController.h — 鼠标交互状态机（架构 §3.4）。
 * 左键轨道 / 中键或 Space+左键平移 / 滚轮缩放 / Alt+左键框选 / Ctrl+左键点选。
 * 只操作 Camera，不触碰 QWidget（便于单测与多视口复用）。
 */

#include "Camera.h"

#include <QPoint>
#include <QRect>
#include <Qt>

namespace pcdv::render {

enum class DragMode { None, Orbit, Pan, BoxSelect };

class CameraController {
public:
    /** 返回本次按下是否由控制器吞掉（true = 需要更新指针形状）。 */
    bool begin(Qt::MouseButton button, Qt::KeyboardModifiers mods, const QPoint& pos);
    void move(const QPoint& pos, float viewportHeight, Camera& camera);
    void end();

    DragMode mode() const { return m_mode; }
    bool isBoxSelecting() const { return m_mode == DragMode::BoxSelect; }
    QRect selectionRect() const;

    /** 空格键按住状态（Qt 无 SpaceModifier，由视口 keyPress/keyRelease 驱动）。 */
    void setPanKeyHeld(bool on) { m_panKeyHeld = on; }
    bool panKeyHeld() const { return m_panKeyHeld; }

private:
    DragMode m_mode = DragMode::None;
    QPoint m_start;
    QPoint m_last;
    bool m_panKeyHeld = false;
};

}  // namespace pcdv::render
