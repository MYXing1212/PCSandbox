#pragma once

/**
 * ColorRulerWidget.h — 贴视口右缘的色卡（加宽以容纳 5 个刻度与物理单位）。
 * 与 3D 点颜色共用 ColorMapLut 字节数组，单一数据源；NaN/越界以品红高亮。
 */

#include "ColorMapLut.h"
#include "HudOverlay.h"

#include <QWidget>

namespace pcdv::render {

class ColorRulerWidget : public QWidget {
    Q_OBJECT
public:
    explicit ColorRulerWidget(QWidget* parent);

    void setLut(const ColorMapLut* lut);
    void setRange(float vmin, float vmax, const QString& unit, const QString& fieldName);
    void setStyleTokens(const HudStyle& style) { m_style = style; }
    QSize sizeHint() const override { return QSize(88, 240); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString formatValue(float v, int decimals) const;

    const ColorMapLut* m_lut = nullptr;
    HudStyle m_style{};
    float m_vmin = 0.0f;
    float m_vmax = 1.0f;
    QString m_unit;
    QString m_fieldName;
};

}  // namespace pcdv::render
