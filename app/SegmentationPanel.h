#pragma once

/**
 * SegmentationPanel.h — 智能分割右栏面板（图像信息 / 显示模式 / 提示与结果摘要 /
 * 参数（相似阈值、深度权重、最小面积比、相似物体开关）/ 实例列表（勾选显隐、选中高亮）。
 */

#include "../common/ImageSegmentation.h"

#include <QJsonObject>
#include <QSet>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QSlider;
class QTreeWidget;
class QTimer;

namespace pcdv::app {

struct SegPanelOptions {
    bool findSimilar = true;
    double similarityThreshold = 0.78;
    double depthWeight = 0.65;
    double minAreaRatio = 0.12;
};

class SegmentationPanel : public QWidget {
    Q_OBJECT
public:
    explicit SegmentationPanel(QWidget* parent = nullptr);

    // ---- 状态回灌 ----
    void setImageInfo(const QString& text, bool hasDepth);
    void setPromptInfo(const QString& text);
    void setResult(const pcdv::seg::SegResult& result, bool valid, const QString& summaryText);
    void setSelectedLabel(int label);
    void setFindSimilar(bool on);
    /** 选中第 row 行（-1 清除）；发出 instanceSelected 供画布高亮。 */
    void selectRow(int row);
    void setOptions(const SegPanelOptions& opt);
    void setDisplayMode(int mode);
    void setSettingsEnabled(bool enabled);

    SegPanelOptions options() const;
    int displayMode() const;

    // ---- 访问器（控制器 / 自检 / 巡检脚本） ----
    QString imageInfoText() const;
    QString promptText() const;
    QString summaryText() const;
    QString instanceSummaryText() const;
    QString detailText() const;
    int rowCount() const;
    int rowLabel(int row) const;
    bool rowVisibleChecked(int row) const;
    QString rowText(int row, int column) const;
    QString emptyText() const;
    int selectedRow() const;
    QSet<int> hiddenLabels() const { return m_hidden; }

signals:
    void optionsChanged();
    void instanceSelected(int label);
    void instanceVisibilityChanged(int label, bool visible);
    void displayModeChanged(int mode);
    void findSimilarChanged(bool on);

private:
    void onSliderChanged();
    void applyOptionsToWidgets(const SegPanelOptions& opt);
    void refreshRows();
    void updateDetail(int label);
    void emitOptionsDebounced();

    QLabel* m_imageInfo = nullptr;
    QComboBox* m_displayCombo = nullptr;
    QLabel* m_promptInfo = nullptr;
    QLabel* m_summary = nullptr;
    QCheckBox* m_findSimilar = nullptr;
    QSlider* m_simSlider = nullptr;
    QLabel* m_simValue = nullptr;
    QSlider* m_depthSlider = nullptr;
    QLabel* m_depthValue = nullptr;
    QSlider* m_areaSlider = nullptr;
    QLabel* m_areaValue = nullptr;
    QLabel* m_instanceSummary = nullptr;
    QLabel* m_instanceEmpty = nullptr;
    QTreeWidget* m_table = nullptr;
    QLabel* m_detail = nullptr;

    bool m_hasResult = false;
    bool m_hasDepth = false;
    bool m_updating = false;
    int m_selectedLabel = 0;
    QSet<int> m_hidden;
    pcdv::seg::SegResult m_result;
    QTimer* m_debounce = nullptr;
};

}  // namespace pcdv::app
