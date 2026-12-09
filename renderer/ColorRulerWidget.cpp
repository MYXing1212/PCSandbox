#include "ColorRulerWidget.h"

#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

#include <algorithm>
#include <cmath>

namespace pcdv::render {
namespace {

QColor tokenOr(const QColor& c, const QColor& fallback) {
    return (c.isValid() && c.alpha() > 0) ? c : fallback;
}

}  // namespace

ColorRulerWidget::ColorRulerWidget(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAutoFillBackground(false);
}

void ColorRulerWidget::setLut(const ColorMapLut* lut) {
    m_lut = lut;
    update();
}

void ColorRulerWidget::setRange(float vmin, float vmax, const QString& unit,
                                const QString& fieldName) {
    m_vmin = vmin;
    m_vmax = vmax;
    m_unit = unit;
    m_fieldName = fieldName;
    update();
}

QString ColorRulerWidget::formatValue(float v, int decimals) const {
    QString s = QString::number(static_cast<double>(v), 'f', decimals);
    if (!m_unit.isEmpty()) s += QStringLiteral(" ") + m_unit;
    return s;
}

void ColorRulerWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // 色带贴视口最右缘：右侧仅留 10px 呼吸位，刻度与数字全部放到色带左侧。
    const int barW = 12;
    const int rightPad = 10;
    const int x = width() - rightPad - barW;
    const int top = 26;
    const int bottom = height() - 30;
    const int barH = bottom - top;
    if (barH <= 0 || x < 0) return;

    const QRect bar(x, top, barW, barH);
    QPainterPath clipPath;
    clipPath.addRoundedRect(bar, 3.0, 3.0);
    p.save();
    p.setClipPath(clipPath);
    if (m_lut) {
        const auto& bytes = m_lut->bytes();
        for (int y = 0; y < barH; ++y) {
            const int idx = static_cast<int>(
                (1.0 - static_cast<double>(y) / barH) * (ColorMapLut::kEntries - 1));
            const size_t base = static_cast<size_t>(std::clamp(idx, 0, 255)) * 4;
            p.fillRect(x, top + y, barW, 1,
                       QColor(bytes[base], bytes[base + 1], bytes[base + 2]));
        }
    } else {
        p.fillRect(bar, tokenOr(m_style.meta, QColor(90, 96, 104)));
    }
    p.restore();
    // 克制边框：暗灰，不用高亮色。
    QPen border(tokenOr(m_style.meta, QColor(90, 96, 104)));
    border.setWidthF(1.0);
    p.setPen(border);
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(bar).adjusted(0.5, 0.5, -0.5, -0.5), 3.0, 3.0);

    // 刻度数字：字号调小（7.5pt）、颜色调灰（meta 与 text 之间）。
    QFont f = p.font();
    if (!m_style.monoFamily.isEmpty()) f.setFamily(m_style.monoFamily);
    f.setPointSizeF(7.5);
    p.setFont(f);
    const QFontMetrics fm(f);
    const QColor muted = tokenOr(m_style.meta, QColor(120, 128, 138));
    const QColor numberColor = muted.lighter(125);

    // 5 个刻度：刻度线在色带左侧，数值右对齐到刻度线左边。
    const double span = static_cast<double>(m_vmax) - static_cast<double>(m_vmin);
    const double step = std::abs(span) / 4.0;
    int decimals = 2;
    if (step > 0.0) {
        const double raw = -std::log10(step) + 1.0;
        decimals = static_cast<int>(std::clamp(std::ceil(raw), 0.0, 4.0));
    }
    const int tickLen = 5;
    const int numberRight = x - tickLen - 4;
    for (int i = 0; i < 5; ++i) {
        const double frac = static_cast<double>(i) / 4.0;
        const int ty = std::clamp(top + static_cast<int>(barH * frac), top, bottom);
        const float value = m_vmax - static_cast<float>(span * frac);
        p.setPen(border);
        p.drawLine(x - 1, ty, x - 1 - tickLen, ty);
        p.setPen(numberColor);
        const QString label = formatValue(value, decimals);
        const int tw = fm.horizontalAdvance(label);
        p.drawText(numberRight - tw, ty + 3, label);
    }

    // 字段名贴顶部、右对齐到色带，字号小、灰色。
    p.setPen(muted);
    if (!m_fieldName.isEmpty()) {
        const QString name = fm.elidedText(m_fieldName, Qt::ElideLeft, 150);
        p.drawText(4, 16, name);
    }

    // NaN/越界：低调图例——小方块改成中性灰描边 + 灰字，不再用刺眼品红。
    const QColor nanLegend = tokenOr(m_style.nanHighlight, QColor(180, 120, 150));
    const QColor lowKey = QColor(nanLegend.red() / 2, nanLegend.green() / 2, nanLegend.blue() / 2);
    const int ly = height() - 14;
    p.setPen(Qt::NoPen);
    p.setBrush(lowKey);
    p.drawRoundedRect(QRectF(x - 10, ly - 2, 8, 8), 2.0, 2.0);
    p.setBrush(Qt::NoBrush);
    p.setPen(muted);
    const QString nanText = QStringLiteral("NaN/越界");
    p.drawText(numberRight - fm.horizontalAdvance(nanText), ly + 5, nanText);
}

}  // namespace pcdv::render
