#pragma once

/**
 * FeatureListPanel.h — 「特征列表」停靠面板（点云测量 · 迭代 5）。
 *
 * 数据源：measure.feature-extract / measure.reverse-model 结果的 metrics JSON
 * （data.features[] = 平面/圆柱/圆孔/球面 实例；metrics[] 含归属率/置信度/根残差/耗时）。
 * 右侧栏宽 320 逻辑像素，表格收成 4 列（特征 / 尺寸 / 点数 / 置信），完整几何（法向/轴/偏置/高/残差/DL）
 * 在下方「详情」条与悬停提示展开；低置信（<0.5）只染数值颜色。
 * 交互：选中行 → featureSelected(label, entityId) 让视口高亮该特征、其余点压暗；
 *      「清除高亮」/清除选中 → highlightCleared()。空态给下一步指引，不展示假数据。
 */

#include <QJsonObject>
#include <QString>
#include <QWidget>

class QLabel;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace pcdv::app {

class FeatureListPanel : public QWidget {
    Q_OBJECT
public:
    explicit FeatureListPanel(QWidget* parent = nullptr);

    /** 用结果实体的 metrics JSON 填充特征表；data.features 为空返回 false（保留空态）。 */
    bool setResult(const QString& entityId, const QJsonObject& metrics);
    /** 恢复空态（可带原因文案）。 */
    void clear(const QString& reason = QString());

    int rowCount() const;
    int columnCount() const;
    QString summaryText() const { return m_summaryText; }
    QString emptyText() const;
    QString detailText() const;
    QString typeText(int row) const;
    QString geometryText(int row) const;
    int labelAt(int row) const;
    QString resultEntityId() const { return m_entityId; }
    int selectedLabel() const { return m_selectedLabel; }

    /** 程序化选中一行（-1 清除并发出 highlightCleared）。 */
    void selectRow(int row);

signals:
    void featureSelected(int label, const QString& entityId);
    void highlightCleared();

private:
    void applySelection(QTreeWidgetItem* item);
    QLabel* m_summary = nullptr;
    QLabel* m_detail = nullptr;
    QLabel* m_empty = nullptr;
    QPushButton* m_clearBtn = nullptr;
    QTreeWidget* m_table = nullptr;
    QString m_entityId;
    QString m_summaryText;
    QString m_emptyDefault;
    int m_selectedLabel = 0;
};

}  // namespace pcdv::app
