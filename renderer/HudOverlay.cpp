#include "HudOverlay.h"

#include <QDateTime>
#include <QFontMetrics>
#include <QPainter>
#include <QPen>
#include <QVector3D>
#include <QtMath>

#include <cmath>

namespace pcdv::render {
namespace {

QColor tokenOr(const QColor& c, const QColor& fallback) {
    return (c.isValid() && c.alpha() > 0) ? c : fallback;
}

}  // namespace

HudOverlay::HudOverlay(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAutoFillBackground(false);
}

void HudOverlay::setHudText(const QString& topLeft, const QString& topRight,
                            const QString& scaleText) {
    if (m_topLeft != topLeft || m_topRight != topRight || m_scaleText != scaleText) {
        m_topLeft = topLeft;
        m_topRight = topRight;
        m_scaleText = scaleText;
        update();
    }
}

void HudOverlay::setGizmoOrientation(float yawDeg, float pitchDeg) {
    if (m_yawDeg != yawDeg || m_pitchDeg != pitchDeg) {
        m_yawDeg = yawDeg;
        m_pitchDeg = pitchDeg;
        update();
    }
}

void HudOverlay::setBusy(bool busy) {
    if (m_busy == busy) return;
    m_busy = busy;
    if (busy) m_busyStartMs = QDateTime::currentMSecsSinceEpoch();
    update();
}

void HudOverlay::setSelectionRect(const QRect& rect) {
    if (m_selection != rect) {
        m_selection = rect;
        update();
    }
}

void HudOverlay::showPickRing(const QPoint& pos, float alpha) {
    m_pickPos = pos;
    m_pickAlpha = alpha;
    update();
}

void HudOverlay::clearPickRing() {
    m_pickAlpha = 0.0f;
    update();
}

void HudOverlay::drawGizmo(QPainter& p, const QPointF& center, float radius) {
    // 由相机 yaw/pitch 构造屏幕右/上基向量，世界轴投影后得到带透视缩短的三轴指示。
    const double yaw = qDegreesToRadians(static_cast<double>(m_yawDeg));
    const double pitch = qDegreesToRadians(static_cast<double>(m_pitchDeg));
    const QVector3D right(static_cast<float>(std::cos(yaw)), 0.0f,
                          static_cast<float>(-std::sin(yaw)));
    const QVector3D forward(static_cast<float>(-std::cos(pitch) * std::sin(yaw)),
                            static_cast<float>(-std::sin(pitch)),
                            static_cast<float>(-std::cos(pitch) * std::cos(yaw)));
    const QVector3D up = QVector3D::crossProduct(right, forward);

    auto project = [&](const QVector3D& world) {
        QPointF v(static_cast<double>(QVector3D::dotProduct(world, right)),
                  -static_cast<double>(QVector3D::dotProduct(world, up)));
        const double n = std::hypot(v.x(), v.y());
        // 轴正对相机时仍保留短箭头，避免缩成一个点。
        if (n < 0.25) {
            if (n < 1e-6) return QPointF(0.0, -0.25);
            v *= 0.25 / n;
        }
        return v;
    };

    const QColor faint = tokenOr(m_style.meta, QColor(128, 138, 148));
    QColor disk = faint;
    disk.setAlpha(30);
    p.setPen(Qt::NoPen);
    p.setBrush(disk);
    p.drawEllipse(center, radius * 1.45, radius * 1.45);

    struct Axis {
        QPointF dir;
        QColor color;
        QString label;
    };
    // 加深加饱和的 XYZ 三轴色，让 Gizmo 成为真正的指路明灯。
    const QList<Axis> axes{
        {project(QVector3D(1, 0, 0)), tokenOr(m_style.gizmoX, QColor(229, 96, 79)), QStringLiteral("X")},
        {project(QVector3D(0, 1, 0)), tokenOr(m_style.gizmoY, QColor(76, 175, 109)), QStringLiteral("Y")},
        {project(QVector3D(0, 0, 1)), tokenOr(m_style.gizmoZ, QColor(42, 143, 190)), QStringLiteral("Z")},
    };

    QFont gizmoFont = p.font();
    gizmoFont.setPointSizeF(10.0);  // 放大：字母更清晰
    gizmoFont.setBold(true);
    p.setFont(gizmoFont);
    for (const Axis& a : axes) {
        const QPointF tip = center + a.dir * radius;
        QPen pen(a.color);
        pen.setWidthF(2.6);  // 加粗轴线
        pen.setCapStyle(Qt::RoundCap);
        p.setPen(pen);
        p.drawLine(center, tip);
        const QPointF perp(-a.dir.y(), a.dir.x());
        const QPointF back = tip - a.dir * 7.0;
        p.drawLine(tip, back + perp * 4.0);
        p.drawLine(tip, back - perp * 4.0);
        const QPointF labelPos = tip + a.dir * 10.0;
        p.drawText(QRectF(labelPos.x() - 8.0, labelPos.y() - 8.0, 16.0, 16.0),
                   Qt::AlignCenter, a.label);
    }
    p.setBrush(Qt::NoBrush);  // 恢复透明笔刷，避免影响后续绘制
    p.setPen(Qt::NoPen);
    p.drawEllipse(center, 2.0, 2.0);
}

void HudOverlay::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    QFont mono = p.font();
    if (!m_style.monoFamily.isEmpty()) mono.setFamily(m_style.monoFamily);
    mono.setPointSizeF(9.0);
    p.setFont(mono);

    if (!m_selection.isEmpty()) {
        p.fillRect(m_selection, tokenOr(m_style.boxFill, QColor(42, 143, 189, 38)));
        QPen pen(tokenOr(m_style.boxBorder, QColor(120, 180, 210)));
        pen.setWidth(1);
        p.setPen(pen);
        p.drawRect(m_selection.adjusted(0, 0, -1, -1));
    }

    if (m_pickAlpha > 0.0f) {
        QPen pen(tokenOr(m_style.accent, QColor(120, 180, 210)));
        pen.setWidth(2);
        p.setPen(pen);
        p.drawEllipse(m_pickPos, 6, 6);
    }

    // 忙态遮罩与 spinner 不受 HUD 可见性开关影响，保证处理中一定有反馈。
    if (m_busy) {
        const QColor veil(0, 0, 0, 110);
        p.fillRect(rect(), veil);
        const double cx = width() * 0.5;
        const double cy = height() * 0.5;
        const double r = 18.0;
        QPen track(tokenOr(m_style.meta, QColor(120, 130, 140)));
        track.setWidthF(3.0);
        p.setPen(track);
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QRectF(cx - r, cy - r, 2 * r, 2 * r));
        QPen arc(tokenOr(m_style.accent, QColor(120, 180, 210)));
        arc.setWidthF(3.0);
        arc.setCapStyle(Qt::RoundCap);
        p.setPen(arc);
        const qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - m_busyStartMs;
        const int angle =
            static_cast<int>(static_cast<double>(elapsed % 1000) * 0.36);
        p.drawArc(QRectF(cx - r, cy - r, 2 * r, 2 * r), -angle, 115 * 16);
        p.setPen(tokenOr(m_style.text, QColor(210, 216, 224)));
        QFont labelFont = p.font();
        labelFont.setPointSizeF(10.0);
        p.setFont(labelFont);
        p.drawText(QRectF(cx - 80.0, cy + r + 10.0, 160.0, 24.0), Qt::AlignCenter,
                   QStringLiteral("正在处理..."));
        p.setFont(mono);
    }

    const int w = width();
    const int h = height();

    // 空场景引导：中央引导卡（标题 + 支持格式 + 3 步上手流程 + 快捷入口），比两行散字更像成品软件。
    if (m_empty && !m_busy && m_showHud) {
        const QColor fg = tokenOr(m_style.text, QColor(210, 216, 224));
        const QColor meta = tokenOr(m_style.meta, QColor(130, 140, 150));
        const QColor accent = tokenOr(m_style.accent, QColor(120, 180, 210));
        const int cardW = qBound(280, w - 64, 600);
        const int cardH = 274;
        const QRectF card(static_cast<double>(w - cardW) * 0.5, static_cast<double>(h) * 0.5 - cardH * 0.5,
                          cardW, cardH);
        QColor bg = tokenOr(m_style.boxFill, QColor(42, 143, 189, 38));
        bg.setAlpha(24);
        QColor border = tokenOr(m_style.boxBorder, QColor(120, 180, 210));
        border.setAlpha(78);
        p.setBrush(bg);
        p.setPen(QPen(border, 1.0));
        p.drawRoundedRect(card, 8.0, 8.0);

        QFont titleFont = p.font();
        titleFont.setFamily(QFont().family());
        titleFont.setPointSizeF(15.0);
        titleFont.setWeight(QFont::DemiBold);
        p.setFont(titleFont);
        p.setPen(fg);
        p.drawText(QRectF(card.left(), card.top() + 20.0, card.width(), 30.0), Qt::AlignCenter,
                   QStringLiteral("导入点云，开始算法验证"));
        QFont subFont = titleFont;
        subFont.setPointSizeF(9.5);
        subFont.setWeight(QFont::Normal);
        p.setFont(subFont);
        p.setPen(meta);
        p.drawText(QRectF(card.left() + 20.0, card.top() + 52.0, card.width() - 40.0, 24.0),
                   Qt::AlignCenter,
                   w >= 520
                       ? QStringLiteral("拖拽文件到视口 · 或 文件 → 导入点云 · 支持 PLY / PCD / ASC / XYZ / OBJ / STL 与深度图 PNG / TIFF")
                       : QStringLiteral("拖拽文件到视口 · 或 文件 → 导入点云"));

        struct Step { const char* num; const char* title; const char* desc; };
        const Step steps[] = {
            {"1", "导入数据", "拖入点云或深度图，数据树自动分组"},
            {"2", "配置算法", "页签 2–5 选算法与后端，右侧调参"},
            {"3", "执行读结论", "执行后看判定/指标/运行对比"},
        };
        const double pad = 18.0;
        const double colW = (card.width() - pad * 2.0) / 3.0;
        const double top = card.top() + 94.0;
        for (int i = 0; i < 3; ++i) {
            const double cx = card.left() + pad + colW * i + colW * 0.5;
            QColor ring = accent;
            ring.setAlpha(58);
            p.setPen(QPen(accent, 1.2));
            p.setBrush(ring);
            p.drawEllipse(QPointF(cx, top + 13.0), 12.0, 12.0);
            QFont numFont = titleFont;
            if (!m_style.monoFamily.isEmpty()) numFont.setFamily(m_style.monoFamily);
            numFont.setPointSizeF(10.0);
            numFont.setWeight(QFont::Bold);
            p.setFont(numFont);
            p.setPen(accent);
            p.drawText(QRectF(cx - 12.0, top + 13.0 - 10.0, 24.0, 20.0), Qt::AlignCenter,
                       QString::fromLatin1(steps[i].num));

            QFont stepTitle = titleFont;
            stepTitle.setPointSizeF(10.5);
            stepTitle.setWeight(QFont::DemiBold);
            p.setFont(stepTitle);
            p.setPen(fg);
            p.drawText(QRectF(cx - colW * 0.5 + 4.0, top + 32.0, colW - 8.0, 22.0), Qt::AlignCenter,
                       QString::fromUtf8(steps[i].title));
            p.setFont(subFont);
            p.setPen(meta);
            p.drawText(QRectF(cx - colW * 0.5 + 6.0, top + 56.0, colW - 12.0, 48.0),
                       Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                       QString::fromUtf8(steps[i].desc));
        }
        QFont footFont = subFont;
        footFont.setPointSizeF(8.5);
        if (!m_style.monoFamily.isEmpty()) footFont.setFamily(m_style.monoFamily);
        p.setFont(footFont);
        p.setPen(meta.darker(108));
        p.drawText(QRectF(card.left() + 16.0, card.bottom() - 34.0, card.width() - 32.0, 22.0),
                   Qt::AlignCenter,
                   w >= 520 ? QStringLiteral("Ctrl+K 命令面板 · F1 快捷键 · F 贴合 · G 网格 · Ctrl+J AI 助手")
                            : QStringLiteral("F1 快捷键 · Ctrl+K 命令面板"));
        p.setFont(mono);
    }

    if (!m_showHud) return;
    p.setPen(tokenOr(m_style.text, QColor(190, 198, 208)));
    if (!m_topLeft.isEmpty()) p.drawText(12, 18, m_topLeft);
    if (!m_topRight.isEmpty()) {
        const int tw = p.fontMetrics().horizontalAdvance(m_topRight);
        p.drawText(w - tw - 12, 18, m_topRight);
    }

    // 左下 XYZ Gizmo（屏幕空间，与相机视角同步）：放大避免拥挤。
    drawGizmo(p, QPointF(46.0, static_cast<double>(h) - 78.0), 28.0f);

    // 左下数值比例尺：选中 1/2/5×10^n 世界长度，按真实像素长度绘制主/次刻度。
    const QColor scaleColor = tokenOr(m_style.meta, QColor(150, 160, 170));
    QPen scalePen(scaleColor);
    scalePen.setWidthF(1.0);
    p.setPen(scalePen);
    const int x = 14;
    const int y = h - 18;
    const int len = m_scalePx;
    p.drawLine(x, y, x + len, y);
    p.drawLine(x, y - 4, x, y + 4);
    p.drawLine(x + len, y - 4, x + len, y + 4);
    for (int i = 1; i < 5; ++i) {
        const int tx = x + len * i / 5;
        p.drawLine(tx, y - 2, tx, y + 2);
    }
    if (!m_scaleText.isEmpty()) p.drawText(x + len + 8, y + 4, m_scaleText);
}

}  // namespace pcdv::render
