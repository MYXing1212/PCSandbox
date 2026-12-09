#pragma once

/**
 * ViewportControlsWidget.h — 视口内悬浮控制面板（高频视口交互下沉）。
 *
 * 把原先挤在“文件”Ribbon 页签里的「视图控制」「渲染控制」「视口布局」
 * 移入视口悬浮层，释放顶部空间。控件实体复用 RibbonSetup 已创建的实例
 * （shadingCombo/colorMapCombo/pointSizeSlider/normals/lod/layout actions），
 * 仅做 reparent，不重复创建，MainWindow 的既有信号接线保持不变。
 *
 * 停靠位置：视口右上角（布局分段）与左上角（视图预设 + 渲染设置）。
 */

#include <QWidget>

class QAction;
class QButtonGroup;
class QComboBox;
class QPushButton;
class QSlider;
class QSpinBox;

namespace pcdv::app {

class RibbonSetup;

class ViewportControlsWidget : public QWidget {
    Q_OBJECT
public:
    /**
     * @param ribbon    提供已创建的渲染控件指针与视图/布局 QAction。
     * @param viewport  悬浮层宿主（ViewportLayoutWidget），用于跟随尺寸。
     */
    ViewportControlsWidget(RibbonSetup* ribbon, QWidget* viewport, QWidget* parent = nullptr);

protected:
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /** 用 token 生成半透明深灰圆角面板样式 + accent 选中态。 */
    void applyStyle();
    /** 让覆盖层始终铺满宿主视口。 */
    void syncToHost();

    RibbonSetup* m_ribbon = nullptr;
    QWidget* m_viewPanel = nullptr;    // 左上：视图预设
    QWidget* m_renderPanel = nullptr;  // 左上偏下：渲染设置
    QWidget* m_layoutPanel = nullptr;  // 右上：布局分段
};

}  // namespace pcdv::app
