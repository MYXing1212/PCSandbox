#pragma once

/**
 * PanelTour.h — 功能面板巡检截图（`--panelshots=<dir>`）。
 * 与 `--docshots`（按文档章节走全流程）互补：每次状态变化后聚焦一个"功能面板"：
 * 空态引导、数据树筛选、参数表单、指标表格、特征列表、属性面板、运行历史对比、
 * 命令面板、快捷键帮助、Toast、AI 助手与配置、Console。
 */

#include <QString>

namespace pcdv::app {

class MainWindow;

/** 返回进程退出码（0 = 全部截图成功）。输出 "PANELSHOTS DONE n/n"。 */
int runPanelTour(MainWindow* window, const QString& outDir);

}  // namespace pcdv::app
