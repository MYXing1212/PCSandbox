#include "DBTreeModel.h"
#include "ThemeTokens.h"

#include <QFont>

namespace pcdv::app {

namespace {

QString fmtPoints(quint64 n) {
    QString s = QString::number(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(i, QLatin1Char(','));
    return s;
}

}  // namespace

DBTreeModel::DBTreeModel(SceneDocument* document, QObject* parent)
    : QStandardItemModel(parent), m_document(document) {
    setHorizontalHeaderLabels({QStringLiteral("名称"), QStringLiteral("点数"),
                               QStringLiteral("显")});
    setHeaderData(ColCount, Qt::Horizontal, QStringLiteral("点数 / 尺寸"), Qt::ToolTipRole);
    connect(document, &SceneDocument::entityAdded, this, &DBTreeModel::onDocumentChanged);
    connect(document, &SceneDocument::entityRemoved, this, &DBTreeModel::onDocumentChanged);
    connect(document, &SceneDocument::visibilityChanged, this, &DBTreeModel::onDocumentChanged);

    rebuild();
}

void DBTreeModel::rebuild() {
    clear();
    setHorizontalHeaderLabels({QStringLiteral("名称"), QStringLiteral("点数"),
                               QStringLiteral("显")});
    setHeaderData(ColCount, Qt::Horizontal, QStringLiteral("点数 / 尺寸"), Qt::ToolTipRole);
    const ThemeTokens& t = ThemeTokens::instance();
    const int iconSmall = Icons::size(QStringLiteral("icon-inline"));

    // 先收集两类实体，再建带计数的分组行（避免空分组无计数或计数错位）。
    QVector<const SceneEntity*> scenes, results;
    for (const QString& id : m_document->ids()) {
        const SceneEntity* e = m_document->find(id);
        if (!e) continue;
        if (e->group == QStringLiteral("result")) results.append(e);
        else scenes.append(e);
    }
    const auto makeGroup = [this, &t](const QString& title, int count, const QString& group) {
        auto* item = new QStandardItem(QStringLiteral("%1 (%2)").arg(title).arg(count));
        item->setData(group, Qt::UserRole + 1);
        item->setFlags(item->flags() & ~Qt::ItemIsEditable);
        item->setData(QColor(t.value(QStringLiteral("fg-2"))), Qt::ForegroundRole);
        appendRow(item);
        return item;
    };
    QStandardItem* scene =
        makeGroup(QStringLiteral("场景"), static_cast<int>(scenes.size()), QStringLiteral("scene"));
    QStandardItem* result =
        makeGroup(QStringLiteral("结果"), static_cast<int>(results.size()), QStringLiteral("result"));

    const auto addEntity = [&](const SceneEntity* e, QStandardItem* parent) {
        auto* name = new QStandardItem(e->name);
        name->setData(e->id, Qt::UserRole);
        name->setFlags(name->flags() & ~Qt::ItemIsEditable);
        const QString icon = e->kind == EntityKind::Result
                                 ? QStringLiteral("list-tree")
                                 : e->kind == EntityKind::DepthImage
                                       ? QStringLiteral("scan")
                                       : QStringLiteral("point-cloud");
        name->setIcon(Icons::get(icon, iconSmall,
                                 e->kind == EntityKind::Result ? QStringLiteral("accent")
                                                               : QStringLiteral("fg-2")));
        QString tip = e->name;
        if (e->kind == EntityKind::Result) {
            tip = QStringLiteral("%1\n结果 · %2").arg(e->name, e->algoId);
        } else if (e->kind == EntityKind::DepthImage) {
            tip = QStringLiteral("%1\n深度图").arg(e->name);
        } else {
            tip = QStringLiteral("%1\n点云").arg(e->name);
        }
        if (e->cloud && !e->cloud->sourcePath().empty())
            tip += QStringLiteral(" · %1").arg(QString::fromStdString(e->cloud->sourcePath()));
        name->setToolTip(tip);

        QString countText = fmtPoints(e->cloud ? e->cloud->count() : 0);
        if (e->kind == EntityKind::DepthImage && e->depth) {
            countText = QStringLiteral("%1×%2").arg(e->depth->width()).arg(e->depth->height());
        }
        auto* count = new QStandardItem(countText);
        QFont mono = count->font();
        mono.setFamily(t.value(QStringLiteral("font-mono")));
        mono.setPointSizeF(9.0);
        count->setFont(mono);
        count->setFlags(count->flags() & ~Qt::ItemIsEditable);
        count->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        count->setToolTip(e->kind == EntityKind::DepthImage ? QStringLiteral("深度图分辨率（宽×高）")
                                                            : QStringLiteral("点数"));

        // 显隐列：eye / eye-off（点击由 DBTreeWidget 处理）；分组行留空。
        auto* eye = new QStandardItem();
        eye->setEditable(false);
        eye->setFont(count->font());
        eye->setIcon(Icons::get(e->visible ? QStringLiteral("eye") : QStringLiteral("eye-off"),
                                iconSmall,
                                e->visible ? QStringLiteral("fg-2") : QStringLiteral("meta")));
        eye->setToolTip(e->visible ? QStringLiteral("可见（点击隐藏）") : QStringLiteral("已隐藏（点击显示）"));
        eye->setFlags(Qt::ItemIsEnabled);
        parent->appendRow({name, count, eye});
        parent->child(parent->rowCount() - 1, ColEye)
            ->setData(e->visible, Qt::UserRole + 7);
    };
    for (const SceneEntity* e : scenes) addEntity(e, scene);
    for (const SceneEntity* e : results) addEntity(e, result);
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
    if (index.isValid() && index.column() == ColEye && !entityIdForIndex(index).isEmpty()) {
        // 显隐列不参与拖拽/多选，仅点击切换。
        f &= ~Qt::ItemIsSelectable;
    }
    if (entityIdForIndex(index).isEmpty()) f &= ~Qt::ItemIsDragEnabled;
    return f;
}

void DBTreeModel::onDocumentChanged(const QString&) { rebuild(); }

}  // namespace pcdv::app
