#pragma once

/**
 * ReportProbe.h — 测试报告探针（进程内驱动真实 UI 链路，产出 probe_result.json + 截图）。
 *
 * 与 DocShots 的区别：DocShots 走的是固定演示脚本（cube/plane 两个简单样例），
 * 本探针面向 reports/ 下的分模块测试报告：
 *   - 数据来自 samples/industrial/ 下的工业典型点云（法兰管件 / 钣金支架 / 配准对 / 焊缝深度图）；
 *   - 每个模块真实触发 UI 动作（切页签、选算法、指定输入/目标、exec、导出），
 *     采集 metrics_json、4x4 变换、标签直方图、后端状态，并输出预测 CSV 供报告做 GT 对照；
 *   - 运行结束落盘 probe_result.json（steps/screenshots/backends/env）。
 *
 * 用法：pcdv.exe --probe=<outDir> [--probe-data=<dir>]
 *   outDir  截图与 probe_result.json 的输出目录（建议 reports/raw）
 *   dataDir 工业数据目录（默认 samples/industrial）
 */

#include <QString>

namespace pcdv::app {

class MainWindow;

/** 返回进程退出码：全部 step 通过为 0，否则 1。 */
int runReportProbe(MainWindow* window, const QString& outDir, const QString& dataDir);

}  // namespace pcdv::app
