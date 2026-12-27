#include "DBTreeWidget.h"

#include <QContextMenuEvent>
#include <QDrag>
#include <QHeaderView>
#include <QMenu>
#include <QMimeData>
#include <QSignalBlocker>

namespace pcdv::app {

DBTreeWidget::DBTreeWidget(SceneDocument* document, QWidget* parent)
    : QTreeView(parent), m_document(document) {
    m_model = new DBTreeModel(document, this);
    setModel(m_model);
    setObjectName(QStringLiteral("dbTree"));
    setDragEnabled(true);
    setAcceptDrops(true);
    setDragDropMode(QAbstractItemView::DragOnly);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setRootIsDecorated(true);
    setTextElideMode(Qt::ElideRight);
    setUniformRowHeights(true);
    setToolTipDuration(-1);
    // 表头：加深底色（QSS）、固定高度、不可被拖动移动，视觉上与内容行分离。
    header()->setFixedHeight(26);
    header()->setSectionsMovable(false);
    header()->setHighlightSections(false);
    // 层级缩进 + 展开/折叠三角：启用根装饰并给 branch 留出绘制空间。
    setRootIsDecorated(true);
    setIndentation(18);
    // rebuild() 走的是 clear()+appendRow，会丢掉展开状态；不重新展开的话，
    // 导入点云后"场景"组是收起的，用户看到的还是一棵空树。
    expandAll();
    // 必须排队：modelReset 是在 clear() 内部同步发出的，那一刻新行还没 append，
    // 直接 expandAll 等于对空树展开。排队到事件循环下一轮，rebuild 已经结束。
    configureHeader();
    connect(m_model, &QAbstractItemModel::modelReset, this, [this]() {
        configureHeader();  // clear() 删过列，模式已重置
        expandAll();
        afterRebuild();
    }, Qt::QueuedConnection);
    connect(m_model, &QAbstractItemModel::rowsInserted, this, [this]() {
        expandAll();
        applyFilter();
    });
    // 文档侧选中（例如导入后自动选中）要同步到树的当前行，否则属性面板有了内容、
    // 树上却没有任何高亮，用户会以为没选中。
    connect(m_document, &SceneDocument::selectionChanged, this, &DBTreeWidget::selectEntity);
    // 显隐列点击：眼睛图标直接切换可见性（不改变选中行）。
    connect(this, &QTreeView::clicked, this, [this](const QModelIndex& idx) {
        if (!idx.isValid() || idx.column() != DBTreeModel::ColEye) return;
        const QString id = m_model->entityIdForIndex(idx);
        if (!id.isEmpty()) toggleVisibility(id);
    });
}

void DBTreeWidget::configureHeader() {
    if (!header()) return;
    // 关掉"拉伸最后一列"：否则名称列会被挤到最小宽度只剩 "c…"，
    // 而点数这种三四个字符的列反倒吃掉大半面板宽度。
    header()->setStretchLastSection(false);
    header()->setSectionResizeMode(DBTreeModel::ColName, QHeaderView::Stretch);
    header()->setSectionResizeMode(DBTreeModel::ColCount, QHeaderView::Fixed);
    header()->setSectionResizeMode(DBTreeModel::ColEye, QHeaderView::Fixed);
    header()->resizeSection(DBTreeModel::ColCount, 68);  // "160×120" 这类深度图尺寸需要比 3-4 位点数更宽
    header()->resizeSection(DBTreeModel::ColEye, 30);
    m_model->setHeaderData(DBTreeModel::ColEye, Qt::Horizontal, QStringLiteral("显隐"), Qt::ToolTipRole);
}

void DBTreeWidget::afterRebuild() {
    // 重建后恢复当前筛选与选中行（visibilityChanged 也会触发 rebuild，不恢复会让选中丢失）。
    applyFilter();
    if (m_document && !m_document->selectedId().isEmpty()) {
        const QSignalBlocker block(this);
        selectEntity(m_document->selectedId());
    }
}

void DBTreeWidget::setFilter(const QString& text) {
    m_filter = text.trimmed();
    applyFilter();
}

void DBTreeWidget::applyFilter() {
    if (!m_model) return;
    const QString needle = m_filter.trimmed();
    const int groups = m_model->rowCount(QModelIndex());
    for (int g = 0; g < groups; ++g) {
        const QModelIndex group = m_model->index(g, 0);
        const int rows = m_model->rowCount(group);
        int shown = 0;
        for (int r = 0; r < rows; ++r) {
            const QModelIndex idx = m_model->index(r, 0, group);
            const QString name = idx.data(Qt::DisplayRole).toString();
            const bool visible = needle.isEmpty() || name.contains(needle, Qt::CaseInsensitive);
            setRowHidden(r, group, !visible);
            if (visible) ++shown;
        }
        // 分组行：有筛选时只保留含命中项的组；无筛选时始终显示（空组也显示便于看到 场景 (0)）。
        setRowHidden(g, QModelIndex(), !needle.isEmpty() && shown == 0);
        if (!needle.isEmpty() && shown > 0) expand(group);
    }
}

int DBTreeWidget::visibleEntityCount() const {
    int n = 0;
    const int groups = m_model->rowCount(QModelIndex());
    for (int g = 0; g < groups; ++g) {
        const QModelIndex group = m_model->index(g, 0);
        if (isRowHidden(g, QModelIndex())) continue;
        const int rows = m_model->rowCount(group);
        for (int r = 0; r < rows; ++r)
            if (!isRowHidden(r, group)) ++n;
    }
    return n;
}

QStringList DBTreeWidget::visibleEntityNames() const {
    QStringList out;
    const int groups = m_model->rowCount(QModelIndex());
    for (int g = 0; g < groups; ++g) {
        const QModelIndex group = m_model->index(g, 0);
        if (isRowHidden(g, QModelIndex())) continue;
        const int rows = m_model->rowCount(group);
        for (int r = 0; r < rows; ++r) {
            if (isRowHidden(r, group)) continue;
            const QString id = m_model->entityIdForIndex(m_model->index(r, 0, group));
            const SceneEntity* e = m_document->find(id);
            if (e) out << e->name;
        }
    }
    return out;
}

bool DBTreeWidget::toggleVisibility(const QString& id) {
    const SceneEntity* e = m_document ? m_document->find(id) : nullptr;
    if (!e) return false;
    const bool next = !e->visible;
    m_document->setVisible(id, next);
    return next;
}

void DBTreeWidget::selectEntity(const QString& id) {
    if (id.isEmpty()) return;
    const int groups = m_model->rowCount(QModelIndex());
    for (int g = 0; g < groups; ++g) {
        const QModelIndex group = m_model->index(g, 0);
        const int rows = m_model->rowCount(group);
        for (int r = 0; r < rows; ++r) {
            const QModelIndex idx = m_model->index(r, 0, group);
            if (idx.data(Qt::UserRole).toString() == id) {
                setCurrentIndex(idx);
                scrollTo(idx);
                return;
            }
        }
    }
}

void DBTreeWidget::selectionChanged(const QItemSelection& selected,
                                    const QItemSelection& deselected) {
    QTreeView::selectionChanged(selected, deselected);
    const QString id = m_model->entityIdForIndex(currentIndex());
    if (!id.isEmpty()) emit entitySelected(id);
}

void DBTreeWidget::contextMenuEvent(QContextMenuEvent* event) {
    const QString id = m_model->entityIdForIndex(indexAt(event->pos()));
    if (id.isEmpty()) return;
    QMenu menu(this);
    const SceneEntity* e = m_document->find(id);
    QAction* toggle = menu.addAction(e && e->visible ? QStringLiteral("隐藏")
                                                     : QStringLiteral("显示"));
    QAction* remove = menu.addAction(QStringLiteral("从场景移除"));
    QAction* chosen = menu.exec(event->globalPos());
    if (chosen == toggle) {
        toggleVisibility(id);
    } else if (chosen == remove) {
        m_document->remove(id);
    }
}

void DBTreeWidget::startDrag(Qt::DropActions supportedActions) {
    const QString id = m_model->entityIdForIndex(currentIndex());
    if (id.isEmpty()) return;
    auto* mime = new QMimeData;
    mime->setData(mimeType(), id.toUtf8());
    auto* drag = new QDrag(this);
    drag->setMimeData(mime);
    drag->exec(supportedActions);
}

}  // namespace pcdv::app
