#pragma once

/**
 * ShaderManager.h — GLSL 编译/缓存（架构 §3.3）。
 *
 * 只从 QRC 读取 shader 源码（:/shaders/...），不经文件系统；
 * 四套程序：points / background / grid / selection。initializeGL 期间调用一次。
 */

#include <QOpenGLShaderProgram>
#include <QString>

namespace pcdv::render {

class ShaderManager {
public:
    bool initialize();
    bool isReady() const { return m_ready; }

    QOpenGLShaderProgram* points() { return &m_points; }
    QOpenGLShaderProgram* background() { return &m_background; }
    QOpenGLShaderProgram* grid() { return &m_grid; }
    QOpenGLShaderProgram* selection() { return &m_selection; }

    QString lastError() const { return m_error; }

private:
    bool buildProgram(const QString& vertPath, const QString& fragPath,
                      QOpenGLShaderProgram& program);

    QOpenGLShaderProgram m_points;
    QOpenGLShaderProgram m_background;
    QOpenGLShaderProgram m_grid;
    QOpenGLShaderProgram m_selection;
    QString m_error;
    bool m_ready = false;
};

}  // namespace pcdv::render
