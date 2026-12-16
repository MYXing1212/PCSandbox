#pragma once

/**
 * ViewportLayoutWidget.h — 单/双/四视口 + 分割条 + 相机链接（架构 §3.4）。
 * 四个 QOpenGLWidget 常驻，顶层窗口内自动共享 GL 上下文与 VBO 资源。
 */

#include "DepthImageView.h"
#include "GlViewportWidget.h"

#include <QColor>
#include <QList>
#include <QResizeEvent>
#include <QSplitter>
#include <QWidget>

namespace pcdv::render {

enum class ViewportLayout { Single, Split, Quad };

class ViewportLayoutWidget : public QWidget {
    Q_OBJECT
public:
    explicit ViewportLayoutWidget(QWidget* parent = nullptr);

    void setLayoutMode(ViewportLayout mode);
    ViewportLayout layoutMode() const { return m_mode; }
    QList<GlViewportWidget*> viewports() const { return m_views; }
    GlViewportWidget* primary() const { return m_views.isEmpty() ? nullptr : m_views.first(); }

    void setObject(RenderObject* object);
    void setBackground(ViewportBackground bg);
    void setShowGrid(bool on);
    void setShowAxes(bool on);
    void setHudVisible(bool on);
    void applyHudStyle(const HudStyle& style);
    void applyRendererPalette(const RendererPalette& palette);
    void setCameraLinked(bool linked);
    void applyPreset(ViewPreset preset);
    void fitAll();
    /** 转发给所有视口：io/app 层处理中反馈入口。 */
    void setBusy(bool busy);

    /** 深度图二维叠加显示（P0-F-04）；传 nullptr 隐藏叠加层。 */
    void setDepthImage(std::shared_ptr<pcdv::DepthImage> image, const QString& title = QString());
    void setDepthPseudoColor(bool on);
    bool hasDepthImage() const { return m_depthView && m_depthView->hasImage(); }

signals:
    void fpsChanged(double fps);
    void pointPicked(quint64 index, const QVector3D& world);
    /** 跨模块契约：签名精确为 (double,double,double)，由任一视口的鼠标移动触发。 */
    void cursorWorldChanged(double x, double y, double z);

protected:
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void onCameraChanged();

private:
    void updateLayoutSwitchStyle();
    void syncDepthOverlay();

    QList<GlViewportWidget*> m_views;
    QSplitter* m_root = nullptr;
    QSplitter* m_left = nullptr;
    QSplitter* m_right = nullptr;
    QWidget* m_layoutSwitch = nullptr;
    DepthImageView* m_depthView = nullptr;
    ViewportLayout m_mode = ViewportLayout::Single;
    bool m_syncing = false;
    QColor m_accent{120, 180, 210};
};

}  // namespace pcdv::render
