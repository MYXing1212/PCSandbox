#include "PropertiesPanel.h"

#include <QFormLayout>
#include <QFont>
#include <QLabel>
#include <QListWidget>
#include <QVBoxLayout>

#include "ThemeTokens.h"

namespace pcdv::app {

PropertiesPanel::PropertiesPanel(SceneDocument* document, QWidget* parent)
    : QWidget(parent), m_document(document) {
    setObjectName(QStringLiteral("propertiesPanel"));
    const ThemeTokens& t = ThemeTokens::instance();
    const int pad = static_cast<int>(t.number(QStringLiteral("space-3")));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(pad, pad, pad, pad);
    auto* title = new QLabel(QStringLiteral("实体属性"), this);
    title->setObjectName(QStringLiteral("sectionTitle"));
    root->addWidget(title);
    auto* form = new QFormLayout;
    form->setContentsMargins(0, pad / 2, 0, 0);
    form->setSpacing(static_cast<int>(t.number(QStringLiteral("space-2"))));
    m_name = addRow(QStringLiteral("名称"), form);
    m_source = addRow(QStringLiteral("来源"), form);
    m_kind = addRow(QStringLiteral("类型"), form);
    m_points = addRow(QStringLiteral("点数"), form);
    root->addLayout(form);
    m_fields = new QListWidget(this);
    m_fields->setObjectName(QStringLiteral("scalarFields"));
    m_fields->setVisible(false);  // 空状态时隐藏空列表框，只保留引导卡片
    root->addWidget(m_fields);
    // 空状态引导：居中的提示框 + 指向左侧的箭头图标，替代原来的一行小字。
    m_hint = new QLabel(this);
    m_hint->setObjectName(QStringLiteral("emptyHintBox"));
    m_hint->setWordWrap(true);
    m_hint->setAlignment(Qt::AlignCenter);
    m_hint->setText(QStringLiteral(
        "<div style='text-align:center;'>"
        "<span style='font-size:26px; color:%1;'>←</span><br/>"
        "<span style='font-size:13px; font-weight:600;'>未选中实体</span><br/>"
        "<span style='font-size:11px; color:%2;'>点击左侧数据树节点<br/>查看点云属性与算法参数</span>"
        "</div>").arg(t.value(QStringLiteral("accent")), t.value(QStringLiteral("meta"))));
    root->addWidget(m_hint, 1, Qt::AlignCenter);
    root->addStretch(2);
}

QLabel* PropertiesPanel::addRow(const QString& label, QFormLayout* form) {
    auto* value = new QLabel(QStringLiteral("—"), this);
    value->setObjectName(QStringLiteral("formValue"));
    value->setWordWrap(true);
    QFont f = value->font();
    f.setFamily(ThemeTokens::instance().value(QStringLiteral("font-mono")));
    f.setPointSizeF(9.0);
    value->setFont(f);
    form->addRow(label, value);
    if (QLabel* nameLabel = qobject_cast<QLabel*>(form->labelForField(value))) {
        nameLabel->setObjectName(QStringLiteral("formLabel"));
    }
    return value;
}

void PropertiesPanel::showEntity(const QString& id) {
    const SceneEntity* e = m_document->find(id);
    m_fields->clear();
    m_hint->setVisible(!e);
    m_fields->setVisible(e && e->cloud && !e->cloud->fields().empty());
    if (!e) {
        m_name->setText(QStringLiteral("—"));
        m_source->setText(QStringLiteral("—"));
        m_kind->setText(QStringLiteral("—"));
        m_points->setText(QStringLiteral("—"));
        return;
    }
    m_name->setText(e->name);
    m_source->setText(e->cloud ? QString::fromStdString(e->cloud->sourcePath())
                               : QStringLiteral("算法结果"));
    m_kind->setText(e->kind == EntityKind::Result
                        ? QStringLiteral("结果 · ") + e->algoId
                        : QStringLiteral("点云"));
    m_points->setText(e->cloud ? QString::number(e->cloud->count()) : QStringLiteral("0"));
    if (e->cloud) {
        for (const auto& f : e->cloud->fields()) {
            m_fields->addItem(QString::fromStdString(f.name()));
        }
    }
}

}  // namespace pcdv::app
