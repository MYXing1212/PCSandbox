#include "ShaderManager.h"

#include <QFile>

namespace pcdv::render {

bool ShaderManager::initialize() {
    m_ready = buildProgram(QStringLiteral(":/shaders/points.vert"),
                           QStringLiteral(":/shaders/points.frag"), m_points) &&
              buildProgram(QStringLiteral(":/shaders/background.vert"),
                           QStringLiteral(":/shaders/background.frag"), m_background) &&
              buildProgram(QStringLiteral(":/shaders/grid.vert"),
                           QStringLiteral(":/shaders/grid.frag"), m_grid) &&
              buildProgram(QStringLiteral(":/shaders/grid.vert"),
                           QStringLiteral(":/shaders/selection.frag"), m_selection);
    return m_ready;
}

bool ShaderManager::buildProgram(const QString& vertPath, const QString& fragPath,
                                 QOpenGLShaderProgram& program) {
    auto read = [this](const QString& path, QByteArray& out) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            m_error = QStringLiteral("shader 未打包: ") + path;
            return false;
        }
        out = f.readAll();
        return true;
    };

    QByteArray vert;
    QByteArray frag;
    if (!read(vertPath, vert) || !read(fragPath, frag)) return false;

    program.create();
    if (!program.addShaderFromSourceCode(QOpenGLShader::Vertex, vert)) {
        m_error = program.log();
        return false;
    }
    if (!program.addShaderFromSourceCode(QOpenGLShader::Fragment, frag)) {
        m_error = program.log();
        return false;
    }
    if (!program.link()) {
        m_error = program.log();
        return false;
    }
    return true;
}

}  // namespace pcdv::render
