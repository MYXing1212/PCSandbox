#pragma once

/**
 * ViewportControlsWidget.h — 左侧「视图与显示」侧栏内容（高频视口交互）。
 *
 * 历史上这里是盖在 3D 视口左上角的半透明悬浮层：窗口变窄或高 DPI 缩放时，
 * 面板会遮住视口里的点云，自身也被容器裁切（渲染分组右侧下拉与底部 LOD 行被切掉）。
 * 现改为停靠在左侧 Dock 列（数据树下方）的常规面板：占据布局空间、不叠在 GL
 * 视口之上；窗口变矮时由外层 QScrollArea 纵向滚动，控件不再被裁切。
 *
 * 控件实体仍复用 RibbonSetup 已创建的实例（shadingCombo / colorMapCombo /
 * pointSizeSlider / normals 分段 / lod 滑块与数字框 / view.* actions），
 * 不重复创建，MainWindow 的既有信号接线保持不变。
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
    /** @param ribbon 提供已创建的渲染控件指针与视图 QAction。 */
    explicit ViewportControlsWidget(RibbonSetup* ribbon, QWidget* parent = nullptr);

private:
    /** 用 token 生成面板样式 + accent 选中态。 */
    void applyStyle();

    RibbonSetup* m_ribbon = nullptr;
    QWidget* m_viewPanel = nullptr;    // 视图预设
    QWidget* m_renderPanel = nullptr;  // 显示（渲染）设置
    QWidget* m_layoutPanel = nullptr;  // 预留：布局分段（当前由视口右上角自带）
};

}  // namespace pcdv::app
