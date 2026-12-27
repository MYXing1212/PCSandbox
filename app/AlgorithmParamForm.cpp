#include "AlgorithmParamForm.h"

#include "ThemeTokens.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLayoutItem>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QVector>

namespace pcdv::app {

AlgorithmParamForm::AlgorithmParamForm(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("algorithmParamForm"));
    const ThemeTokens& t = ThemeTokens::instance();
    const int pad = static_cast<int>(t.number(QStringLiteral("space-3")));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(pad, pad, pad, pad);
    auto* title = new QLabel(QStringLiteral("算法参数"), this);
    title->setObjectName(QStringLiteral("sectionTitle"));
    root->addWidget(title);
    m_form = new QFormLayout;
    m_form->setContentsMargins(0, pad / 2, 0, 0);
    m_form->setSpacing(static_cast<int>(t.number(QStringLiteral("space-2"))));
    root->addLayout(m_form);
    root->addStretch(1);
    clear();
}

void AlgorithmParamForm::clear() {
    // Qt6 QFormLayout 的 addRow(widget) 单参数形式下 rowCount() 与内部 item 索引
    // 不保证 1:1，用 takeAt(0) 返回值判空才是安全清空（rowCount 循环会取到 nullptr 崩溃）。
    while (QLayoutItem* item = m_form->takeAt(0)) {
        if (QWidget* w = item->widget()) delete w;
        delete item;
    }
    m_fields.clear();
    auto* hint = new QLabel(QStringLiteral("选择算法后自动生成参数表单\n在此调整阈值与推理选项"),
                            this);
    hint->setObjectName(QStringLiteral("emptyHint"));
    hint->setWordWrap(true);
    m_form->addRow(QString(), hint);  // 两参数形式保持 row 结构对称
}

bool AlgorithmParamForm::setSchema(const QString& schemaJson) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(schemaJson.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const QJsonArray params = doc.object().value(QStringLiteral("params")).toArray();
    if (params.isEmpty()) return false;

    clear();  // clear() 已清空所有行与字段，勿重复 takeAt（否则 nullptr 解引用）

    // 算法适用域/训练域/口径提示（schema 顶层 notice，UX-01/UX-06）：跨两列展示在参数之上。
    const QString notice = doc.object().value(QStringLiteral("notice")).toString();
    if (!notice.isEmpty()) {
        auto* noticeLabel = new QLabel(notice, this);
        noticeLabel->setObjectName(QStringLiteral("formNotice"));
        noticeLabel->setWordWrap(true);
        noticeLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_form->addRow(noticeLabel);
    }

    for (const QJsonValue& v : params) {
        const QJsonObject spec = v.toObject();
        const QString key = spec.value(QStringLiteral("key")).toString();
        const QString type = spec.value(QStringLiteral("type")).toString();
        if (key.isEmpty()) continue;
        const QString label = spec.value(QStringLiteral("label")).toString(key);
        const QString unit = spec.value(QStringLiteral("unit")).toString();
        QWidget* widget = nullptr;

        if (type == QStringLiteral("bool")) {
            auto* box = new QCheckBox(this);
            box->setChecked(spec.value(QStringLiteral("default")).toBool());
            widget = box;
        } else if (type == QStringLiteral("enum")) {
            auto* box = new QComboBox(this);
            for (const QJsonValue& o : spec.value(QStringLiteral("options")).toArray()) {
                box->addItem(o.toString());
            }
            const QString def = spec.value(QStringLiteral("default")).toString();
            const int idx = box->findText(def);
            if (idx >= 0) box->setCurrentIndex(idx);
            widget = box;
        } else if (type == QStringLiteral("string")) {
            auto* edit = new QLineEdit(this);
            edit->setText(spec.value(QStringLiteral("default")).toString());
            widget = edit;
        } else if (type == QStringLiteral("int")) {
            auto* spin = new QSpinBox(this);
            spin->setRange(static_cast<int>(spec.value(QStringLiteral("min")).toInt(-1000000)),
                           static_cast<int>(spec.value(QStringLiteral("max")).toInt(1000000)));
            spin->setValue(spec.value(QStringLiteral("default")).toInt());
            widget = spin;
        } else {
            auto* spin = new QDoubleSpinBox(this);
            spin->setDecimals(4);
            spin->setMinimum(spec.value(QStringLiteral("min")).toDouble(-1e9));
            spin->setMaximum(spec.value(QStringLiteral("max")).toDouble(1e9));
            spin->setSingleStep(spec.value(QStringLiteral("step")).toDouble(0.1));
            spin->setValue(spec.value(QStringLiteral("default")).toDouble());
            widget = spin;
        }
        widget->setToolTip(spec.value(QStringLiteral("desc")).toString());
        widget->setObjectName(QStringLiteral("param_") + key);  // 供自动化测试/探针按参数键定位控件
        const QString labelText = unit.isEmpty() ? label
                                                 : label + QStringLiteral(" (") + unit +
                                                       QStringLiteral(")");
        m_form->addRow(labelText, widget);
        if (QLabel* formLabel = qobject_cast<QLabel*>(m_form->labelForField(widget))) {
            formLabel->setObjectName(QStringLiteral("formLabel"));
        }
        m_fields.push_back({key, type, widget});
    }
    return true;
}

QJsonObject AlgorithmParamForm::values() const {
    QJsonObject out;
    for (const Field& f : m_fields) {
        if (!f.widget) continue;
        if (f.type == QStringLiteral("bool")) {
            out.insert(f.key, qobject_cast<QCheckBox*>(f.widget)->isChecked());
        } else if (f.type == QStringLiteral("enum")) {
            out.insert(f.key, qobject_cast<QComboBox*>(f.widget)->currentText());
        } else if (f.type == QStringLiteral("string")) {
            out.insert(f.key, qobject_cast<QLineEdit*>(f.widget)->text());
        } else if (f.type == QStringLiteral("int")) {
            out.insert(f.key, qobject_cast<QSpinBox*>(f.widget)->value());
        } else {
            out.insert(f.key, qobject_cast<QDoubleSpinBox*>(f.widget)->value());
        }
    }
    return out;
}

int AlgorithmParamForm::applyValues(const QJsonObject& values) {
    int applied = 0;
    for (const Field& f : m_fields) {
        if (!f.widget || !values.contains(f.key)) continue;
        const QJsonValue v = values.value(f.key);
        if (f.type == QStringLiteral("bool")) {
            qobject_cast<QCheckBox*>(f.widget)->setChecked(v.toBool(v.toDouble() != 0.0));
            ++applied;
        } else if (f.type == QStringLiteral("enum")) {
            auto* box = qobject_cast<QComboBox*>(f.widget);
            const int idx = box->findText(v.toString());
            if (idx >= 0) {
                box->setCurrentIndex(idx);
                ++applied;
            }
        } else if (f.type == QStringLiteral("string")) {
            qobject_cast<QLineEdit*>(f.widget)->setText(v.toString());
            ++applied;
        } else if (f.type == QStringLiteral("int")) {
            qobject_cast<QSpinBox*>(f.widget)->setValue(v.toInt());
            ++applied;
        } else {
            qobject_cast<QDoubleSpinBox*>(f.widget)->setValue(v.toDouble());
            ++applied;
        }
    }
    return applied;
}

}  // namespace pcdv::app
