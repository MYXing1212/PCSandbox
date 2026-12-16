#include "DepthImageView.h"

#include "ColorMapLut.h"

#include <QFontMetrics>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <string>

namespace pcdv::render {

DepthImageView::DepthImageView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("depthImageView"));
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setMinimumSize(64, 64);
}

void DepthImageView::setImage(std::shared_ptr<pcdv::DepthImage> image, const QString& title) {
    m_image = std::move(image);
    m_title = title;
    rebuildImage();
    update();
}

void DepthImageView::clearImage() {
    m_image.reset();
    m_pixels.clear();
    m_rgb = QImage();
    m_title.clear();
    update();
}

void DepthImageView::setPseudoColor(bool on) {
    if (m_pseudo == on) return;
    m_pseudo = on;
    rebuildImage();
    update();
}

void DepthImageView::setTitle(const QString& title) {
    if (m_title == title) return;
    m_title = title;
    update();
}

void DepthImageView::rebuildImage() {
    if (!m_image || m_image->width() == 0 || m_image->height() == 0) {
        m_pixels.clear();
        m_rgb = QImage();
        return;
    }
    m_image->normalized(m_pixels);
    const int w = static_cast<int>(m_image->width());
    const int h = static_cast<int>(m_image->height());
    m_rgb = QImage(w, h, QImage::Format_RGB888);
    const ColorMapLut lut(ColorMap::Viridis);
    for (int y = 0; y < h; ++y) {
        uchar* row = m_rgb.scanLine(y);
        const size_t base = static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = 0; x < w; ++x) {
            const double t = static_cast<double>(m_pixels[base + static_cast<size_t>(x)]);
            uint8_t r = 0, g = 0, b = 0;
            if (m_pseudo) {
                const auto c = lut.sample(t);
                r = c[0]; g = c[1]; b = c[2];
            } else {
                const uint8_t v = static_cast<uint8_t>(std::lround(std::clamp(t, 0.0, 1.0) * 255.0));
                r = g = b = v;
            }
            row[3 * x + 0] = r;
            row[3 * x + 1] = g;
            row[3 * x + 2] = b;
        }
    }
}

void DepthImageView::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.fillRect(rect(), QColor(18, 20, 24));

    if (!hasImage()) {
        p.setPen(QColor(154, 160, 168));
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("无深度图数据"));
        return;
    }

    const QRect full = rect();
    const int left = 16;
    const int top = 12;
    const int right = m_pseudo ? 108 : 16;
    const int bottom = 16;
    const QRect area = full.adjusted(left, top, -right, -bottom);
    if (area.width() <= 8 || area.height() <= 8) return;

    // 等比适配
    const double iw = static_cast<double>(m_rgb.width());
    const double ih = static_cast<double>(m_rgb.height());
    const double scale = std::min(area.width() / iw, area.height() / ih);
    const int dw = std::max(1, static_cast<int>(std::lround(iw * scale)));
    const int dh = std::max(1, static_cast<int>(std::lround(ih * scale)));
    const QRect dst(area.x() + (area.width() - dw) / 2, area.y() + (area.height() - dh) / 2, dw, dh);

    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(dst, m_rgb);
    p.setPen(QColor(60, 66, 74));
    p.drawRect(dst.adjusted(-1, -1, 0, 0));

    // 左上信息叠加
    QFont f = p.font();
    f.setPixelSize(12);
    p.setFont(f);
    const auto [lo, hi] = m_image->rawRange();
    QString info = m_title.isEmpty() ? QStringLiteral("深度图") : m_title;
    info += QStringLiteral("  |  %1 × %2  |  %3bit").arg(m_image->width()).arg(m_image->height()).arg(m_image->bitDepth());
    info += QStringLiteral("  |  原始值 %1 ~ %2").arg(lo).arg(hi);
    if (m_image->calibrated()) {
        const float mmLo = m_image->depthMm(lo);
        const float mmHi = m_image->depthMm(hi);
        info += QStringLiteral("  |  标定 %1 ~ %2 mm").arg(mmLo, 0, 'f', 2).arg(mmHi, 0, 'f', 2);
    } else {
        info += QStringLiteral("  |  未标定（无 sidecar .json）");
    }
    const QFontMetrics fm(f);
    const QRect textBg(full.x() + 8, full.y() + 6, std::min(full.width() - 16, fm.horizontalAdvance(info) + 16), fm.height() + 8);
    QPainterPath path;
    path.addRoundedRect(textBg, 4, 4);
    p.fillPath(path, QColor(22, 25, 30, 210));
    p.setPen(QColor(226, 230, 236));
    p.drawText(textBg.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(info, Qt::ElideRight, textBg.width() - 16));

    // 右侧色标
    if (m_pseudo) {
        const QRect bar(area.right() + 34, area.y(), 14, std::min(area.height(), 320));
        if (bar.height() >= 40) {
            const ColorMapLut lut(ColorMap::Viridis);
            const int steps = std::min(bar.height(), 96);
            for (int i = 0; i < steps; ++i) {
                const double t = 1.0 - static_cast<double>(i) / static_cast<double>(steps - 1);
                const auto c = lut.sample(t);
                const int y0 = bar.y() + (i * bar.height()) / steps;
                const int y1 = bar.y() + ((i + 1) * bar.height()) / steps;
                p.fillRect(QRect(bar.x(), y0, bar.width(), std::max(1, y1 - y0)), QColor(c[0], c[1], c[2]));
            }
            p.setPen(QColor(70, 76, 84));
            p.drawRect(bar.adjusted(-1, -1, 0, 0));
            p.setPen(QColor(196, 202, 210));
            const int ticks = 4;
            for (int i = 0; i <= ticks; ++i) {
                const double t = static_cast<double>(i) / ticks;
                const int y = bar.bottom() - static_cast<int>(std::lround(t * (bar.height() - 1)));
                const int raw = static_cast<int>(std::lround(lo + t * (static_cast<double>(hi) - lo)));
                p.drawLine(bar.right() + 2, y, bar.right() + 6, y);
                const QString label = m_image->calibrated()
                    ? QStringLiteral("%1\n%2mm").arg(raw).arg(m_image->depthMm(static_cast<uint16_t>(raw)), 0, 'f', 1)
                    : QString::number(raw);
                const QRect tr(bar.right() + 9, y - 12, 48, 24);
                p.drawText(tr, Qt::AlignVCenter | Qt::AlignLeft, label.split('\n').first());
            }
        }
    }
}

}  // namespace pcdv::render
