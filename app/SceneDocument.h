#pragma once

/**
 * SceneDocument.h — 实体容器（类图 §7）：分组(原始|结果)/可见性/选中/信号。
 * PointCloud 用 shared_ptr 持有以保证 RenderObject 引用稳定；
 * 算法结果不复制几何，只新增实体与结果元信息。
 */

#include "../common/DepthImage.h"
#include "../common/PointCloud.h"

#include <QObject>
#include <QString>
#include <QVector>
#include <memory>

namespace pcdv::app {

enum class EntityKind { PointCloud, DepthImage, Result };

struct SceneEntity {
    QString id;
    QString name;
    EntityKind kind = EntityKind::PointCloud;
    bool visible = true;
    QString group;             // scene | result
    QString algoId;            // Result 实体
    QString parentId;          // 来源实体 id
    QString metricsJson;
    std::shared_ptr<pcdv::PointCloud> cloud;
    std::shared_ptr<pcdv::DepthImage> depth;   // DepthImage 实体
};

class SceneDocument : public QObject {
    Q_OBJECT
public:
    explicit SceneDocument(QObject* parent = nullptr);

    QString addPointCloud(const QString& name, std::shared_ptr<pcdv::PointCloud> cloud,
                          const QString& group = QStringLiteral("scene"));
    QString addResult(const QString& parentId, const QString& algoId,
                      std::shared_ptr<pcdv::PointCloud> cloud, const QString& metricsJson);
    QString addDepthImage(const QString& name, std::shared_ptr<pcdv::DepthImage> depth,
                          const QString& group = QStringLiteral("scene"));
    void remove(const QString& id);

    const SceneEntity* find(const QString& id) const;
    SceneEntity* find(const QString& id);
    QVector<QString> ids() const;
    QVector<QString> idsByGroup(const QString& group) const;
    QString selectedId() const { return m_selectedId; }
    void setSelected(const QString& id);
    void setVisible(const QString& id, bool visible);

signals:
    void entityAdded(const QString& id);
    void entityRemoved(const QString& id);
    void visibilityChanged(const QString& id);
    void selectionChanged(const QString& id);

private:
    QVector<SceneEntity> m_entities;   // 插入顺序 = DB Tree 顺序
    QString m_selectedId;
};

}  // namespace pcdv::app
