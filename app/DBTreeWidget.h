#pragma once

/**
 * DBTreeWidget.h — 数据树（拖拽指定配准源/目标、右键可见性/删除、名称筛选、显隐列）。
 * 超长名称省略号截断 + tooltip 全名；icon 仅用 Lucide（16px）。
 * 第 0 列名称宿主，第 1 列点数（mono 右对齐），第 2 列眼睛图标点击切换可见性。
 */

#include "DBTreeModel.h"

#include <QStringList>
#include <QTreeView>

namespace pcdv::app {

class DBTreeWidget : public QTreeView {
    Q_OBJECT
public:
    explicit DBTreeWidget(SceneDocument* document, QWidget* parent = nullptr);
    static QString mimeType() { return QStringLiteral("application/x-pcdv-entity"); }
    /** 选中某个实体行（导入后自动定位）；找不到就保持原样。 */
    void selectEntity(const QString& id);

    /** 按名称子串筛选（不区分大小写；空串 = 全部显示）。分组行保留并保持展开。 */
    void setFilter(const QString& text);
    QString filterText() const { return m_filter; }
    /** 当前未被筛选隐藏的实体行数量 / 名称（自检与面板巡检用）。 */
    int visibleEntityCount() const;
    QStringList visibleEntityNames() const;
    /** 切换实体可见性（显隐列点击与右键菜单共用）；返回切换后的 visible。 */
    bool toggleVisibility(const QString& id);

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
    void applyFilter();
    void afterRebuild();
    SceneDocument* m_document = nullptr;
    DBTreeModel* m_model = nullptr;
    QString m_filter;
};

}  // namespace pcdv::app
