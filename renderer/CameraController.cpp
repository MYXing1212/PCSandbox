#include "CameraController.h"

namespace pcdv::render {

bool CameraController::begin(Qt::MouseButton button, Qt::KeyboardModifiers mods,
                             const QPoint& pos) {
    (void)mods;  // 平移修饰键改由 setPanKeyHeld 跟踪（Qt 无 SpaceModifier）
    m_start = m_last = pos;
    if (button == Qt::LeftButton && (mods & Qt::AltModifier)) {
        m_mode = DragMode::BoxSelect;
    } else if (button == Qt::MiddleButton ||
               (button == Qt::LeftButton && m_panKeyHeld)) {
        m_mode = DragMode::Pan;
    } else if (button == Qt::LeftButton) {
        m_mode = DragMode::Orbit;
    } else {
        m_mode = DragMode::None;
    }
    return m_mode != DragMode::None;
}

void CameraController::move(const QPoint& pos, float viewportHeight, Camera& camera) {
    const QPoint delta = pos - m_last;
    m_last = pos;
    switch (m_mode) {
        case DragMode::Orbit:
            camera.orbit(static_cast<float>(delta.x()) * 0.35f,
                         static_cast<float>(-delta.y()) * 0.35f);
            break;
        case DragMode::Pan:
            camera.pan(static_cast<float>(delta.x()), static_cast<float>(delta.y()),
                       viewportHeight);
            break;
        case DragMode::BoxSelect:
        case DragMode::None:
        default:
            break;
    }
}

void CameraController::end() { m_mode = DragMode::None; }

QRect CameraController::selectionRect() const {
    if (m_mode != DragMode::BoxSelect) return {};
    return QRect(m_start, m_last).normalized();
}

}  // namespace pcdv::render
