#include "FeatureListPanel.h"

#include "Icons.h"
#include "ThemeTokens.h"

#include <QColor>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace pcdv::app {
namespace {

QString fmt2(double v) { return QString::number(v, 'f', 2); }

QString vec3Text(const QJsonArray& a) {
    return QStringLiteral("(%1, %2, %3)")
        .arg(fmt2(a.at(0).toDouble()), fmt2(a.at(1).toDouble()), fmt2(a.at(2).toDouble()));
}

QString typeWord(const QJsonObject& f) {
    QString t = f.value(QStringLiteral("type")).toString();
    if (t == QStringLiteral("plane")) return QStringLiteral("平面");
    if (t == QStringLiteral("cylinder"))
        return f.value(QStringLiteral("hole")).toBool(false) ? QStringLiteral("圆孔")
                                                            : QStringLiteral("圆柱");
    if (t == QStringLiteral("hole")) return QStringLiteral("圆孔");
    if (t == QStringLiteral("sphere")) return QStringLiteral("球面");
    return t;
}

/** 表格「尺寸」列：窄栏只放最关键的 1–2 个尺寸，完整几何进详情/提示。 */
QString compactGeometryOf(const QJsonObject& f) {
    const QString t = f.value(QStringLiteral("type")).toString();
    const double r = f.value(QStringLiteral("radius")).toDouble();
    const double d = f.value(QStringLiteral("diameter")).toDouble();
    const double h = f.value(QStringLiteral("height")).toDouble();
    if (t == QStringLiteral("plane"))
        return QStringLiteral("偏置 %1").arg(fmt2(f.value(QStringLiteral("offset")).toDouble()));
    if (t == QStringLiteral("sphere")) return QStringLiteral("R %1").arg(fmt2(r));
    if (f.value(QStringLiteral("hole")).toBool(false))
        return QStringLiteral("Ø %1 · 深 %2").arg(fmt2(d), fmt2(h));
    return QStringLiteral("R %1 · 高 %2").arg(fmt2(r), fmt2(h));
}

/** 完整几何（mm，坐标系与输入点云一致）；存进 item 数据并用于详情条/提示。 */
QString fullGeometryOf(const QJsonObject& f) {
    const QString t = f.value(QStringLiteral("type")).toString();
    const double r = f.value(QStringLiteral("radius")).toDouble();
    const double d = f.value(QStringLiteral("diameter")).toDouble();
    const double h = f.value(QStringLiteral("height")).toDouble();
    if (t == QStringLiteral("plane")) {
        return QStringLiteral("法向 %1 · 偏置 %2 mm")
            .arg(vec3Text(f.value(QStringLiteral("axis")).toArray()),
                 fmt2(f.value(QStringLiteral("offset")).toDouble()));
    }
    if (t == QStringLiteral("sphere"))
        return QStringLiteral("R %1 mm（Ø%2）").arg(fmt2(r), fmt2(d));
    if (f.value(QStringLiteral("hole")).toBool(false)) {
        return QStringLiteral("Ø%1 mm（R %2）· 深 %3 mm · 轴 %4")
            .arg(fmt2(d), fmt2(r), fmt2(h),
                 vec3Text(f.value(QStringLiteral("axis")).toArray()));
    }
    return QStringLiteral("R %1 mm（Ø%2）· 高 %3 mm · 轴 %4")
        .arg(fmt2(r), fmt2(d), fmt2(h),
             vec3Text(f.value(QStringLiteral("axis")).toArray()));
}

/** 详情条：几何 + 点数 + 残差 RMS/最大 + 置信度 + DL 一致率。 */
QString detailOf(const QJsonObject& f, bool dlUsed) {
    QStringList parts;
    parts << QStringLiteral("%1（%2）")
                 .arg(f.value(QStringLiteral("name")).toString(),
                      fullGeometryOf(f));
    parts << QStringLiteral("点 %1").arg(f.value(QStringLiteral("points")).toInt());
    parts << QStringLiteral("残差 RMS %1 / 最大 %2 mm")
                 .arg(QString::number(f.value(QStringLiteral("rms")).toDouble(), 'f', 3),
                      QString::number(f.value(QStringLiteral("max_residual")).toDouble(), 'f', 3));
    parts << QStringLiteral("置信 %1").arg(fmt2(f.value(QStringLiteral("confidence")).toDouble()));
    if (dlUsed) {
        parts << QStringLiteral("DL 一致 %1%")
                     .arg(qRound(f.value(QStringLiteral("dl_support")).toDouble() * 100.0));
    }
    return parts.join(QStringLiteral(" · "));
}

double metricByKey(const QJsonObject& metrics, const QString& key, bool* found = nullptr) {
    for (const auto& v : metrics.value(QStringLiteral("metrics")).toArray()) {
        const QJsonObject mo = v.toObject();
        if (mo.value(QStringLiteral("key")).toString() == key) {
            if (found) *found = true;
            return mo.value(QStringLiteral("value")).toDouble();
        }
    }
    if (found) *found = false;
    return 0.0;
}

}  // namespace

FeatureListPanel::FeatureListPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("featureListPanel"));
    setMinimumWidth(0);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    const ThemeTokens& t = ThemeTokens::instance();

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 5, 8, 5);
    root->setSpacing(3);

    auto* head = new QHBoxLayout;
    head->setSpacing(6);
    m_summary = new QLabel(QStringLiteral("尚无特征抽取结果"), this);
    m_summary->setObjectName(QStringLiteral("featureSummary"));
    m_summary->setWordWrap(true);
    m_summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_summary->setStyleSheet(QStringLiteral("color:%1;").arg(t.value(QStringLiteral("fg-2"))));
    head->addWidget(m_summary, 1);

    m_clearBtn = new QPushButton(QStringLiteral("清除高亮"), this);
    m_clearBtn->setObjectName(QStringLiteral("featureClearHighlight"));
    m_clearBtn->setIcon(Icons::get(QStringLiteral("octagon-x"), 16));
    m_clearBtn->setEnabled(false);
    m_clearBtn->setToolTip(QStringLiteral("取消视口中的特征高亮，恢复全部点等亮显示"));
    head->addWidget(m_clearBtn, 0, Qt::AlignTop);
    root->addLayout(head);

    m_emptyDefault = QStringLiteral(
        "尚无特征抽取结果 —\n在「点云测量」页签点击「特征抽取」(measure.feature-extract) 或「逆向建模」"
        "(measure.reverse-model)，此处显示平面/圆柱/圆孔/球面实例。");
    m_empty = new QLabel(m_emptyDefault, this);
    m_empty->setObjectName(QStringLiteral("featureEmptyHint"));
    m_empty->setWordWrap(true);
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setStyleSheet(
        QStringLiteral("color:%1;padding:12px;").arg(t.value(QStringLiteral("muted"))));
    root->addWidget(m_empty, 1);

    m_table = new QTreeWidget(this);
    m_table->setObjectName(QStringLiteral("featureTable"));
    m_table->setColumnCount(4);
    m_table->setHeaderLabels({QStringLiteral("特征"), QStringLiteral("尺寸"), QStringLiteral("点"),
                              QStringLiteral("置信")});
    m_table->setRootIsDecorated(false);
    m_table->setAlternatingRowColors(true);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setUniformRowHeights(true);
    m_table->setTextElideMode(Qt::ElideRight);
    m_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_table->setMinimumWidth(0);
    m_table->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    m_table->setVisible(false);
    QHeaderView* hh = m_table->header();
    hh->setStretchLastSection(false);
    hh->setMinimumSectionSize(28);
    hh->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    hh->setSectionResizeMode(1, QHeaderView::Stretch);
    hh->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    hh->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    root->addWidget(m_table, 1);

    // 详情条：选中行的完整几何/残差/DL；未选中时显示交互提示。
    m_detail = new QLabel(
        QStringLiteral("选中行 → 视口高亮该特征（其余点压暗）；「清除高亮」恢复"), this);
    m_detail->setObjectName(QStringLiteral("featureDetail"));
    m_detail->setWordWrap(true);
    m_detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_detail->setStyleSheet(QStringLiteral("color:%1;").arg(t.value(QStringLiteral("muted"))));
    root->addWidget(m_detail);

    connect(m_table, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem* cur, QTreeWidgetItem*) { applySelection(cur); });
    connect(m_clearBtn, &QPushButton::clicked, this, [this]() { selectRow(-1); });
}

bool FeatureListPanel::setResult(const QString& entityId, const QJsonObject& metrics) {
    const QJsonObject data = metrics.value(QStringLiteral("data")).toObject();
    const QJsonArray feats = data.value(QStringLiteral("features")).toArray();
    if (feats.isEmpty()) return false;

    const ThemeTokens& t = ThemeTokens::instance();
    const bool dlUsed = data.value(QStringLiteral("dl_used")).toBool(false);
    int planes = 0, cylinders = 0, holes = 0, spheres = 0;
    const int dlCompleted = data.value(QStringLiteral("dl_completed_points")).toInt();

    {
        const QSignalBlocker block(m_table);
        m_table->clear();
        for (const auto& v : feats) {
            const QJsonObject f = v.toObject();
            const QString tw = typeWord(f);
            if (tw == QStringLiteral("平面")) ++planes;
            else if (tw == QStringLiteral("圆孔")) ++holes;
            else if (tw == QStringLiteral("圆柱")) ++cylinders;
            else if (tw == QStringLiteral("球面")) ++spheres;

            auto* it = new QTreeWidgetItem(m_table);
            const int id = f.value(QStringLiteral("id")).toInt();
            it->setText(0, QStringLiteral("%1 #%2").arg(tw).arg(id));
            it->setText(1, compactGeometryOf(f));
            it->setText(2, QString::number(f.value(QStringLiteral("points")).toInt()));
            const double conf = f.value(QStringLiteral("confidence")).toDouble();
            it->setText(3, fmt2(conf));
            it->setData(0, Qt::UserRole, f.value(QStringLiteral("label")).toInt());
            it->setData(0, Qt::UserRole + 1, fullGeometryOf(f));
            it->setData(0, Qt::UserRole + 2, detailOf(f, dlUsed));
            const QString tip = QStringLiteral("%1\n%2").arg(
                f.value(QStringLiteral("name")).toString(), detailOf(f, dlUsed));
            for (int c = 0; c < 4; ++c) it->setToolTip(c, tip);
            it->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
            it->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
            // 低置信特征用警示色只染数值：提醒先人工复核再用于逆向建模。
            if (conf < 0.5) it->setForeground(3, QColor(t.value(QStringLiteral("warn"))));
        }
    }
    m_entityId = entityId;
    m_selectedLabel = 0;
    m_clearBtn->setEnabled(false);
    m_detail->setText(QStringLiteral("共 %1 个特征 — 选中行 → 视口高亮该特征（其余点压暗）；「清除高亮」恢复")
                          .arg(feats.size()));

    // ---- 摘要：特征构成 + 归属/置信/残差 + DL 状态 + STEP 拓扑 + 耗时 ----
    QStringList dist;
    if (planes > 0) dist << QStringLiteral("平面 %1").arg(planes);
    if (cylinders > 0) dist << QStringLiteral("圆柱 %1").arg(cylinders);
    if (holes > 0) dist << QStringLiteral("圆孔 %1").arg(holes);
    if (spheres > 0) dist << QStringLiteral("球面 %1").arg(spheres);
    QStringList parts;
    parts << QStringLiteral("特征 %1（%2）").arg(feats.size()).arg(dist.join(QStringLiteral(" · ")));
    bool hasCov = false, hasConf = false, hasRms = false, hasMs = false;
    const double cov = metricByKey(metrics, QStringLiteral("coverage"), &hasCov);
    const double meanConf = metricByKey(metrics, QStringLiteral("mean_confidence"), &hasConf);
    const double rootRms = metricByKey(metrics, QStringLiteral("root_rms"), &hasRms);
    const double elapsedMs = metricByKey(metrics, QStringLiteral("elapsed_ms"), &hasMs);
    if (hasCov) parts << QStringLiteral("归属 %1%").arg(cov * 100.0, 0, 'f', 1);
    if (hasConf) parts << QStringLiteral("均置信 %1").arg(meanConf, 0, 'f', 2);
    if (hasRms) parts << QStringLiteral("根残差 %1 mm").arg(rootRms, 0, 'f', 3);
    const QJsonObject dev = metrics.value(QStringLiteral("device")).toObject();
    const QString source = data.value(QStringLiteral("source")).toString(
        dlUsed ? QString() : QStringLiteral("classic"));
    if (dlUsed) {
        parts << QStringLiteral("DL %1（%2/%3）")
                     .arg(source.isEmpty() ? QStringLiteral("classic+dl") : source,
                          dev.value(QStringLiteral("backend")).toString(QStringLiteral("ort")),
                          dev.value(QStringLiteral("device")).toString(QStringLiteral("cpu")));
        if (dlCompleted > 0) parts << QStringLiteral("边界补全 %1 点").arg(dlCompleted);
    } else {
        parts << QStringLiteral("纯经典（未启用 DL）");
    }
    if (data.value(QStringLiteral("step_written")).toBool(false)) {
        const qint64 bytes = static_cast<qint64>(data.value(QStringLiteral("step_bytes")).toDouble());
        parts << QStringLiteral("STEP %1 KB · 面%2 边%3 壳%4 体%5%6")
                     .arg(QString::number(static_cast<double>(bytes) / 1024.0, 'f', 1))
                     .arg(data.value(QStringLiteral("faces")).toInt())
                     .arg(data.value(QStringLiteral("edges")).toInt())
                     .arg(data.value(QStringLiteral("shells")).toInt())
                     .arg(data.value(QStringLiteral("solids")).toInt())
                     .arg(data.value(QStringLiteral("closed")).toBool(false)
                              ? QStringLiteral(" 闭合")
                              : QString());
        if (!data.value(QStringLiteral("occt")).toString().isEmpty())
            parts << QStringLiteral("OCCT %1").arg(data.value(QStringLiteral("occt")).toString());
    }
    if (hasMs) parts << QStringLiteral("%1 s").arg(elapsedMs / 1000.0, 0, 'f', 2);

    m_summaryText = parts.join(QStringLiteral(" · "));
    m_summary->setText(m_summaryText);
    m_empty->setVisible(false);
    m_table->setVisible(true);
    return true;
}

void FeatureListPanel::clear(const QString& reason) {
    {
        const QSignalBlocker block(m_table);
        m_table->clear();
    }
    m_entityId.clear();
    m_selectedLabel = 0;
    m_summaryText.clear();
    m_summary->setText(QStringLiteral("尚无特征抽取结果"));
    m_empty->setText(reason.isEmpty() ? m_emptyDefault : reason);
    m_empty->setVisible(true);
    m_table->setVisible(false);
    m_clearBtn->setEnabled(false);
    m_detail->setText(QStringLiteral("选中行 → 视口高亮该特征（其余点压暗）；「清除高亮」恢复"));
}

int FeatureListPanel::rowCount() const {
    return m_table ? m_table->topLevelItemCount() : 0;
}

int FeatureListPanel::columnCount() const {
    return m_table ? m_table->columnCount() : 0;
}

QString FeatureListPanel::emptyText() const {
    return m_empty ? m_empty->text() : QString();
}

QString FeatureListPanel::detailText() const {
    return m_detail ? m_detail->text() : QString();
}

QString FeatureListPanel::typeText(int row) const {
    const QTreeWidgetItem* it = m_table ? m_table->topLevelItem(row) : nullptr;
    if (!it) return QString();
    const QString first = it->text(0);  // "平面 #1" → "平面"
    return first.section(QLatin1Char(' '), 0, 0);
}

QString FeatureListPanel::geometryText(int row) const {
    const QTreeWidgetItem* it = m_table ? m_table->topLevelItem(row) : nullptr;
    return it ? it->data(0, Qt::UserRole + 1).toString() : QString();
}

int FeatureListPanel::labelAt(int row) const {
    const QTreeWidgetItem* it = m_table ? m_table->topLevelItem(row) : nullptr;
    return it ? it->data(0, Qt::UserRole).toInt() : 0;
}

void FeatureListPanel::applySelection(QTreeWidgetItem* item) {
    if (!item) {
        const bool was = m_selectedLabel != 0;
        m_selectedLabel = 0;
        m_clearBtn->setEnabled(false);
        m_detail->setText(QStringLiteral("选中行 → 视口高亮该特征（其余点压暗）；「清除高亮」恢复"));
        if (was) emit highlightCleared();
        return;
    }
    const int label = item->data(0, Qt::UserRole).toInt();
    m_selectedLabel = label;
    m_clearBtn->setEnabled(true);
    m_detail->setText(item->data(0, Qt::UserRole + 2).toString());
    if (label > 0) emit featureSelected(label, m_entityId);
}

void FeatureListPanel::selectRow(int row) {
    if (!m_table) return;
    if (row < 0 || row >= m_table->topLevelItemCount()) {
        const QSignalBlocker block(m_table);
        m_table->setCurrentItem(nullptr);
        m_table->clearSelection();
        applySelection(nullptr);
        return;
    }
    {
        const QSignalBlocker block(m_table);
        m_table->setCurrentItem(m_table->topLevelItem(row));
    }
    applySelection(m_table->topLevelItem(row));
}

}  // namespace pcdv::app
