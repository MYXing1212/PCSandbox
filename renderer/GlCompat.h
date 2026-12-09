#pragma once

/**
 * GlCompat.h — glm 数学类型 → Qt  uniform 类型的转换边界。
 * 只在调用 QOpenGLShaderProgram::setUniformValue 时使用；
 * Camera/OctreeLod 等核心算法仍保持 Qt-free（依赖只向下）。
 */

#include <QMatrix4x4>
#include <QVector3D>
#include <glm/glm.hpp>

namespace pcdv::render {

inline QMatrix4x4 toQtMatrix(const glm::mat4& m) {
    QMatrix4x4 out;
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) out(r, c) = m[static_cast<size_t>(c)][static_cast<size_t>(r)];
    }
    return out;
}

inline QVector3D toQtVector(const glm::vec3& v) {
    return QVector3D(v.x, v.y, v.z);
}

}  // namespace pcdv::render
