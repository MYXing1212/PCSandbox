#pragma once

/**
 * Camera.h — 轨道相机（pivot + yaw/pitch/distance），透视/正交双模式。
 *
 * 六视图/等轴测 = 预设球坐标；fit() 用点云 Aabb；拾取射线供 CPU 点选。
 * 只依赖 glm 与 common::Aabb，不依赖 Qt（架构 §2.3 依赖方向）。
 */

#include "../common/Aabb.h"

#include <glm/glm.hpp>

namespace pcdv::render {

enum class ViewPreset { Top, Bottom, Front, Back, Left, Right, Iso };

class Camera {
public:
    Camera();

    /** 矩阵（aspect = 视口宽/高）。 */
    glm::mat4 view() const;
    glm::mat4 projection(float aspect) const;
    glm::mat4 viewProjection(float aspect) const { return projection(aspect) * view(); }

    /** 轨道操作。 */
    void orbit(float dxDeg, float dyDeg);
    void pan(float dxPixels, float dyPixels, float viewportHeight);
    void zoom(float wheelDelta);
    void fit(const Aabb& box);

    /** 六视图 + 等轴测（F/数字键快捷入口）。 */
    void setPreset(ViewPreset preset, const Aabb& box);

    /** 正交/透视切换。 */
    bool orthographic() const { return m_ortho; }
    void setOrthographic(bool on) { m_ortho = on; }

    /** 屏幕 NDC(-1..1) → 世界射线，供 CPU 侧八叉树拾取。 */
    void rayFromNdc(glm::vec2 ndc, float aspect, glm::vec3& origin, glm::vec3& dir) const;

    glm::vec3 position() const;
    const glm::vec3& pivot() const { return m_pivot; }
    float distance() const { return m_distance; }
    /** 轨道角（度），供 HUD 屏幕空间 Gizmo 与视角同步。 */
    float yawDeg() const { return m_yaw; }
    float pitchDeg() const { return m_pitch; }

private:
    glm::vec3 m_pivot{0.0f};
    float m_yaw = 35.0f;
    float m_pitch = 25.0f;
    float m_distance = 100.0f;
    float m_fovDeg = 45.0f;
    float m_near = 0.1f;
    float m_far = 100000.0f;
    bool m_ortho = false;
};

}  // namespace pcdv::render
