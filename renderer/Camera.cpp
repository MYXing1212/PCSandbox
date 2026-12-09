#include "Camera.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace pcdv::render {
namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kRad = kPi / 180.0f;
constexpr float kMinPitch = -89.0f;
constexpr float kMaxPitch = 89.0f;

// common::Aabb 用 Eigen 表达坐标，本类用 glm；此处是 Qt-free 的局部转换点。
glm::vec3 toGlm(const Eigen::Vector3f& v) { return glm::vec3(v.x(), v.y(), v.z()); }
}  // namespace

Camera::Camera() = default;

glm::vec3 Camera::position() const {
    const float cp = std::cos(m_pitch * kRad);
    return m_pivot + m_distance * glm::vec3(
        cp * std::sin(m_yaw * kRad),
        std::sin(m_pitch * kRad),
        cp * std::cos(m_yaw * kRad));
}

glm::mat4 Camera::view() const {
    return glm::lookAt(position(), m_pivot, glm::vec3(0.0f, 1.0f, 0.0f));
}

glm::mat4 Camera::projection(float aspect) const {
    const float safeAspect = std::max(aspect, 0.01f);
    if (m_ortho) {
        const float halfH = m_distance * std::tan(m_fovDeg * kRad * 0.5f);
        const float halfW = halfH * safeAspect;
        return glm::ortho(-halfW, halfW, -halfH, halfH, -m_far, m_far);
    }
    return glm::perspective(m_fovDeg * kRad, safeAspect, m_near, m_far);
}

void Camera::orbit(float dxDeg, float dyDeg) {
    m_yaw = std::fmod(m_yaw + dxDeg, 360.0f);
    m_pitch = std::clamp(m_pitch + dyDeg, kMinPitch, kMaxPitch);
}

void Camera::pan(float dxPixels, float dyPixels, float viewportHeight) {
    const float worldPerPixel = (2.0f * m_distance * std::tan(m_fovDeg * kRad * 0.5f)) /
                                std::max(viewportHeight, 1.0f);
    const glm::mat4 v = view();
    const glm::vec3 right{v[0][0], v[1][0], v[2][0]};
    const glm::vec3 up{v[0][1], v[1][1], v[2][1]};
    m_pivot += (-dxPixels * right + dyPixels * up) * worldPerPixel;
}

void Camera::zoom(float wheelDelta) {
    m_distance = std::clamp(m_distance * std::pow(0.9f, wheelDelta), 1e-3f, 1e7f);
}

void Camera::fit(const Aabb& box) {
    if (!box.isValid()) return;
    m_pivot = toGlm(box.center());
    m_distance = std::max(box.boundingRadius() * 2.5f, 1.0f);
    m_far = std::max(m_distance * 20.0f, box.diagonalLength() * 10.0f);
    m_near = std::max(m_distance * 1e-4f, 1e-4f);
}

void Camera::setPreset(ViewPreset preset, const Aabb& box) {
    if (box.isValid()) {
        m_pivot = toGlm(box.center());
        m_distance = std::max(box.boundingRadius() * 2.5f, 1.0f);
    }
    switch (preset) {
        case ViewPreset::Top:    m_yaw = 0.0f;   m_pitch = 89.0f;  break;
        case ViewPreset::Bottom: m_yaw = 0.0f;   m_pitch = -89.0f; break;
        case ViewPreset::Front:  m_yaw = 180.0f; m_pitch = 0.0f;   break;
        case ViewPreset::Back:   m_yaw = 0.0f;   m_pitch = 0.0f;   break;
        case ViewPreset::Left:   m_yaw = -90.0f; m_pitch = 0.0f;   break;
        case ViewPreset::Right:  m_yaw = 90.0f;  m_pitch = 0.0f;   break;
        case ViewPreset::Iso:
        default:                 m_yaw = 35.0f;  m_pitch = 25.0f;  break;
    }
}

void Camera::rayFromNdc(glm::vec2 ndc, float aspect, glm::vec3& origin, glm::vec3& dir) const {
    const glm::mat4 invViewProj = glm::inverse(viewProjection(aspect));
    const glm::vec4 nearH = invViewProj * glm::vec4(ndc, -1.0f, 1.0f);
    const glm::vec4 farH  = invViewProj * glm::vec4(ndc,  1.0f, 1.0f);
    const glm::vec3 nearP = glm::vec3(nearH) / nearH.w;
    const glm::vec3 farP  = glm::vec3(farH) / farH.w;
    origin = nearP;
    dir = glm::normalize(farP - nearP);
}

}  // namespace pcdv::render
