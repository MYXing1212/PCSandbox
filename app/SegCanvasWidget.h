#pragma once

/**
 * SegCanvasWidget.h — 智能分割工作台 2D 交互画布（覆盖在 3D 视口之上）。
 *
 * 职责：显示 RGB/灰度/深度 图像、放大/平移、提示绘制（点/矩形/圆形/套索）、
 * 分割结果叠加高亮（实例徽标、选中态、逐实例显隐）、HUD 与底部工具提示。
 * 不持有业务状态：提示与结果由 SegmentationPageController 回灌；
 * 鼠标手势以图像像素坐标发出信号（pointRequested / regionRequested）。
 */

#include "../common/ImageFrame.h"
#include "../common/ImageSegmentation.h"

#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QSet>
#include <QVector>
#include <QWidget>
#include <memory>

namespace pcdv::app {

enum class SegTool { Point = 0, Rect = 1, Circle = 2, Lasso = 3 };

class SegCanvasWidget : public QWidget {
    Q_OBJECT
public:
    enum class DisplayMode { Source = 0, DepthPseudo = 1, DepthGray = 2 };

    explicit SegCanvasWidget(QWidget* parent = nullptr);

    void setFrame(std::shared_ptr<pcdv::ImageFrame> frame);
    std::shared_ptr<pcdv::ImageFrame> frame() const { return m_frame; }

    void setTool(SegTool tool);
    SegTool tool() const { return m_tool; }

    /** 已提交的提示（控制器状态回灌，用于绘制）。 */
    void setPrompts(const pcdv::seg::PromptSet& prompts);
    const pcdv::seg::PromptSet& prompts() const { return m_prompts; }

    void setResult(const pcdv::seg::SegResult& result, bool valid);
    void clearResult();
    void setShowOverlay(bool on);
    bool showOverlay() const { return m_showOverlay; }
    void setHiddenLabels(const QSet<int>& labels);
    void setSelectedLabel(int label);
    int selectedLabel() const { return m_selectedLabel; }

    void setDisplayMode(DisplayMode mode);
    DisplayMode displayMode() const { return m_displayMode; }
    bool hasDepth() const { return m_frame && m_frame->hasDepth(); }

    void fitToWindow();
    double zoom() const { return m_zoom; }

    /** 图像像素坐标 ↔ 控件坐标。 */
    QRectF imageRect() const;
    QPointF widgetPointForImage(const QPointF& imgPt) const;
    QPointF imagePointForWidget(const QPointF& widgetPt) const;
    bool imageRectValid() const { return m_frame && m_frame->valid(); }

    /** HUD / 底部提示文本（供面板/自检读取）。 */
    QString hudTitle() const;
    QString toolHintText() const;
    QString hoverText() const;
    bool hasHover() const { return m_hoverValid; }
    QPointF hoverImagePoint() const { return m_hoverImg; }

signals:
    void pointRequested(QPointF imgPt, bool positive);
    void regionRequested(const pcdv::seg::PromptRegion& region);
    void hoverChanged(QPointF imgPt, bool inside);
    void viewChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void rebuildBase();
    void rebuildOverlay();
    void ensureTransform() const;
    QPointF clampToImage(const QPointF& pt) const;
    void drawEmptyState(QPainter& p) const;
    void drawHud(QPainter& p) const;
    void drawPrompts(QPainter& p) const;
    void drawInstances(QPainter& p) const;

    std::shared_ptr<pcdv::ImageFrame> m_frame;
    QImage m_rgbImage;
    QImage m_depthPseudo;
    QImage m_depthGray;
    QImage m_overlay;
    DisplayMode m_displayMode = DisplayMode::Source;
    SegTool m_tool = SegTool::Point;
    pcdv::seg::PromptSet m_prompts;
    pcdv::seg::SegResult m_result;
    bool m_hasResult = false;
    bool m_showOverlay = true;
    int m_selectedLabel = 0;
    QSet<int> m_hiddenLabels;

    // 视图变换：图像中心 = 可用区域中心 + m_pan；缩放 = fitScale * m_zoom
    mutable bool m_transformDirty = true;
    mutable QRectF m_imgRect;
    mutable double m_fitScale = 1.0;
    double m_zoom = 1.0;
    QPointF m_pan{0.0, 0.0};

    // 手势状态
    bool m_dragging = false;
    QPointF m_dragStartImg;
    QPointF m_dragCurImg;
    QVector<QPointF> m_lassoPts;
    bool m_panning = false;
    QPointF m_panStartWidget;
    QPointF m_panStartPan;
    QPointF m_hoverImg;
    bool m_hoverValid = false;
};

}  // namespace pcdv::app
