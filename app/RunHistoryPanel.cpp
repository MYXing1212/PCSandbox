#include "RunHistoryPanel.h"

#include "Icons.h"
#include "ThemeTokens.h"

#include "../common/Telemetry.h"

#include <QColor>
#include <QComboBox>
#include <QCryptographicHash>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalBlocker>
#include <QLabel>
#include <QPushButton>
#include <QSet>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace pcdv::app {

namespace {

const QStringList& columnTitles() {
    static const QStringList k{QStringLiteral("时间"), QStringLiteral("算法"), QStringLiteral("后端"),
                               QStringLiteral("输入"), QStringLiteral("状态"), QStringLiteral("结论"),
                               QStringLiteral("主指标")};
    return k;
}
const QStringList& columnIds() {
    static const QStringList k{QStringLiteral("col_time"), QStringLiteral("col_algo"),
                               QStringLiteral("col_backend"), QStringLiteral("col_input"),
                               QStringLiteral("col_status"), QStringLiteral("col_verdict"),
                               QStringLiteral("col_metric")};
    return k;
}

class SortableItem : public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool operator<(const QTreeWidgetItem& other) const override {
        const int col = treeWidget() ? treeWidget()->sortColumn() : 0;
        const QVariant a = data(col, Qt::UserRole + 1);
        const QVariant b = other.data(col, Qt::UserRole + 1);
        if (a.isValid() && b.isValid()) return a.toDouble() < b.toDouble();
        return QString::compare(text(col), other.text(col)) < 0;
    }
};

QString statusWord(const QString& status) {
    if (status == QStringLiteral("succeeded")) return QStringLiteral("已完成");
    if (status == QStringLiteral("failed")) return QStringLiteral("已失败");
    if (status == QStringLiteral("aborted")) return QStringLiteral("已中止");
    return status;
}

QString verdictWordOf(const RunRecord& r) {
    if (r.status != QStringLiteral("succeeded")) return QStringLiteral("—");
    const QString v = r.verdict.value(QStringLiteral("result")).toString();
    if (v == QStringLiteral("pass")) return QStringLiteral("合格");
    if (v == QStringLiteral("fail")) return QStringLiteral("不合格");
    if (v == QStringLiteral("unknown")) return QStringLiteral("已出结果");
    return QStringLiteral("—");
}

QString pickMainMetric(const RunRecord& r) {
    static const QStringList kPref{QStringLiteral("f1"), QStringLiteral("precision"),
                                   QStringLiteral("chamfer"), QStringLiteral("rmse"),
                                   QStringLiteral("aabb_x_dev"), QStringLiteral("point_ratio")};
    for (const QString& k : kPref) {
        if (r.metricsFlat.contains(k) && r.metricsFlat.value(k).isDouble())
            return QStringLiteral("%1=%2").arg(k).arg(r.metricsFlat.value(k).toDouble(), 0, 'g', 4);
    }
    for (auto it = r.metricsFlat.begin(); it != r.metricsFlat.end(); ++it) {
        if (it.value().isDouble() && !it.key().endsWith(QStringLiteral("_ms")))
            return QStringLiteral("%1=%2").arg(it.key()).arg(it.value().toDouble(), 0, 'g', 4);
    }
    return QStringLiteral("—");
}

QString compactJson(const QJsonObject& o) {
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

}  // namespace

RunHistoryPanel::RunHistoryPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("runHistoryPanel"));
    const ThemeTokens& t = ThemeTokens::instance();

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 6, 8, 6);
    root->setSpacing(6);

    // ---- 工具栏：筛选 + 对比 ----
    auto* bar = new QHBoxLayout;
    bar->setSpacing(8);
    auto* algoLabel = new QLabel(QStringLiteral("算法"), this);
    algoLabel->setStyleSheet(QStringLiteral("color:%1;").arg(t.value(QStringLiteral("muted"))));
    m_algoFilter = new QComboBox(this);
    m_algoFilter->setObjectName(QStringLiteral("runFilterAlgo"));
    m_algoFilter->setMinimumWidth(170);
    m_algoFilter->addItem(QStringLiteral("全部算法"), QString());
    bar->addWidget(algoLabel);
    bar->addWidget(m_algoFilter);

    auto* backendLabel = new QLabel(QStringLiteral("后端"), this);
    backendLabel->setStyleSheet(QStringLiteral("color:%1;").arg(t.value(QStringLiteral("muted"))));
    m_backendFilter = new QComboBox(this);
    m_backendFilter->setObjectName(QStringLiteral("runFilterBackend"));
    m_backendFilter->setMinimumWidth(110);
    m_backendFilter->addItem(QStringLiteral("全部后端"), QString());
    bar->addWidget(backendLabel);
    bar->addWidget(m_backendFilter);

    auto* verdictLabel = new QLabel(QStringLiteral("结论"), this);
    verdictLabel->setStyleSheet(QStringLiteral("color:%1;").arg(t.value(QStringLiteral("muted"))));
    m_verdictFilter = new QComboBox(this);
    m_verdictFilter->setObjectName(QStringLiteral("runFilterVerdict"));
    m_verdictFilter->setMinimumWidth(104);
    m_verdictFilter->addItem(QStringLiteral("全部结论"), QString());
    m_verdictFilter->addItem(QStringLiteral("合格"), QStringLiteral("pass"));
    m_verdictFilter->addItem(QStringLiteral("不合格"), QStringLiteral("fail"));
    m_verdictFilter->addItem(QStringLiteral("已出结果"), QStringLiteral("unknown"));
    m_verdictFilter->addItem(QStringLiteral("失败 / 中止"), QStringLiteral("failed"));
    bar->addWidget(verdictLabel);
    bar->addWidget(m_verdictFilter);
    bar->addStretch(1);

    // 计数摘要：共 N 条 · 合格 a · 不合格 b · 已出结果 c（工业表头一眼看清当前分布）。
    m_counts = new QLabel(this);
    m_counts->setObjectName(QStringLiteral("runCountsLabel"));
    m_counts->setStyleSheet(QStringLiteral("color:%1; font-size:%2;")
                                .arg(t.value(QStringLiteral("fg-2")), t.value(QStringLiteral("text-xs"))));
    bar->addWidget(m_counts);

    m_compareBtn = new QPushButton(QStringLiteral("对比所选"), this);
    m_compareBtn->setObjectName(QStringLiteral("runCompareButton"));
    m_compareBtn->setIcon(Icons::get(QStringLiteral("chart-no-axes-combined"), 16));
    m_compareBtn->setEnabled(false);
    bar->addWidget(m_compareBtn);
    auto* refreshBtn = new QPushButton(QStringLiteral("刷新"), this);
    refreshBtn->setObjectName(QStringLiteral("runRefreshButton"));
    bar->addWidget(refreshBtn);
    root->addLayout(bar);

    // ---- 空状态 / 表格 ----
    m_emptyHint = new QLabel(
        QStringLiteral("尚无运行记录 — 在任一算法页签执行一次推理，或运行 pcdv_cli run --algo <id> --input <path> 后点击刷新。"),
        this);
    m_emptyHint->setObjectName(QStringLiteral("runEmptyHint"));
    m_emptyHint->setWordWrap(true);
    m_emptyHint->setAlignment(Qt::AlignCenter);
    m_emptyHint->setStyleSheet(QStringLiteral("color:%1;padding:24px;").arg(t.value(QStringLiteral("muted"))));
    root->addWidget(m_emptyHint, 1);

    m_table = new QTreeWidget(this);
    m_table->setObjectName(QStringLiteral("runTable"));
    m_table->setColumnCount(static_cast<int>(columnTitles().size()));
    m_table->setHeaderLabels(columnTitles());
    m_table->setRootIsDecorated(false);
    m_table->setAlternatingRowColors(true);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSortingEnabled(true);
    m_table->header()->setStretchLastSection(true);
    for (int c = 0; c < static_cast<int>(columnTitles().size()); ++c)
        m_table->headerItem()->setData(c, Qt::UserRole, columnIds().at(c));
    m_comparePanel = new QFrame(this);
    m_comparePanel->setObjectName(QStringLiteral("comparePanel"));
    m_comparePanel->setStyleSheet(QStringLiteral(
        "QFrame#comparePanel{background:%1;border:1px solid %2;border-radius:6px;}")
        .arg(t.value(QStringLiteral("surface-warm")), t.value(QStringLiteral("border"))));
    auto* cv = new QVBoxLayout(m_comparePanel);
    cv->setContentsMargins(10, 8, 10, 8);
    cv->setSpacing(4);
    auto* head = new QHBoxLayout;
    m_badge = new QLabel(QStringLiteral("未对比"), m_comparePanel);
    m_badge->setObjectName(QStringLiteral("compareBadge"));
    m_badge->setStyleSheet(QStringLiteral("color:%1;font-weight:650;").arg(t.value(QStringLiteral("muted"))));
    m_summary = new QLabel(m_comparePanel);
    m_summary->setObjectName(QStringLiteral("runSummary"));
    m_summary->setStyleSheet(QStringLiteral("color:%1;").arg(t.value(QStringLiteral("fg-2"))));
    head->addWidget(m_badge);
    head->addWidget(m_summary, 1);
    cv->addLayout(head);
    m_identityA = new QLabel(m_comparePanel);
    m_identityA->setObjectName(QStringLiteral("compareIdentityA"));
    m_identityA->setStyleSheet(QStringLiteral("color:%1;font-family:Consolas,monospace;").arg(t.value(QStringLiteral("fg"))));
    m_identityB = new QLabel(m_comparePanel);
    m_identityB->setObjectName(QStringLiteral("compareIdentityB"));
    m_identityB->setStyleSheet(QStringLiteral("color:%1;font-family:Consolas,monospace;").arg(t.value(QStringLiteral("fg"))));
    cv->addWidget(m_identityA);
    cv->addWidget(m_identityB);
    m_warn = new QLabel(m_comparePanel);
    m_warn->setObjectName(QStringLiteral("compareWarn"));
    m_warn->setWordWrap(true);
    m_warn->setStyleSheet(QStringLiteral("color:%1;").arg(t.value(QStringLiteral("warn"))));
    cv->addWidget(m_warn);
    m_deltaTable = new QTreeWidget(m_comparePanel);
    m_deltaTable->setObjectName(QStringLiteral("compareDeltaTable"));
    m_deltaTable->setColumnCount(4);
    m_deltaTable->setHeaderLabels({QStringLiteral("指标"), QStringLiteral("A"), QStringLiteral("B"),
                                   QStringLiteral("Δ")});
    m_deltaTable->setRootIsDecorated(false);
    m_deltaTable->setMaximumHeight(200);
    m_deltaTable->header()->setStretchLastSection(true);
    cv->addWidget(m_deltaTable);
    m_comparePanel->setVisible(false);
    m_comparePanel->setMinimumWidth(360);
    // 运行列表与对比区左右并排：对比展开时列表仍保留完整高度（不再被压到只剩 1 行）。
    auto* contentRow = new QHBoxLayout;
    contentRow->setSpacing(8);
    contentRow->addWidget(m_table, 3);
    contentRow->addWidget(m_comparePanel, 2);
    root->addLayout(contentRow, 1);

    connect(m_algoFilter, &QComboBox::currentIndexChanged, this, [this](int) { applyFilters(); });
    connect(m_backendFilter, &QComboBox::currentIndexChanged, this, [this](int) { applyFilters(); });
    connect(m_verdictFilter, &QComboBox::currentIndexChanged, this, [this](int) { applyFilters(); });
    connect(refreshBtn, &QPushButton::clicked, this, &RunHistoryPanel::refresh);
    connect(m_compareBtn, &QPushButton::clicked, this, &RunHistoryPanel::onCompareClicked);
    connect(m_table, &QTreeWidget::itemSelectionChanged, this, &RunHistoryPanel::updateCompareButton);
}

void RunHistoryPanel::refresh() {
    m_all = RunStore::listRuns(200);
    // 重建筛选项（保留当前选择）
    const QString curAlgo = m_algoFilter->currentData().toString();
    const QString curBackend = m_backendFilter->currentData().toString();
    QSet<QString> algos, backends;
    for (const RunRecord& r : m_all) {
        if (!r.algoId.isEmpty()) algos.insert(r.algoId);
        if (!r.backend.isEmpty()) backends.insert(r.backend);
    }
    QStringList algoList = algos.values();
    algoList.sort();
    QStringList backendList = backends.values();
    backendList.sort();
    {
        QSignalBlocker block(m_algoFilter);
        m_algoFilter->clear();
        m_algoFilter->addItem(QStringLiteral("全部算法"), QString());
        for (const QString& a : algoList) m_algoFilter->addItem(a, a);
        const int idx = m_algoFilter->findData(curAlgo);
        m_algoFilter->setCurrentIndex(idx >= 0 ? idx : 0);
    }
    {
        QSignalBlocker block(m_backendFilter);
        m_backendFilter->clear();
        m_backendFilter->addItem(QStringLiteral("全部后端"), QString());
        for (const QString& b : backendList) m_backendFilter->addItem(b, b);
        const int idx = m_backendFilter->findData(curBackend);
        m_backendFilter->setCurrentIndex(idx >= 0 ? idx : 0);
    }
    applyFilters();
    pcdv::Telemetry::event("history_opened", "ui",
                           QStringLiteral("{\"runs\":%1}").arg(m_all.size()).toStdString());
}

void RunHistoryPanel::applyFilters() {
    const ThemeTokens& t = ThemeTokens::instance();
    const QString algo = m_algoFilter->currentData().toString();
    const QString backend = m_backendFilter->currentData().toString();
    const QString verdictKey = m_verdictFilter ? m_verdictFilter->currentData().toString() : QString();
    m_filtered.clear();
    for (const RunRecord& r : m_all) {
        if (!algo.isEmpty() && r.algoId != algo) continue;
        if (!backend.isEmpty() && r.backend != backend) continue;
        if (!verdictKey.isEmpty()) {
            if (verdictKey == QStringLiteral("failed")) {
                if (r.status == QStringLiteral("succeeded")) continue;
            } else {
                const QString vr = r.verdict.value(QStringLiteral("result")).toString();
                if (vr != verdictKey) continue;
            }
        }
        m_filtered.append(r);
    }

    m_table->setSortingEnabled(false);
    m_table->clear();
    int nPass = 0, nFail = 0, nUnknown = 0, nFailed = 0;
    const QColor cPass(t.value(QStringLiteral("success")));
    const QColor cFail(t.value(QStringLiteral("danger")));
    const QColor cWarn(t.value(QStringLiteral("warn")));
    const QColor cMeta(t.value(QStringLiteral("muted")));
    const QColor cFg2(t.value(QStringLiteral("fg-2")));
    for (const RunRecord& r : m_filtered) {
        auto* it = new SortableItem;
        QString timeText = r.createdAt;
        timeText.replace(QLatin1Char('T'), QLatin1Char(' '));
        it->setText(0, timeText);
        it->setText(1, r.algoId);
        it->setText(2, r.backend);
        it->setText(3, r.inputs.isEmpty() ? QString() : r.inputs.first().name);
        it->setText(4, statusWord(r.status));
        it->setText(5, verdictWordOf(r));
        it->setText(6, pickMainMetric(r));
        // 语义着色只落在文字上（不铺底色）：合格成功绿 / 不合格失败红 / 未判定次要色。
        const QString vr = r.verdict.value(QStringLiteral("result")).toString();
        if (r.status != QStringLiteral("succeeded")) {
            ++nFailed;
            it->setForeground(4, r.status == QStringLiteral("aborted") ? cWarn : cFail);
            it->setForeground(5, cMeta);
        } else {
            if (vr == QStringLiteral("pass")) {
                ++nPass;
                it->setForeground(5, cPass);
            } else if (vr == QStringLiteral("fail")) {
                ++nFail;
                it->setForeground(5, cFail);
            } else {
                ++nUnknown;
                it->setForeground(5, cFg2);
            }
            it->setForeground(4, cFg2);
        }
        it->setData(0, Qt::UserRole, r.runId);
        it->setToolTip(0, QStringLiteral("run_id: %1\nsession_id: %2\n预设: %3")
                             .arg(r.runId, r.sessionId,
                                  r.paramsPreset.isEmpty() ? QStringLiteral("(默认)") : r.paramsPreset));
        if (r.metricsFlat.contains(QStringLiteral("f1")) && r.metricsFlat.value(QStringLiteral("f1")).isDouble())
            it->setData(6, Qt::UserRole + 1, r.metricsFlat.value(QStringLiteral("f1")).toDouble());
        m_table->addTopLevelItem(it);
    }
    m_table->setSortingEnabled(true);
    m_table->sortByColumn(0, Qt::DescendingOrder);

    const bool empty = m_filtered.isEmpty();
    if (m_counts) {
        m_counts->setText(QStringLiteral("共 %1 条 · 合格 %2 · 不合格 %3 · 已出结果 %4")
                              .arg(m_filtered.size())
                              .arg(nPass)
                              .arg(nFail)
                              .arg(nUnknown));
        m_counts->setToolTip(QStringLiteral("当前筛选：全部 %1 条（其中失败/中止 %2 条）")
                                 .arg(m_all.size())
                                 .arg(nFailed));
    }
    m_emptyHint->setVisible(empty);
    m_table->setVisible(!empty);
    if (empty) {
        m_emptyHint->setText(m_all.isEmpty()
            ? QStringLiteral("尚无运行记录 — 在任一算法页签执行一次推理，或运行 pcdv_cli run --algo <id> --input <path> 后点击刷新。")
            : QStringLiteral("当前筛选条件下没有运行记录 — 切换算法/后端/结论筛选或点击刷新。"));
        clearCompare();
    }
    updateCompareButton();
}

void RunHistoryPanel::updateCompareButton() {
    // 只按选中行数判断（按行去重）
    QSet<int> rows;
    for (QTreeWidgetItem* it : m_table->selectedItems()) rows.insert(m_table->indexOfTopLevelItem(it));
    m_compareBtn->setEnabled(rows.size() == 2);
}

void RunHistoryPanel::onCompareClicked() {
    QStringList ids;
    for (QTreeWidgetItem* it : m_table->selectedItems()) {
        const QString id = it->data(0, Qt::UserRole).toString();
        if (!id.isEmpty() && !ids.contains(id)) ids.append(id);
    }
    if (ids.size() != 2) {
        m_comparePanel->setVisible(true);
        m_badge->setText(QStringLiteral("未对比"));
        m_summary->setText(QStringLiteral("请选中两条运行记录（Ctrl 多选）再点击「对比所选」。"));
        m_warn->clear();
        return;
    }
    compareRuns(ids.at(0), ids.at(1));
}

void RunHistoryPanel::clearCompare() {
    m_deltaRows = 0;
    m_comparePanel->setVisible(false);
    m_deltaTable->clear();
    m_badge->setText(QStringLiteral("未对比"));
    m_warn->clear();
    m_summary->clear();
    m_identityA->clear();
    m_identityB->clear();
}

bool RunHistoryPanel::compareLatestPair() {
    if (m_filtered.size() < 2) return false;
    int idxA = 0, idxB = 1;
    bool found = false;
    for (int i = 0; i < m_filtered.size() && !found; ++i) {
        for (int j = i + 1; j < m_filtered.size(); ++j) {
            if (m_filtered[i].algoId == m_filtered[j].algoId) {
                idxA = i;
                idxB = j;
                found = true;
                break;
            }
        }
    }
    m_table->clearSelection();
    if (QTreeWidgetItem* a = m_table->topLevelItem(idxA)) a->setSelected(true);
    if (QTreeWidgetItem* b = m_table->topLevelItem(idxB)) b->setSelected(true);
    m_table->scrollToItem(m_table->topLevelItem(idxA));
    updateCompareButton();
    return compareRuns(m_filtered[idxA].runId, m_filtered[idxB].runId);
}

bool RunHistoryPanel::compareRuns(const QString& runIdA, const QString& runIdB) {
    RunRecord a, b;
    QString err;
    if (!RunStore::readRun(runIdA, a, &err) || !RunStore::readRun(runIdB, b, &err)) {
        m_comparePanel->setVisible(true);
        m_badge->setText(QStringLiteral("未对比"));
        m_summary->setText(QStringLiteral("读取运行记录失败"));
        m_warn->setText(err);
        return false;
    }
    pcdv::Telemetry::event("compare_started", "ui");
    RunDigest da, db;
    RunStore::canonicalDigest(a, da);
    RunStore::canonicalDigest(b, db);
    const QString eq = RunStore::equivalence(da, db);

    QString badge;
    QString tip;
    QString colorToken;
    if (eq == QStringLiteral("strict")) {
        badge = QStringLiteral("结果一致（严格）");
        tip = QStringLiteral("全量输入哈希一致，参数与指标逐项一致（canonicalDigest 相等）");
        colorToken = QStringLiteral("success");
    } else if (eq == QStringLiteral("sampled")) {
        badge = QStringLiteral("结果一致（抽样）");
        tip = QStringLiteral("抽样一致不保证未采样区间相同；需要对 ≤2M 点云全量哈希才能严格一致（pcdv_cli run --full-hash）");
        colorToken = QStringLiteral("warn");
    } else {
        badge = QStringLiteral("不同");
        tip = QStringLiteral("canonicalDigest 不一致：参数 / 输入 hash / 指标至少一项不同");
        colorToken = QStringLiteral("danger");
    }
    const ThemeTokens& t = ThemeTokens::instance();
    m_badge->setText(badge);
    m_badge->setToolTip(tip);
    m_badge->setStyleSheet(QStringLiteral("color:%1;font-weight:650;").arg(t.value(colorToken)));

    auto identity = [](const RunRecord& r) {
        QString ts = r.createdAt;
        ts.replace(QLatin1Char('T'), QLatin1Char(' '));
        return QStringLiteral("%1 · %2 · %3 · %4 · %5 · %6")
            .arg(r.runId, ts, r.algoId, r.backend,
                 r.inputs.isEmpty() ? QStringLiteral("—") : r.inputs.first().name, verdictWordOf(r));
    };
    m_identityA->setText(QStringLiteral("A  ") + identity(a));
    m_identityB->setText(QStringLiteral("B  ") + identity(b));

    // 顶层差异原因：算法 / 后端 / 参数 / 输入 hash / 指标
    QStringList reasons;
    if (a.algoId != b.algoId) reasons << QStringLiteral("算法不同（%1 vs %2）").arg(a.algoId, b.algoId);
    if (a.backend != b.backend) reasons << QStringLiteral("后端不同（%1 vs %2）").arg(a.backend, b.backend);
    if (compactJson(a.paramsExpanded) != compactJson(b.paramsExpanded)) reasons << QStringLiteral("参数不同");
    QStringList ha, hb;
    for (const RunInput& in : a.inputs) ha << in.hash;
    for (const RunInput& in : b.inputs) hb << in.hash;
    if (ha != hb) reasons << QStringLiteral("输入 hash 不同");
    if (eq == QStringLiteral("different") && reasons.isEmpty()) reasons << QStringLiteral("指标不同");

    QString warn;
    if (!reasons.isEmpty()) warn = QStringLiteral("顶层差异：") + reasons.join(QStringLiteral("、"));
    const QString va = a.verdict.value(QStringLiteral("result")).toString();
    const QString vb = b.verdict.value(QStringLiteral("result")).toString();
    if (a.status == QStringLiteral("succeeded") && (va.isEmpty() || va == QStringLiteral("unknown")))
        warn += (warn.isEmpty() ? QString() : QStringLiteral("；")) +
                QStringLiteral("A 未判定（%1）").arg(va.isEmpty() ? QStringLiteral("无判定") : a.verdict.value(QStringLiteral("unknown_reason")).toString());
    if (b.status == QStringLiteral("succeeded") && (vb.isEmpty() || vb == QStringLiteral("unknown")))
        warn += (warn.isEmpty() ? QString() : QStringLiteral("；")) +
                QStringLiteral("B 未判定（%1）").arg(vb.isEmpty() ? QStringLiteral("无判定") : b.verdict.value(QStringLiteral("unknown_reason")).toString());
    m_warn->setText(warn);
    m_warn->setVisible(!warn.isEmpty());

    // Δ 表：指标并集（含 elapsed_ms 参考行）
    m_deltaTable->clear();
    m_deltaRows = 0;
    QSet<QString> keys;
    for (auto it = a.metricsFlat.begin(); it != a.metricsFlat.end(); ++it) keys.insert(it.key());
    for (auto it = b.metricsFlat.begin(); it != b.metricsFlat.end(); ++it) keys.insert(it.key());
    QStringList keyList = keys.values();
    keyList.sort();
    auto row = [&](const QString& key, const QString& av, const QString& bv, const QString& dv) {
        auto* it = new QTreeWidgetItem(m_deltaTable);
        it->setText(0, key);
        it->setText(1, av);
        it->setText(2, bv);
        it->setText(3, dv);
        ++m_deltaRows;
    };
    for (const QString& k : keyList) {
        const bool hasA = a.metricsFlat.contains(k) && a.metricsFlat.value(k).isDouble();
        const bool hasB = b.metricsFlat.contains(k) && b.metricsFlat.value(k).isDouble();
        const double va2 = hasA ? a.metricsFlat.value(k).toDouble() : 0.0;
        const double vb2 = hasB ? b.metricsFlat.value(k).toDouble() : 0.0;
        QString delta = QStringLiteral("—");
        if (hasA && hasB) {
            const double d = vb2 - va2;
            delta = (d > 0 ? QStringLiteral("+") : QString()) + QString::number(d, 'g', 4);
        }
        row(k, hasA ? QString::number(va2, 'g', 5) : QStringLiteral("—"),
            hasB ? QString::number(vb2, 'g', 5) : QStringLiteral("—"), delta);
    }
    row(QStringLiteral("elapsed_ms"), QString::number(a.durationMs), QString::number(b.durationMs),
        QStringLiteral("参考（耗时，不计入一致判定）"));

    m_summary->setText(QStringLiteral("对比 %1 项指标 · 徽标依据 canonicalDigest（剔除 _ms / device / run_id）")
                           .arg(m_deltaRows));
    m_comparePanel->setVisible(true);
    pcdv::Telemetry::event("compare_result_shown", "ui",
                           QStringLiteral("{\"equivalence\":\"%1\",\"delta_rows\":%2}")
                               .arg(eq).arg(m_deltaRows).toStdString());
    return true;
}

int RunHistoryPanel::rowCount() const { return m_table->topLevelItemCount(); }
int RunHistoryPanel::columnCount() const { return m_table->columnCount(); }

QString RunHistoryPanel::columnHeader(int col) const {
    QTreeWidgetItem* h = m_table->headerItem();
    return h ? h->text(col) : QString();
}

QString RunHistoryPanel::columnId(int col) const {
    QTreeWidgetItem* h = m_table->headerItem();
    return h ? h->data(col, Qt::UserRole).toString() : QString();
}

QString RunHistoryPanel::verdictWord(int row) const {
    QTreeWidgetItem* it = m_table->topLevelItem(row);
    return it ? it->text(5) : QString();
}

QString RunHistoryPanel::runIdAt(int row) const {
    QTreeWidgetItem* it = m_table->topLevelItem(row);
    return it ? it->data(0, Qt::UserRole).toString() : QString();
}

QString RunHistoryPanel::mainMetricText(int row) const {
    QTreeWidgetItem* it = m_table->topLevelItem(row);
    return it ? it->text(6) : QString();
}

QString RunHistoryPanel::badgeText() const { return m_badge->text(); }
QString RunHistoryPanel::badgeTooltip() const { return m_badge->toolTip(); }
QString RunHistoryPanel::warnText() const { return m_warn->text(); }
int RunHistoryPanel::deltaRows() const { return m_deltaRows; }
QString RunHistoryPanel::summaryText() const { return m_summary->text(); }

void RunHistoryPanel::setAlgorithmFilter(const QString& algoId) {
    const int idx = m_algoFilter->findData(algoId);
    m_algoFilter->setCurrentIndex(idx >= 0 ? idx : 0);
}

void RunHistoryPanel::setBackendFilter(const QString& backendId) {
    const int idx = m_backendFilter->findData(backendId);
    m_backendFilter->setCurrentIndex(idx >= 0 ? idx : 0);
}

void RunHistoryPanel::setVerdictFilter(const QString& key) {
    if (!m_verdictFilter) return;
    const int idx = m_verdictFilter->findData(key);
    m_verdictFilter->setCurrentIndex(idx >= 0 ? idx : 0);
}

QString RunHistoryPanel::countsText() const { return m_counts ? m_counts->text() : QString(); }

}  // namespace pcdv::app
