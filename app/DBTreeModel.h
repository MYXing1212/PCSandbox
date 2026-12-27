#pragma once

/**
 * DBTreeModel.h — SceneDocument 的树形视图模型（QAbstractItemModel 实现）。
 * 工业级数据树三列：名称（类型图标 + tooltip 来源/算法） / 点数·尺寸（mono） / 显隐（eye/eye-off）。
 * 两个固定分组：场景 / 结果，分组行显示子项计数；可见性状态变化触发重建。
 */

#include "Icons.h"
#include "SceneDocument.h"

#include <QStandardItemModel>

namespace pcdv::app {

class DBTreeModel : public QStandardItemModel {
    Q_OBJECT
public:
    explicit DBTreeModel(SceneDocument* document, QObject* parent = nullptr);

    enum Column { ColName = 0, ColCount = 1, ColEye = 2, ColCountTotal = 3 };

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
