#pragma once

/**
 * UiSelfCheck.h — 进程内 UI 自检（`pcdv.exe --uitest`）。
 *
 * 为什么不模拟系统鼠标：宿主 IDE 常驻置顶层，合成点击会打到别的窗口上，
 * 得出的结论既不可信也不安全。这里直接把 QMouseEvent 投递给窗口的 QWindow，
 * 走的正是 Windows 消息进来后 Qt 的同一段分发代码
 * （QWidgetWindow::handleMouseEvent → pickMouseReceiver → childAt），
 * 因此能真实判定"按钮是否被命中、是否触发动作"，且不受窗口遮挡影响。
 */

#include <QString>

class QWidget;

namespace pcdv::app {

/** 返回多行报告；含 "FAIL" 行表示存在缺陷。无事件循环依赖，可在 show() 后调用。 */
QString runUiSelfCheck(QWidget* window);

}  // namespace pcdv::app
