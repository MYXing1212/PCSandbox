#include "DBTreeModel.h"
#include "ThemeTokens.h"

#include <QFont>

namespace pcdv::app {

DBTreeModel::DBTreeModel(SceneDocument* document, QObject* parent)
    : QStandardItemModel(parent), m_document(document) {
    setHorizontalHeaderLabels({QStringLiteral("名称"), QStringLiteral("点数 / 尺寸")});
    connect(document, &SceneDocument::entityAdded, this, &DBTreeModel::onDocumentChanged);
    connect(document, &SceneDocument::entityRemoved, this, &DBTreeModel::onDocumentChanged);
    connect(document, &SceneDocument::visibilityChanged, this, &DBTreeModel::onDocumentChanged);

    rebuild();
}

void DBTreeModel::rebuild() {
    clear();
    setHorizontalHeaderLabels({QStringLiteral("名称"), QStringLiteral("点数 / 尺寸")});
    const auto makeGroup = [this](const QString& title, const QString& group) {
        auto* item = new QStandardItem(title);
        item->setData(group, Qt::UserRole + 1);
        item->setFlags(item->flags() & ~Qt::ItemIsEditable);
        appendRow(item);
        return item;
    };
    QStandardItem* scene = makeGroup(QStringLiteral("场景"), QStringLiteral("scene"));
    QStandardItem* result = makeGroup(QStringLiteral("结果"), QStringLiteral("result"));

    for (const QString& id : m_document->ids()) {
        const SceneEntity* e = m_document->find(id);
        if (!e) continue;
        QStandardItem* parent = (e->group == QStringLiteral("result")) ? result : scene;
        auto* name = new QStandardItem(e->name);
        name->setData(id, Qt::UserRole);
        name->setFlags(name->flags() & ~Qt::ItemIsEditable);
        const QString icon = e->kind == EntityKind::Result
                                 ? QStringLiteral("list-tree")
                                 : e->kind == EntityKind::DepthImage
                                       ? QStringLiteral("scan")
                                       : QStringLiteral("point-cloud");
        name->setIcon(Icons::get(icon, Icons::size(QStringLiteral("icon-inline")),
                                 QStringLiteral("fg-2")));
        QString countText = QString::number(e->cloud ? e->cloud->count() : 0);
        if (e->kind == EntityKind::DepthImage && e->depth) {
            countText = QStringLiteral("%1×%2").arg(e->depth->width()).arg(e->depth->height());
        }
        auto* count = new QStandardItem(countText);
        QFont mono = count->font();
        mono.setFamily(ThemeTokens::instance().value(QStringLiteral("font-mono")));
        mono.setPointSizeF(9.0);
        count->setFont(mono);
        count->setFlags(count->flags() & ~Qt::ItemIsEditable);
        parent->appendRow({name, count});
    }
    scene->sortChildren(0);
    result->sortChildren(0);
}

QString DBTreeModel::entityIdForIndex(const QModelIndex& index) const {
    if (!index.isValid()) return QString();
    const QStandardItem* item = itemFromIndex(index.siblingAtColumn(0));
    return item ? item->data(Qt::UserRole).toString() : QString();
}

Qt::ItemFlags DBTreeModel::flags(const QModelIndex& index) const {
    Qt::ItemFlags f = QStandardItemModel::flags(index);
    if (entityIdForIndex(index).isEmpty()) f &= ~Qt::ItemIsDragEnabled;
    return f;
}

void DBTreeModel::onDocumentChanged(const QString&) { rebuild(); }

}  // namespace pcdv::app
