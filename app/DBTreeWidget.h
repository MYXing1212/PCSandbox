#pragma once

/**
 * DBTreeWidget.h — 数据树（拖拽指定配准源/目标、右键可见性/删除）。
 * 超长名称省略号截断 + tooltip 全名；icon 仅用 Lucide（16px）。
 */

#include "DBTreeModel.h"

#include <QTreeView>

namespace pcdv::app {

class DBTreeWidget : public QTreeView {
    Q_OBJECT
public:
    explicit DBTreeWidget(SceneDocument* document, QWidget* parent = nullptr);
    static QString mimeType() { return QStringLiteral("application/x-pcdv-entity"); }
    /** 选中某个实体行（导入后自动定位）；找不到就保持原样。 */
    void selectEntity(const QString& id);

signals:
    void entitySelected(const QString& id);
    void entityDropped(const QString& id);

protected:
    void selectionChanged(const QItemSelection& selected, const QItemSelection& deselected) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void startDrag(Qt::DropActions supportedActions) override;

private:
    /** 表头列宽/模式：QStandardItemModel::clear() 会删列，模式随之丢失，必须可重入地重设。 */
    void configureHeader();
    SceneDocument* m_document = nullptr;
    DBTreeModel* m_model = nullptr;
};

}  // namespace pcdv::app
