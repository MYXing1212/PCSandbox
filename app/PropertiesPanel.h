#pragma once

/**
 * PropertiesPanel.h — 文件页签的上下文属性面板（实体属性/变换/标量场）。
 * 算法页签时由 AlgorithmParamForm / MetricsPanel 替换其内容。
 */

#include "SceneDocument.h"

#include <QWidget>

class QFormLayout;
class QLabel;
class QListWidget;

namespace pcdv::app {

class PropertiesPanel : public QWidget {
    Q_OBJECT
public:
    explicit PropertiesPanel(SceneDocument* document, QWidget* parent = nullptr);
    void showEntity(const QString& id);

private:
    QLabel* addRow(const QString& label, QFormLayout* layout);
    void setRowVisible(QLabel* value, bool visible);

    SceneDocument* m_document = nullptr;
    QFormLayout* m_form = nullptr;
    QLabel* m_name = nullptr;
    QLabel* m_source = nullptr;
    QLabel* m_points = nullptr;
    QLabel* m_kind = nullptr;
    QLabel* m_size = nullptr;       // 深度图：尺寸
    QLabel* m_range = nullptr;      // 深度图：原始值域
    QLabel* m_calib = nullptr;      // 深度图：sidecar 标定
    QLabel* m_hint = nullptr;
    QListWidget* m_fields = nullptr;
};

}  // namespace pcdv::app
