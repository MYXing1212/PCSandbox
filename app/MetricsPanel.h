#pragma once

/**
 * MetricsPanel.h — 验证结果三层面板（UIUX §6.5）：L1 结论 / L2 指标 / L3 证据摘要。
 * 5 态：Loading / Empty / Error / Populated / Edge（超长文本截断）。
 * 指标数值用 mono，达标/越界只染数值，不加彩色左边框（禁 AI 味）。
 */

#include <QWidget>

class QGridLayout;
class QLabel;
class QVBoxLayout;

namespace pcdv::app {

class MetricsPanel : public QWidget {
    Q_OBJECT
public:
    explicit MetricsPanel(QWidget* parent = nullptr);

    void showLoading();
    void showEmpty();
    void showError(const QString& reason);
    void showResult(const QString& metricsJson, const QString& algoId,
                    const QString& backendText, bool hasGt);

private:
    void clearContent();
    QVBoxLayout* m_root = nullptr;
    QWidget* m_content = nullptr;
    QVBoxLayout* m_contentLayout = nullptr;
};

}  // namespace pcdv::app
