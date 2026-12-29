#include "SegCanvasWidget.h"

#include "../renderer/ColorMapLut.h"
#include "ThemeTokens.h"

#include <QFileInfo>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace pcdv::app {

namespace {

QColor tokenColor(const QString& key, const QColor& fallback) {
    const QString v = ThemeTokens::instance().value(key);
    const QColor c(v);
    return c.isValid() ? c : fallback;
}

QString fmtInt(int v) { return QString::number(v); }

}  // namespace

SegCanvasWidget::SegCanvasWidget(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("segCanvas"));
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);
    setMinimumSize(320, 240);
}

void SegCanvasWidget::setFrame(std::shared_ptr<pcdv::ImageFrame> frame) {
    m_frame = std::move(frame);
    m_prompts.clear();
    m_result = pcdv::seg::SegResult();
    m_hasResult = false;
    m_selectedLabel = 0;
    m_hiddenLabels.clear();
    m_dragging = false;
    m_lassoPts.clear();
    m_zoom = 1.0;
    m_pan = QPointF(0, 0);
    m_hoverValid = false;
    m_transformDirty = true;
    rebuildBase();
    m_overlay = QImage();
    update();
    emit viewChanged();
}

void SegCanvasWidget::setTool(SegTool tool) {
    m_tool = tool;
    m_dragging = false;
    m_lassoPts.clear();
    update();
}

void SegCanvasWidget::setPrompts(const pcdv::seg::PromptSet& prompts) {
    m_prompts = prompts;
    update();
}

void SegCanvasWidget::setResult(const pcdv::seg::SegResult& result, bool valid) {
    m_result = result;
    m_hasResult = valid;
    if (m_selectedLabel > 0 && valid && !result.find(m_selectedLabel)) m_selectedLabel = 0;
    rebuildOverlay();
    update();
}

void SegCanvasWidget::clearResult() {
    m_result = pcdv::seg::SegResult();
    m_hasResult = false;
    m_selectedLabel = 0;
    m_hiddenLabels.clear();
    m_overlay = QImage();
    update();
}

void SegCanvasWidget::setShowOverlay(bool on) {
    if (m_showOverlay == on) return;
    m_showOverlay = on;
    update();
}

void SegCanvasWidget::setHiddenLabels(const QSet<int>& labels) {
    m_hiddenLabels = labels;
    rebuildOverlay();
    update();
}

void SegCanvasWidget::setSelectedLabel(int label) {
    if (m_selectedLabel == label) return;
    m_selectedLabel = label;
    rebuildOverlay();
    update();
}

void SegCanvasWidget::setDisplayMode(DisplayMode mode) {
    if (m_displayMode == mode) return;
    m_displayMode = mode;
    update();
}

void SegCanvasWidget::fitToWindow() {
    m_zoom = 1.0;
    m_pan = QPointF(0.0, 0.0);
    m_transformDirty = true;
    update();
    emit viewChanged();
}

// ---------------------------------------------------------------- 图像缓存

void SegCanvasWidget::rebuildBase() {
    m_rgbImage = QImage();
    m_depthPseudo = QImage();
    m_depthGray = QImage();
    if (!m_frame || !m_frame->valid()) return;
    const int w = m_frame->width, h = m_frame->height;
    m_rgbImage = QImage(w, h, QImage::Format_RGB888);
    for (int y = 0; y < h; ++y) {
        const uint8_t* src = m_frame->rgb.data() + static_cast<size_t>(y) * w * 3;
        uchar* dst = m_rgbImage.scanLine(y);
        std::copy(src, src + static_cast<size_t>(w) * 3, dst);
    }
    if (!m_frame->hasDepth()) return;
    m_depthPseudo = QImage(w, h, QImage::Format_RGB888);
    m_depthGray = QImage(w, h, QImage::Format_RGB888);
    const float span = m_frame->depthMax - m_frame->depthMin;
    const pcdv::render::ColorMapLut lut(ColorMap::Viridis);
    const QColor invalid = tokenColor(QStringLiteral("nanPoint"), QColor(70, 78, 88));
    for (int y = 0; y < h; ++y) {
        uchar* rowP = m_depthPseudo.scanLine(y);
        uchar* rowG = m_depthGray.scanLine(y);
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            if (!m_frame->depthValid[i] || span <= 1e-6f) {
                rowP[3 * x] = static_cast<uchar>(invalid.red());
                rowP[3 * x + 1] = static_cast<uchar>(invalid.green());
                rowP[3 * x + 2] = static_cast<uchar>(invalid.blue());
                rowG[3 * x] = rowG[3 * x + 1] = rowG[3 * x + 2] = 24;
                continue;
            }
            const double t = std::clamp(static_cast<double>((m_frame->depth[i] - m_frame->depthMin) / span), 0.0, 1.0);
            const auto c = lut.sample(t);
            rowP[3 * x] = c[0];
            rowP[3 * x + 1] = c[1];
            rowP[3 * x + 2] = c[2];
            const auto v = static_cast<uchar>(std::lround(t * 255.0));
            rowG[3 * x] = rowG[3 * x + 1] = rowG[3 * x + 2] = v;
        }
    }
}

void SegCanvasWidget::rebuildOverlay() {
    m_overlay = QImage();
    if (!m_hasResult || !m_frame || !m_frame->valid()) return;
    const int w = m_frame->width, h = m_frame->height;
    if (m_result.labelMap.size() != static_cast<size_t>(w) * h) return;
    m_overlay = QImage(w, h, QImage::Format_ARGB32);
    m_overlay.fill(Qt::transparent);
    for (int y = 0; y < h; ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(m_overlay.scanLine(y));
        const uint8_t* lab = m_result.labelMap.data() + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            const int label = lab[x];
            if (label <= 0 || m_hiddenLabels.contains(label)) continue;
            uint8_t rgb[3] = {0, 0, 0};
            pcdv::seg::instanceColor(label, rgb);
            const bool selected = (m_selectedLabel > 0 && label == m_selectedLabel);
            const bool primary = (label == 1);
            const int alpha = selected ? 175 : (m_selectedLabel > 0 ? (primary ? 85 : 58) : (primary ? 108 : 86));
            row[x] = qRgba(rgb[0], rgb[1], rgb[2], alpha);
        }
    }
}

// ---------------------------------------------------------------- 坐标变换

void SegCanvasWidget::ensureTransform() const {
    if (!m_frame || !m_frame->valid()) {
        m_imgRect = QRectF();
        return;
    }
    if (!m_transformDirty) return;
    m_transformDirty = false;
    const double iw = m_frame->width, ih = m_frame->height;
    const double marginX = 18.0, top = 56.0, bottom = 44.0;
    const double availW = std::max(16.0, width() - marginX * 2.0);
    const double availH = std::max(16.0, height() - top - bottom);
    m_fitScale = std::min(availW / iw, availH / ih);
    const double scale = m_fitScale * m_zoom;
    const QPointF center(width() * 0.5, top + availH * 0.5);
    const QPointF tl = center + m_pan - QPointF(iw * scale * 0.5, ih * scale * 0.5);
    m_imgRect = QRectF(tl.x(), tl.y(), iw * scale, ih * scale);
}

QRectF SegCanvasWidget::imageRect() const {
    m_transformDirty = true;  // 尺寸/缩放/平移变化不逐处标脏：按需重算（O(1)）
    ensureTransform();
    return m_imgRect;
}

QPointF SegCanvasWidget::widgetPointForImage(const QPointF& imgPt) const {
    const QRectF r = imageRect();
    if (!m_frame || r.isEmpty()) return QPointF();
    return QPointF(r.left() + imgPt.x() * r.width() / m_frame->width,
                   r.top() + imgPt.y() * r.height() / m_frame->height);
}

QPointF SegCanvasWidget::imagePointForWidget(const QPointF& widgetPt) const {
    const QRectF r = imageRect();
    if (!m_frame || r.isEmpty()) return QPointF();
    return QPointF((widgetPt.x() - r.left()) * m_frame->width / r.width(),
                   (widgetPt.y() - r.top()) * m_frame->height / r.height());
}

QPointF SegCanvasWidget::clampToImage(const QPointF& pt) const {
    if (!m_frame) return pt;
    return QPointF(std::clamp(pt.x(), 0.0, static_cast<double>(m_frame->width)),
                   std::clamp(pt.y(), 0.0, static_cast<double>(m_frame->height)));
}

// ---------------------------------------------------------------- 文本

QString SegCanvasWidget::hudTitle() const {
    if (!m_frame || !m_frame->valid()) return QStringLiteral("未载入图像");
    QString s = QStringLiteral("%1 · %2×%3 · %4")
                    .arg(QFileInfo(QString::fromStdString(m_frame->sourcePath)).fileName(),
                         fmtInt(m_frame->width), fmtInt(m_frame->height),
                         QString::fromStdString(m_frame->kindText()));
    if (m_frame->sourceBitDepth > 8)
        s += QStringLiteral(" · %1bit").arg(m_frame->sourceBitDepth);
    if (m_frame->hasDepth() && m_frame->depthCalibrated)
        s += QStringLiteral(" · 深度已标定");
    s += QStringLiteral(" · 缩放 %1%").arg(qRound(m_zoom * 100.0));
    return s;
}

QString SegCanvasWidget::toolHintText() const {
    switch (m_tool) {
        case SegTool::Point:
            return QStringLiteral("点提示：左键点击目标（可连续点多个点）· Shift+左键=背景点（排除）");
        case SegTool::Rect:
            return QStringLiteral("矩形提示：在目标外围按住左键拖出矩形，松开即分割");
        case SegTool::Circle:
            return QStringLiteral("圆形提示：在目标中心按住左键向外拖出半径，松开即分割");
        case SegTool::Lasso:
            return QStringLiteral("套索提示：按住左键沿目标外缘滑动，松开自动闭合即分割");
    }
    return QString();
}

QString SegCanvasWidget::hoverText() const {
    if (!m_frame || !m_hoverValid) return QString();
    const int x = std::clamp(static_cast<int>(m_hoverImg.x()), 0, m_frame->width - 1);
    const int y = std::clamp(static_cast<int>(m_hoverImg.y()), 0, m_frame->height - 1);
    const size_t i = static_cast<size_t>(y) * m_frame->width + x;
    const uint8_t* p = m_frame->rgb.data() + i * 3;
    QString s = QStringLiteral("x %1 · y %2 · RGB %3,%4,%5").arg(x).arg(y).arg(p[0]).arg(p[1]).arg(p[2]);
    if (m_frame->hasDepth()) {
        if (m_frame->depthValid[i]) {
            const float v = m_frame->depthValue(m_frame->depth[i]);
            s += QStringLiteral(" · D %1%2").arg(QString::number(v, 'f', m_frame->depthCalibrated ? 1 : 0),
                                                  m_frame->depthCalibrated ? QStringLiteral(" mm") : QString());
        } else {
            s += QStringLiteral(" · D 无效");
        }
    }
    return s;
}

// ---------------------------------------------------------------- 绘制

void SegCanvasWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const QColor bg = tokenColor(QStringLiteral("viewportBg1"), QColor(27, 31, 36));
    p.fillRect(rect(), bg);
    if (!m_frame || !m_frame->valid()) {
        drawEmptyState(p);
        return;
    }
    const QRectF r = imageRect();
    if (r.width() < 2 || r.height() < 2) return;

    p.setRenderHint(QPainter::SmoothPixmapTransform, m_zoom < 2.5);
    const QImage& base = m_displayMode == DisplayMode::DepthPseudo && !m_depthPseudo.isNull()
                             ? m_depthPseudo
                             : (m_displayMode == DisplayMode::DepthGray && !m_depthGray.isNull() ? m_depthGray
                                                                                                   : m_rgbImage);
    p.drawImage(r, base);
    if (m_hasResult && m_showOverlay && !m_overlay.isNull()) p.drawImage(r, m_overlay);
    p.setPen(QPen(tokenColor(QStringLiteral("border"), QColor(62, 62, 66)), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRect(r.adjusted(-0.5, -0.5, 0.5, 0.5));

    drawPrompts(p);
    drawInstances(p);
    drawHud(p);

    // 底部工具提示条
    const QRectF bar(0, height() - 34, width(), 34);
    p.fillRect(bar, QColor(18, 21, 25, 225));
    p.setPen(QPen(QColor(52, 58, 66), 1.0));
    p.drawLine(bar.topLeft(), bar.topRight());
    QFont small = p.font();
    small.setPixelSize(12);
    p.setFont(small);
    const QFontMetrics fm(small);
    const QColor fg2 = tokenColor(QStringLiteral("fg2"), QColor(192, 192, 192));
    const QColor muted = tokenColor(QStringLiteral("muted"), QColor(154, 154, 154));
    const QString hover = hoverText();
    const int hoverW = hover.isEmpty() ? 0 : fm.horizontalAdvance(hover) + 24;
    const QRectF hintRect(14, bar.top() + 6, std::max(40, width() - hoverW - 30), 22);
    p.setPen(fg2);
    p.drawText(hintRect, Qt::AlignVCenter | Qt::AlignLeft,
               fm.elidedText(toolHintText(), Qt::ElideRight, static_cast<int>(hintRect.width())));
    if (!hover.isEmpty()) {
        p.setPen(muted);
        p.drawText(QRectF(width() - hoverW - 8, bar.top() + 6, hoverW, 22), Qt::AlignVCenter | Qt::AlignRight, hover);
    }
    // 缩放/平移快捷键提示（右下角小字放在 HUD 第二行，避免与 hover 争宽）
}

void SegCanvasWidget::drawEmptyState(QPainter& p) const {
    const QColor fg = tokenColor(QStringLiteral("fg"), QColor(228, 228, 228));
    const QColor fg2 = tokenColor(QStringLiteral("fg2"), QColor(192, 192, 192));
    const QColor muted = tokenColor(QStringLiteral("muted"), QColor(154, 154, 154));
    const QColor accent = tokenColor(QStringLiteral("accent"), QColor(0, 120, 215));
    const QColor surface = tokenColor(QStringLiteral("surface"), QColor(45, 45, 48));
    const QColor border = tokenColor(QStringLiteral("border"), QColor(62, 62, 66));

    const int cardW = std::clamp(width() - 80, 460, 660);
    const int cardH = 330;
    const QRectF card((width() - cardW) * 0.5, std::max(24.0, (height() - cardH) * 0.5 - 12.0), cardW, cardH);
    QPainterPath path;
    path.addRoundedRect(card, 10, 10);
    p.fillPath(path, QColor(surface.red(), surface.green(), surface.blue(), 235));
    p.setPen(QPen(border, 1.0));
    p.drawPath(path);

    QFont f = p.font();
    f.setPixelSize(22);
    f.setBold(true);
    p.setFont(f);
    p.setPen(fg);
    p.drawText(QRectF(card.left() + 28, card.top() + 22, card.width() - 56, 34), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("智能分割工作台"));
    f.setPixelSize(13);
    f.setBold(false);
    p.setFont(f);
    p.setPen(fg2);
    p.drawText(QRectF(card.left() + 28, card.top() + 58, card.width() - 56, 22), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("交互式实例分割：点 / 矩形 / 圆形 / 套索提示 → 分割主目标并自动找出相似物体"));

    // 三步说明
    const QStringList steps{
        QStringLiteral("① 导入图像：RGB / 灰度图（PNG·JPG·BMP·TIFF）或「深度+RGB」多通道图像"),
        QStringLiteral("② 选择提示工具：点选目标（Shift 点为排除）· 矩形框选 · 圆形 · 套索圈选"),
        QStringLiteral("③ 自动分割（深度学习模型可选 PromptUNet / PromptASPP / SaliencyNet，"
                       "传统方法可选图割 / 区域生长 / 分水岭，辅助可选引导滤波 / 分水岭修边 / 图割融合）"),
    };
    f.setPixelSize(13);
    p.setFont(f);
    int y = static_cast<int>(card.top()) + 94;
    for (int i = 0; i < steps.size(); ++i) {
        p.setPen(i == 1 ? fg : fg2);
        const QRectF tr(card.left() + 28, y, card.width() - 56, 46);
        p.drawText(tr, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, steps.at(i));
        y += i == steps.size() - 1 ? 66 : 34;
    }
    // 分隔线
    p.setPen(QPen(border, 1.0));
    p.drawLine(QPointF(card.left() + 28, y), QPointF(card.right() - 28, y));
    f.setPixelSize(12);
    p.setFont(f);
    p.setPen(muted);
    p.drawText(QRectF(card.left() + 28, y + 10, card.width() - 56, 22), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("支持样例：samples/seg/panel_rgb.png · panel_gray.png · parts_rgb.png（自动配对 parts_depth.png）"));
    p.setPen(accent);
    p.drawText(QRectF(card.left() + 28, y + 34, card.width() - 56, 22), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("滚轮缩放 · 中键拖拽平移 · 双击适应窗口 · 快捷键 6 切换到本页签"));
}

void SegCanvasWidget::drawHud(QPainter& p) const {
    const QColor fg = tokenColor(QStringLiteral("fg"), QColor(228, 228, 228));
    const QColor fg2 = tokenColor(QStringLiteral("fg2"), QColor(192, 192, 192));
    const QColor muted = tokenColor(QStringLiteral("muted"), QColor(154, 154, 154));
    const QColor accent = tokenColor(QStringLiteral("accent"), QColor(0, 120, 215));
    QFont f = p.font();
    f.setPixelSize(12);
    p.setFont(f);
    const QFontMetrics fm(f);

    QString line1 = hudTitle();
    const bool depthView = m_displayMode != DisplayMode::Source;
    if (depthView) line1 += m_displayMode == DisplayMode::DepthPseudo ? QStringLiteral(" · 深度伪彩视图")
                                                                      : QStringLiteral(" · 深度灰度视图");
    // 提示与结果摘要
    QStringList chips;
    const int pos = m_prompts.positiveCount(), neg = m_prompts.negativeCount();
    if (pos > 0) chips << QStringLiteral("前景点 %1").arg(pos);
    if (neg > 0) chips << QStringLiteral("背景点 %1").arg(neg);
    if (m_prompts.region.kind != pcdv::seg::RegionKind::None)
        chips << QString::fromStdString(m_prompts.region.kindText());
    if (m_hasResult) {
        chips << QStringLiteral("实例 %1（相似 %2）").arg(m_result.instances.size()).arg(m_result.similarCount());
        chips << QStringLiteral("%1 ms").arg(m_result.elapsedMs);
        chips << QStringLiteral("%1").arg(QString::fromStdString(m_result.engine));
        if (!m_result.assist.empty() && m_result.assist != "none")
            chips << QStringLiteral("+%1").arg(QString::fromStdString(m_result.assist));
    } else {
        chips << QStringLiteral("尚无结果");
    }
    const QString line2 = chips.join(QStringLiteral(" · "));
    const int w = std::clamp(std::max(fm.horizontalAdvance(line1), fm.horizontalAdvance(line2)) + 28,
                             280, std::max(280, width() - 60));
    const QRectF box(14, 10, w, 48);
    QPainterPath path;
    path.addRoundedRect(box, 6, 6);
    p.fillPath(path, QColor(18, 21, 26, 220));
    p.setPen(QPen(QColor(62, 70, 80, 200), 1.0));
    p.drawPath(path);
    p.setPen(fg);
    p.drawText(QRectF(box.left() + 12, box.top() + 5, box.width() - 24, 18), Qt::AlignVCenter | Qt::AlignLeft,
               fm.elidedText(line1, Qt::ElideMiddle, static_cast<int>(box.width() - 24)));
    p.setPen(fg2);
    p.drawText(QRectF(box.left() + 12, box.top() + 24, box.width() - 24, 18), Qt::AlignVCenter | Qt::AlignLeft,
               fm.elidedText(line2, Qt::ElideRight, static_cast<int>(box.width() - 24)));
    // 左上角 accent 竖条
    p.fillRect(QRectF(box.left(), box.top() + 8, 3, 32), accent);
    (void)muted;
}

void SegCanvasWidget::drawPrompts(QPainter& p) const {
    if (!m_frame) return;
    const QColor accent = tokenColor(QStringLiteral("accent"), QColor(0, 120, 215));
    const QColor success = tokenColor(QStringLiteral("success"), QColor(76, 175, 109));
    const QColor danger = tokenColor(QStringLiteral("danger"), QColor(229, 96, 79));
    p.setRenderHint(QPainter::Antialiasing, true);

    // 已提交的区域提示
    const auto& reg = m_prompts.region;
    if (reg.kind != pcdv::seg::RegionKind::None) {
        p.setPen(QPen(accent, 1.8, Qt::DashLine));
        p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 26));
        if (reg.kind == pcdv::seg::RegionKind::Rect) {
            const QPointF a = widgetPointForImage(QPointF(std::min(reg.x, reg.x + reg.w), std::min(reg.y, reg.y + reg.h)));
            const QPointF b = widgetPointForImage(QPointF(std::max(reg.x, reg.x + reg.w), std::max(reg.y, reg.y + reg.h)));
            p.drawRect(QRectF(a, b).normalized());
        } else if (reg.kind == pcdv::seg::RegionKind::Circle) {
            const QPointF c = widgetPointForImage(QPointF(reg.cx, reg.cy));
            const QRectF r = imageRect();
            const double sc = m_frame->width > 0 ? r.width() / m_frame->width : 1.0;
            p.drawEllipse(c, reg.r * sc, reg.r * sc);
        } else if (reg.kind == pcdv::seg::RegionKind::Lasso && reg.polygon.size() >= 3) {
            QPolygonF poly;
            for (const auto& pt : reg.polygon) poly << widgetPointForImage(QPointF(pt.first, pt.second));
            p.drawPolygon(poly);
        }
        p.setBrush(Qt::NoBrush);
    }

    // 正在拖拽的临时区域
    if (m_dragging) {
        p.setPen(QPen(accent.lighter(130), 2.0));
        p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 34));
        if (m_tool == SegTool::Rect) {
            const QPointF a = widgetPointForImage(m_dragStartImg);
            const QPointF b = widgetPointForImage(m_dragCurImg);
            p.drawRect(QRectF(a, b).normalized());
        } else if (m_tool == SegTool::Circle) {
            const QPointF c = widgetPointForImage(m_dragStartImg);
            const QPointF e = widgetPointForImage(m_dragCurImg);
            const double rad = std::hypot(e.x() - c.x(), e.y() - c.y());
            p.drawEllipse(c, rad, rad);
            p.setPen(QPen(accent, 1.0));
            p.drawLine(c, e);
        } else if (m_tool == SegTool::Lasso && m_lassoPts.size() >= 2) {
            QPolygonF poly;
            for (const auto& pt : m_lassoPts) poly << widgetPointForImage(pt);
            p.drawPolyline(poly);
            p.setPen(QPen(accent.lighter(120), 1.0, Qt::DashLine));
            p.drawLine(poly.last(), poly.first());
        }
        p.setBrush(Qt::NoBrush);
    }

    // 点提示：前景=绿色实心 + "+"，背景=红色实心 + "−"
    QFont f = p.font();
    f.setPixelSize(11);
    f.setBold(true);
    p.setFont(f);
    int posIndex = 0, negIndex = 0;
    for (const auto& pt : m_prompts.points) {
        const QPointF c = widgetPointForImage(QPointF(pt.x, pt.y));
        const QColor col = pt.positive ? success : danger;
        p.setPen(QPen(QColor(255, 255, 255, 230), 1.5));
        p.setBrush(col);
        p.drawEllipse(c, 8.0, 8.0);
        p.setPen(Qt::white);
        const QString t = pt.positive ? QStringLiteral("+") : QStringLiteral("−");
        p.drawText(QRectF(c.x() - 8, c.y() - 8, 16, 16), Qt::AlignCenter, t);
        if (pt.positive) ++posIndex;
        else ++negIndex;
    }
    (void)posIndex;
    (void)negIndex;
}

void SegCanvasWidget::drawInstances(QPainter& p) const {
    if (!m_hasResult || !m_showOverlay || !m_frame) return;
    p.setRenderHint(QPainter::Antialiasing, true);
    QFont f = p.font();
    f.setPixelSize(11);
    f.setBold(true);
    p.setFont(f);
    const QFontMetrics fm(f);
    for (const auto& inst : m_result.instances) {
        if (m_hiddenLabels.contains(inst.label)) continue;
        const QPointF c = widgetPointForImage(QPointF(inst.cx, inst.cy));
        if (!rect().contains(c.toPoint())) continue;
        uint8_t rgb[3] = {0, 0, 0};
        pcdv::seg::instanceColor(inst.label, rgb);
        const QColor col(rgb[0], rgb[1], rgb[2]);
        const QString text = inst.primary ? QStringLiteral("%1 主").arg(inst.label) : QString::number(inst.label);
        const int tw = fm.horizontalAdvance(text);
        const QRectF pill(c.x() - tw * 0.5 - 7, c.y() - 10, tw + 14, 20);
        const bool selected = m_selectedLabel == inst.label;
        QPainterPath path;
        path.addRoundedRect(pill, 9, 9);
        p.fillPath(path, selected ? col : QColor(col.red(), col.green(), col.blue(), 215));
        p.setPen(QPen(selected ? QColor(255, 255, 255) : QColor(15, 18, 22, 200), selected ? 1.8 : 1.0));
        p.drawPath(path);
        p.setPen(Qt::white);
        p.drawText(pill, Qt::AlignCenter, text);
    }
}

// ---------------------------------------------------------------- 交互

void SegCanvasWidget::mousePressEvent(QMouseEvent* event) {
    if (!m_frame || !m_frame->valid()) {
        QWidget::mousePressEvent(event);
        return;
    }
    const QPointF pos = event->position();
    if (event->button() == Qt::MiddleButton) {
        m_panning = true;
        m_panStartWidget = pos;
        m_panStartPan = m_pan;
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    const QRectF r = imageRect().adjusted(-2, -2, 2, 2);
    if (!r.contains(pos)) {
        event->accept();
        return;
    }
    const QPointF img = clampToImage(imagePointForWidget(pos));
    if (m_tool == SegTool::Point) {
        const bool positive = !(event->modifiers() & Qt::ShiftModifier);
        emit pointRequested(img, positive);
        event->accept();
        return;
    }
    m_dragging = true;
    m_dragStartImg = img;
    m_dragCurImg = img;
    m_lassoPts.clear();
    if (m_tool == SegTool::Lasso) m_lassoPts.append(img);
    update();
    event->accept();
}

void SegCanvasWidget::mouseMoveEvent(QMouseEvent* event) {
    const QPointF pos = event->position();
    if (m_frame && m_frame->valid()) {
        const QRectF r = imageRect();
        const QPointF img = imagePointForWidget(pos);
        const bool inside = r.contains(pos) && img.x() >= 0 && img.y() >= 0 &&
                            img.x() < m_frame->width && img.y() < m_frame->height;
        if (inside != m_hoverValid || (inside && img != m_hoverImg)) {
            m_hoverValid = inside;
            m_hoverImg = inside ? img : QPointF();
            emit hoverChanged(m_hoverImg, m_hoverValid);
            update();
        }
    }
    if (m_panning) {
        m_pan = m_panStartPan + (pos - m_panStartWidget);
        m_transformDirty = true;
        update();
        emit viewChanged();
        event->accept();
        return;
    }
    if (m_dragging) {
        const QPointF img = clampToImage(imagePointForWidget(pos));
        m_dragCurImg = img;
        if (m_tool == SegTool::Lasso) {
            const QRectF r = imageRect();
            const double sc = m_frame->width > 0 ? r.width() / m_frame->width : 1.0;
            const double minStep = 3.0 / std::max(0.05, sc);  // 约 3 屏幕像素采样一次
            if (m_lassoPts.isEmpty() ||
                std::hypot(img.x() - m_lassoPts.last().x(), img.y() - m_lassoPts.last().y()) >= minStep)
                m_lassoPts.append(img);
        }
        update();
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void SegCanvasWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton && m_panning) {
        m_panning = false;
        setCursor(Qt::CrossCursor);
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && m_dragging) {
        m_dragging = false;
        const QPointF img = clampToImage(imagePointForWidget(event->position()));
        m_dragCurImg = img;
        pcdv::seg::PromptRegion reg;
        bool valid = false;
        if (m_tool == SegTool::Rect) {
            const double x0 = std::min(m_dragStartImg.x(), img.x());
            const double y0 = std::min(m_dragStartImg.y(), img.y());
            const double w = std::abs(img.x() - m_dragStartImg.x());
            const double h = std::abs(img.y() - m_dragStartImg.y());
            if (w >= 4.0 && h >= 4.0) {
                reg.kind = pcdv::seg::RegionKind::Rect;
                reg.x = static_cast<float>(x0);
                reg.y = static_cast<float>(y0);
                reg.w = static_cast<float>(w);
                reg.h = static_cast<float>(h);
                valid = true;
            }
        } else if (m_tool == SegTool::Circle) {
            const double rad = std::hypot(img.x() - m_dragStartImg.x(), img.y() - m_dragStartImg.y());
            if (rad >= 4.0) {
                reg.kind = pcdv::seg::RegionKind::Circle;
                reg.cx = static_cast<float>(m_dragStartImg.x());
                reg.cy = static_cast<float>(m_dragStartImg.y());
                reg.r = static_cast<float>(rad);
                valid = true;
            }
        } else if (m_tool == SegTool::Lasso) {
            if (!m_lassoPts.isEmpty()) m_lassoPts.append(img);
            if (m_lassoPts.size() >= 3) {
                // 若首尾几乎重合则去掉尾点
                if (m_lassoPts.size() > 3 &&
                    std::hypot(m_lassoPts.last().x() - m_lassoPts.first().x(),
                               m_lassoPts.last().y() - m_lassoPts.first().y()) < 3.0)
                    m_lassoPts.removeLast();
                reg.kind = pcdv::seg::RegionKind::Lasso;
                for (const auto& pt : m_lassoPts)
                    reg.polygon.emplace_back(static_cast<float>(pt.x()), static_cast<float>(pt.y()));
                valid = reg.valid();
            }
            m_lassoPts.clear();
        }
        update();
        if (valid) emit regionRequested(reg);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void SegCanvasWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && m_frame && m_frame->valid()) {
        fitToWindow();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void SegCanvasWidget::wheelEvent(QWheelEvent* event) {
    if (!m_frame || !m_frame->valid()) {
        QWidget::wheelEvent(event);
        return;
    }
    const QPointF pos = event->position();
    const double steps = static_cast<double>(event->angleDelta().y()) / 120.0;
    if (std::abs(steps) < 1e-6) {
        event->ignore();
        return;
    }
    // 保持光标下的图像点不动
    const QPointF imgAnchor = imagePointForWidget(pos);
    const double marginX = 18.0, top = 56.0, bottom = 44.0;
    const double availW = std::max(16.0, width() - marginX * 2.0);
    const double availH = std::max(16.0, height() - top - bottom);
    const QPointF center(width() * 0.5, top + availH * 0.5);
    const double newZoom = std::clamp(m_zoom * std::pow(1.25, steps), 0.5, 16.0);
    m_zoom = newZoom;
    const double scale = m_fitScale * m_zoom;
    const double iw = m_frame->width, ih = m_frame->height;
    // 像素位置 = center + pan - half + img * scale  →  pan = pos - center + half - img * scale
    m_pan = pos - center + QPointF(iw * scale * 0.5, ih * scale * 0.5) -
            QPointF(imgAnchor.x() * scale, imgAnchor.y() * scale);
    m_transformDirty = true;
    update();
    emit viewChanged();
    event->accept();
}

void SegCanvasWidget::leaveEvent(QEvent* event) {
    if (m_hoverValid) {
        m_hoverValid = false;
        emit hoverChanged(QPointF(), false);
        update();
    }
    QWidget::leaveEvent(event);
}

}  // namespace pcdv::app
