#pragma once

/**
 * RunHistoryPanel.h — 运行历史视图（借鉴 CloudCompare 结果实体 / Rerun 表格 / FiftyOne runs 对比）。
 *
 * 一行一条 run（数据源 out/runs/index.jsonl，详情按需读 run.json）：
 *   7 列：时间 / 算法 / 后端 / 输入 / 状态 / 结论 / 主指标；可按算法、后端筛选，可点表头排序。
 * 结论列词表锁死：合格 / 不合格 / 已出结果（失败/中止行 —），与右栏徽标同源。
 * 选中两条 →「对比」：结果一致（严格）/ 结果一致（抽样）/ 不同 + Δ 指标表 + 差异原因。
 * 默认隐藏，由独立底部 Dock（runHistoryDock）承载；探针/自动化用公开 getter 断言，不依赖鼠标。
 */

#include "../pipeline/RunStore.h"

#include <QList>
#include <QString>
#include <QWidget>

class QComboBox;
class QFrame;
class QLabel;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace pcdv::app {

class RunHistoryPanel : public QWidget {
    Q_OBJECT
public:
    explicit RunHistoryPanel(QWidget* parent = nullptr);

    /** 重新读取 out/runs/index.jsonl 并按当前筛选重建表格。 */
    void refresh();

    int rowCount() const;
    int columnCount() const;
    QString columnHeader(int col) const;
    QString columnId(int col) const;
    QString verdictWord(int row) const;
    QString runIdAt(int row) const;
    QString mainMetricText(int row) const;

    /** 选最近两条（优先同算法）并展示对比；不足两条返回 false。 */
    bool compareLatestPair();
    /** 对比指定两条 run（读 run.json → canonicalDigest → 三态徽标 + Δ 表 + 差异原因）。 */
    bool compareRuns(const QString& runIdA, const QString& runIdB);

    QString badgeText() const;
    QString badgeTooltip() const;
    QString warnText() const;
    int deltaRows() const;
    QString summaryText() const;

    /** 按算法筛选（空 = 全部）。 */
    void setAlgorithmFilter(const QString& algoId);
    void setBackendFilter(const QString& backendId);
    /** 按结论筛选：""=全部 | pass | fail | unknown | failed（失败/中止行）。 */
    void setVerdictFilter(const QString& key);
    /** 当前筛选命中的条数。 */
    int filteredRowCount() const { return m_filtered.size(); }
    /** 工具栏计数摘要："共 N 条 · 合格 a · 不合格 b · 已出结果 c"。 */
    QString countsText() const;

private:
    void applyFilters();
    void updateCompareButton();
    void onCompareClicked();
    void clearCompare();
    QString selectedMetricKey(const QList<RunRecord>& runs) const;

    QList<RunRecord> m_all;
    QList<RunRecord> m_filtered;

    QComboBox* m_algoFilter = nullptr;
    QComboBox* m_backendFilter = nullptr;
    QComboBox* m_verdictFilter = nullptr;
    QLabel* m_counts = nullptr;
    QPushButton* m_compareBtn = nullptr;
    QLabel* m_emptyHint = nullptr;
    QTreeWidget* m_table = nullptr;
    QFrame* m_comparePanel = nullptr;
    QLabel* m_identityA = nullptr;
    QLabel* m_identityB = nullptr;
    QLabel* m_badge = nullptr;
    QLabel* m_warn = nullptr;
    QLabel* m_summary = nullptr;
    QTreeWidget* m_deltaTable = nullptr;
    int m_deltaRows = 0;
};

}  // namespace pcdv::app
