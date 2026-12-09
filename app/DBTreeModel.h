#pragma once

/**
 * DBTreeModel.h — SceneDocument 的树形视图模型（QAbstractItemModel 实现）。
 * 两个固定分组：场景 / 结果；行内显示可见性图标与点数（mono）。
 */

#include "Icons.h"
#include "SceneDocument.h"

#include <QStandardItemModel>

namespace pcdv::app {

class DBTreeModel : public QStandardItemModel {
    Q_OBJECT
public:
    explicit DBTreeModel(SceneDocument* document, QObject* parent = nullptr);

    void rebuild();
    /** 返回该行对应实体 id；分组行返回空串。 */
    QString entityIdForIndex(const QModelIndex& index) const;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

private slots:
    void onDocumentChanged(const QString& id);

private:
    SceneDocument* m_document = nullptr;
};

}  // namespace pcdv::app
