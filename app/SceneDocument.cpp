#include "SceneDocument.h"

#include <QUuid>

namespace pcdv::app {

SceneDocument::SceneDocument(QObject* parent) : QObject(parent) {}

QString SceneDocument::addPointCloud(const QString& name,
                                     std::shared_ptr<pcdv::PointCloud> cloud,
                                     const QString& group) {
    SceneEntity e;
    e.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    e.name = name;
    e.kind = EntityKind::PointCloud;
    e.group = group;
    e.cloud = std::move(cloud);
    m_entities.push_back(std::move(e));
    emit entityAdded(m_entities.last().id);
    return m_entities.last().id;
}

QString SceneDocument::addResult(const QString& parentId, const QString& algoId,
                                 std::shared_ptr<pcdv::PointCloud> cloud,
                                 const QString& metricsJson) {
    SceneEntity e;
    e.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const SceneEntity* parent = find(parentId);
    e.name = (parent ? parent->name + QStringLiteral(" · ") : QString()) + algoId;
    e.kind = EntityKind::Result;
    e.group = QStringLiteral("result");
    e.algoId = algoId;
    e.parentId = parentId;
    e.metricsJson = metricsJson;
    e.cloud = std::move(cloud);
    m_entities.push_back(std::move(e));
    emit entityAdded(m_entities.last().id);
    return m_entities.last().id;
}

QString SceneDocument::addDepthImage(const QString& name,
                                     std::shared_ptr<pcdv::DepthImage> depth,
                                     const QString& group) {
    SceneEntity e;
    e.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    e.name = name;
    e.kind = EntityKind::DepthImage;
    e.group = group;
    e.depth = std::move(depth);
    m_entities.push_back(std::move(e));
    emit entityAdded(m_entities.last().id);
    return m_entities.last().id;
}

void SceneDocument::remove(const QString& id) {
    for (int i = 0; i < m_entities.size(); ++i) {
        if (m_entities[i].id == id) {
            m_entities.removeAt(i);
            if (m_selectedId == id) m_selectedId.clear();
            emit entityRemoved(id);
            return;
        }
    }
}

const SceneEntity* SceneDocument::find(const QString& id) const {
    for (const auto& e : m_entities) {
        if (e.id == id) return &e;
    }
    return nullptr;
}

SceneEntity* SceneDocument::find(const QString& id) {
    for (auto& e : m_entities) {
        if (e.id == id) return &e;
    }
    return nullptr;
}

QVector<QString> SceneDocument::ids() const {
    QVector<QString> out;
    out.reserve(m_entities.size());
    for (const auto& e : m_entities) out.push_back(e.id);
    return out;
}

QVector<QString> SceneDocument::idsByGroup(const QString& group) const {
    QVector<QString> out;
    for (const auto& e : m_entities) {
        if (e.group == group) out.push_back(e.id);
    }
    return out;
}

void SceneDocument::setSelected(const QString& id) {
    if (m_selectedId == id) return;
    m_selectedId = id;
    emit selectionChanged(id);
}

void SceneDocument::setVisible(const QString& id, bool visible) {
    SceneEntity* e = find(id);
    if (!e || e->visible == visible) return;
    e->visible = visible;
    emit visibilityChanged(id);
}

}  // namespace pcdv::app
