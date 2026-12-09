#pragma once

/**
 * HudOverlay.h — Qt 透明覆盖层绘制全部文字 HUD、比例尺、Gizmo、忙态与框选矩形。
 * 不进 GL 管线；基础颜色由 app 从 design-tokens.json 注入，
 * 新增字段（Gizmo 三轴色/异常色）在渲染层用 palette 或语义默认值补齐。
 */

#include <QColor>
#include <QRect>
#include <QString>
#include <QWidget>

#include <algorithm>

namespace pcdv::render {

struct HudStyle {
    QColor text;       // --fg-2
    QColor meta;       // --meta
    QColor accent;     // --accent
    QColor boxFill;    // --box-select-fill
    QColor boxBorder;  // --accent
    QString monoFamily;  // --font-mono（由 app 注入，不在渲染层硬编码字体）

    // 新增字段：app/ThemeManager 不设置这些，由 GlViewportWidget 从 RendererPalette 同步。
    // 默认值保证在 palette 尚未注入时 Gizmo 与异常提示依然可读。
    QColor gizmoX{QColor::fromRgb(0xE5, 0x60, 0x4F)};
    QColor gizmoY{QColor::fromRgb(0x4C, 0xAF, 0x6D)};
    QColor gizmoZ{QColor::fromRgb(0x2A, 0x8F, 0xBD)};
    QColor nanHighlight{QColor::fromRgb(255, 0, 255)};  // 语义异常色（品红）
};

class HudOverlay : public QWidget {
    Q_OBJECT
public:
    explicit HudOverlay(QWidget* parent);

    void setStyleTokens(const HudStyle& style) { m_style = style; }
    void setHudText(const QString& topLeft, const QString& topRight, const QString& scaleText);
    /** 数值比例尺的实际像素长度（由相机 FOV 与选中的 1/2/5×10^n 长度算出）。 */
    void setScaleBarPixels(int px) { m_scalePx = std::max(16, px); update(); }
    /** 让左下 Gizmo 与相机视角同步（度）。 */
    void setGizmoOrientation(float yawDeg, float pitchDeg);
    void setBusy(bool busy);
    /** 空场景：视口中央显示导入引导语。 */
    void setEmptyHint(bool empty) { m_empty = empty; update(); }
    void setSelectionRect(const QRect& rect);
    /** 屏幕坐标点选圆环：alpha 由 150ms 单次脉冲驱动。 */
    void showPickRing(const QPoint& pos, float alpha);
    void clearPickRing();
    void setVisibleHud(bool on) { m_showHud = on; update(); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void drawGizmo(QPainter& p, const QPointF& center, float radius);

    HudStyle m_style{};
    QString m_topLeft;
    QString m_topRight;
    QString m_scaleText;
    QRect m_selection;
    QPoint m_pickPos;
    float m_pickAlpha = 0.0f;
    float m_yawDeg = 35.0f;
    float m_pitchDeg = 25.0f;
    int m_scalePx = 80;
    bool m_showHud = true;
    bool m_busy = false;
    bool m_empty = true;
    qint64 m_busyStartMs = 0;
};

}  // namespace pcdv::render
