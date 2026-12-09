#pragma once

/**
 * StatusBarWidget.h — 常驻状态栏：状态灯 / 任务进度 / 后端+设备 / 显存 / FPS。
 * 就绪灯只消费 BackendStatusSource（= backend_status()），不硬编码探测。
 */

#include "BackendStatusSource.h"
#include "GpuStatusMonitor.h"

#include <QStatusBar>

class QLabel;
class QProgressBar;

namespace pcdv::app {

class StatusBarWidget : public QStatusBar {
    Q_OBJECT
public:
    explicit StatusBarWidget(QWidget* parent = nullptr);

public slots:
    void setRunning(bool running, const QString& taskName = QString());
    void setProgress(int percent);
    void setBackend(const QString& id, const BackendView& view);
    void setGpu(const GpuSnapshot& snapshot);
    void setFps(double fps);
    void setModeText(const QString& text);
    /** 鼠标悬停的世界坐标（mm）；由 renderer 的 cursorWorldChanged 信号接线。 */
    void setCursorWorld(double x, double y, double z);
    /** 场景统计：顶点 / 面片 / 实体数。 */
    void setSceneStats(quint64 points, quint64 faces, int entities);

private:
    QLabel* m_lamp = nullptr;
    QLabel* m_logDot = nullptr;
    QLabel* m_mode = nullptr;
    QProgressBar* m_progress = nullptr;
    QLabel* m_coord = nullptr;
    QLabel* m_stats = nullptr;
    QLabel* m_backend = nullptr;
    QLabel* m_gpu = nullptr;
    QLabel* m_fps = nullptr;
    QString m_backendId;
};

}  // namespace pcdv::app
