#pragma once

/**
 * GpuStatusMonitor.h — GPU 名/显存 1Hz 轮询（复用 InferenceManager 探测结果）。
 * UI 不自行探测 CUDA；无 GPU 时 available=false，状态栏显示 "CPU"。
 */

#include "../inference/InferenceManager.h"

#include <QObject>
#include <QString>
#include <QTimer>

namespace pcdv::app {

struct GpuSnapshot {
    bool available = false;
    QString name;
    double usedMb = 0.0;
    double totalMb = 0.0;
};

class GpuStatusMonitor : public QObject {
    Q_OBJECT
public:
    explicit GpuStatusMonitor(QObject* parent = nullptr);
    void start();
    void stop();
    GpuSnapshot snapshot() const { return m_snapshot; }

signals:
    void updated(const pcdv::app::GpuSnapshot& snapshot);

private slots:
    void poll();

private:
    QTimer m_timer;
    GpuSnapshot m_snapshot;
};

}  // namespace pcdv::app

Q_DECLARE_METATYPE(pcdv::app::GpuSnapshot)
