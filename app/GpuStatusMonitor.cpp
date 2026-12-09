#include "GpuStatusMonitor.h"

namespace pcdv::app {

GpuStatusMonitor::GpuStatusMonitor(QObject* parent) : QObject(parent) {
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &GpuStatusMonitor::poll);
}

void GpuStatusMonitor::start() {
    poll();
    m_timer.start();
}

void GpuStatusMonitor::stop() { m_timer.stop(); }

void GpuStatusMonitor::poll() {
    pcdv::InferenceManager& manager = pcdv::InferenceManager::instance();
    const pcdv::GpuInfo info = manager.gpuInfo();
    GpuSnapshot next;
    next.available = info.available;
    next.name = QString::fromStdString(info.name);
    pcdv::GpuInfo memory;
    if (manager.queryGpuMemory(memory) && memory.totalMemBytes > 0) {
        next.totalMb = static_cast<double>(memory.totalMemBytes) / (1024.0 * 1024.0);
        next.usedMb = static_cast<double>(memory.totalMemBytes - memory.freeMemBytes) /
                      (1024.0 * 1024.0);
    }
    if (next.available != m_snapshot.available || next.name != m_snapshot.name ||
        next.usedMb != m_snapshot.usedMb || next.totalMb != m_snapshot.totalMb) {
        m_snapshot = next;
        emit updated(m_snapshot);
    }
}

}  // namespace pcdv::app
