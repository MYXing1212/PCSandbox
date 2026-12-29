#pragma once

/** SegShots.h — `--segshots=<dir>` 智能分割页签实机巡检截图（交互链路 + 多模型 + 导出）。 */

#include <QString>

namespace pcdv::app {

class MainWindow;

/** 逐场景驱动智能分割页签并落盘 PNG；返回 0=全部保存成功。 */
int runSegTour(MainWindow* window, const QString& outDir);

}  // namespace pcdv::app
