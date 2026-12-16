#pragma once

/**
 * DocShots.h — 文档配图自动采集（`pcdv.exe --docshots=<dir>`）。
 *
 * 驱动真实主窗口完成一组固定场景（导入样例、切换页签、执行算法、深度图、智能助手、
 * 展开 Console），逐步用 QWidget::grab() 保存 PNG，供 docs/ 下的 HTML 文档直接引用。
 * 不依赖窗口是否被遮挡；只读/驱动公开的 UI 控件与动作键，不改业务状态逻辑。
 */

#include <QString>

namespace pcdv::app {

class MainWindow;

/** 采集整套文档截图到 outDir；返回进程退出码（0 = 全部截图保存成功）。 */
int runDocShots(MainWindow* window, const QString& outDir);

}  // namespace pcdv::app
