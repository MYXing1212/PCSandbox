#pragma once

/**
 * WorkContextBar.h — 工作上下文条（Ribbon 下、视口上方的 28px 信息带）。
 * 工业 AOI 软件习惯把"当前在做什么/用什么数据/什么后端/上次结论"常驻可见：
 *   数据集 · 当前页签与算法 · 推理后端/设备 · 最近一次运行与判定 · 单位 mm。
 * 只读展示，不分走操作入口；由 MainWindow 在工作区状态变化时刷新。
 */

#include <QWidget>

class QLabel;

namespace pcdv::app {

class WorkContextBar : public QWidget {
    Q_OBJECT
public:
    explicit WorkContextBar(QWidget* parent = nullptr);

    void setDataset(const QString& text);
    void setAlgorithm(const QString& text);
    void setBackend(const QString& text, bool ready);
    /** verdict ∈ {pass, fail, unknown, none}：决定最近运行徽标的语义色。 */
    void setLastRun(const QString& text, const QString& verdict);

    QString datasetText() const;
    QString algorithmText() const;
    QString backendText() const;
    QString lastRunText() const;
    QString unitsText() const;

private:
    QLabel* m_dataset = nullptr;
    QLabel* m_algorithm = nullptr;
    QLabel* m_backend = nullptr;
    QLabel* m_lastRun = nullptr;
    QLabel* m_units = nullptr;
};

}  // namespace pcdv::app
