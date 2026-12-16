#include "ViewportLayoutWidget.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace pcdv::render {

ViewportLayoutWidget::ViewportLayoutWidget(QWidget* parent) : QWidget(parent) {
    for (int i = 0; i < 4; ++i) m_views.append(new GlViewportWidget(this));

    m_left = new QSplitter(Qt::Vertical, this);
    m_right = new QSplitter(Qt::Vertical, this);
    m_left->addWidget(m_views[0]);
    m_left->addWidget(m_views[2]);
    m_right->addWidget(m_views[1]);
    m_right->addWidget(m_views[3]);
    m_root = new QSplitter(Qt::Horizontal, this);
    m_root->addWidget(m_left);
    m_root->addWidget(m_right);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_root);

    // 右上角悬浮布局切换（放在色标条左侧，避免遮挡刻度文字）。
    m_layoutSwitch = new QWidget(this);
    m_layoutSwitch->setObjectName(QStringLiteral("layoutSwitchBox"));
    m_layoutSwitch->setAttribute(Qt::WA_NoSystemBackground, true);
    auto* switchLayout = new QHBoxLayout(m_layoutSwitch);
    switchLayout->setContentsMargins(4, 3, 4, 3);
    switchLayout->setSpacing(3);
    const QList<std::pair<ViewportLayout, QString>> modes{
        {ViewportLayout::Single, QStringLiteral("单")},
        {ViewportLayout::Split, QStringLiteral("双")},
        {ViewportLayout::Quad, QStringLiteral("四")},
    };
    for (const auto& item : modes) {
        auto* btn = new QPushButton(item.second, m_layoutSwitch);
        btn->setCheckable(true);
        btn->setAutoExclusive(true);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setProperty("pcdvLayoutMode", static_cast<int>(item.first));
        btn->setToolTip(item.first == ViewportLayout::Single ? QStringLiteral("单视口")
                        : item.first == ViewportLayout::Split ? QStringLiteral("双视口")
                                                              : QStringLiteral("四视口"));
        switchLayout->addWidget(btn);
        connect(btn, &QPushButton::clicked, this, [this, mode = item.first]() {
            setLayoutMode(mode);
        });
    }
    updateLayoutSwitchStyle();

    // 深度图二维叠加层：覆盖整个布局区，选择深度图实体时显示、选回点云时隐藏。
    m_depthView = new DepthImageView(this);
    m_depthView->setVisible(false);
    m_root->installEventFilter(this);

    for (GlViewportWidget* v : m_views) {
        connect(v, &GlViewportWidget::cameraChanged, this,
                &ViewportLayoutWidget::onCameraChanged);
        connect(v, &GlViewportWidget::fpsChanged, this,
                &ViewportLayoutWidget::fpsChanged);
        connect(v, &GlViewportWidget::pointPicked, this,
                &ViewportLayoutWidget::pointPicked);
        connect(v, &GlViewportWidget::cursorWorldChanged, this,
                &ViewportLayoutWidget::cursorWorldChanged);
    }
    setLayoutMode(ViewportLayout::Single);
}

void ViewportLayoutWidget::updateLayoutSwitchStyle() {
    if (!m_layoutSwitch) return;
    const QColor c = m_accent.isValid() ? m_accent : QColor(120, 180, 210);
    const QString accent = QStringLiteral("rgba(%1,%2,%3,230)")
                               .arg(c.red()).arg(c.green()).arg(c.blue());
    const QString accentHover = QStringLiteral("rgba(%1,%2,%3,255)")
                                    .arg(qMin(255, c.red() + 26))
                                    .arg(qMin(255, c.green() + 26))
                                    .arg(qMin(255, c.blue() + 26));
    // 深灰圆角分段底框：整条底框比视口亮一档，未选中项用 1px 亮边勾出轮廓，
    // 选中项 accent 实底白字。之前边框 alpha 只有 110，在深色视口上几乎看不见。
    m_layoutSwitch->setStyleSheet(QStringLiteral(
        "QWidget#layoutSwitchBox { background: rgba(26,30,35,235); "
        "border: 1px solid rgba(96,104,114,190); border-radius: 5px; }"
        "QPushButton { background: transparent; color: #D2DAE2; "
        "border: 1px solid rgba(120,130,140,120); border-radius: 4px; "
        "padding: 3px 9px; font-size: 12px; font-weight: 500; min-width: 22px; }"
        "QPushButton:hover { background: rgba(56,64,74,230); color: #FFFFFF; "
        "border-color: rgba(150,162,176,200); }"
        "QPushButton:checked { background: %1; color: #FFFFFF; "
        "border-color: %1; font-weight: 600; }"
        "QPushButton:checked:hover { background: %2; border-color: %2; }")
                                    .arg(accent, accentHover));
}

bool ViewportLayoutWidget::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_root && (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
        syncDepthOverlay();
    }
    return QWidget::eventFilter(watched, event);
}

void ViewportLayoutWidget::syncDepthOverlay() {
    if (!m_depthView) return;
    if (m_depthView->isVisible()) {
        m_depthView->setGeometry(rect());
        m_depthView->raise();
        if (m_layoutSwitch) m_layoutSwitch->raise();
    }
}

void ViewportLayoutWidget::setDepthImage(std::shared_ptr<pcdv::DepthImage> image,
                                         const QString& title) {
    if (!m_depthView) return;
    if (!image) {
        m_depthView->setVisible(false);
        m_depthView->clearImage();
        return;
    }
    m_depthView->setImage(std::move(image), title);
    m_depthView->setGeometry(rect());
    m_depthView->setVisible(true);
    m_depthView->raise();
    if (m_layoutSwitch) m_layoutSwitch->raise();
}

void ViewportLayoutWidget::setDepthPseudoColor(bool on) {
    if (m_depthView) m_depthView->setPseudoColor(on);
}

void ViewportLayoutWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    syncDepthOverlay();
    if (!m_layoutSwitch) return;
    const int sw = m_layoutSwitch->sizeHint().width();
    // 88px 为 ColorRulerWidget::sizeHint().width()，额外留 8px 间距。
    const int x = std::max(4, width() - 96 - sw - 8);
    m_layoutSwitch->move(x, 8);
    m_layoutSwitch->raise();
}

void ViewportLayoutWidget::setLayoutMode(ViewportLayout mode) {
    m_mode = mode;
    const bool split = mode != ViewportLayout::Single;
    const bool quad = mode == ViewportLayout::Quad;
    m_views[1]->setVisible(split);
    m_views[2]->setVisible(quad);
    m_views[3]->setVisible(quad);
    m_left->setSizes(quad ? QList<int>{1, 1} : QList<int>{1, 0});
    m_right->setSizes(quad ? QList<int>{1, 1} : QList<int>{1, 0});
    m_root->setSizes(split ? QList<int>{1, 1} : QList<int>{1, 0});
    if (m_layoutSwitch) {
        for (QPushButton* btn : m_layoutSwitch->findChildren<QPushButton*>()) {
            btn->setChecked(btn->property("pcdvLayoutMode").toInt() == static_cast<int>(mode));
        }
        m_layoutSwitch->raise();
    }
}

void ViewportLayoutWidget::setObject(RenderObject* object) {
    for (GlViewportWidget* v : m_views) v->setObject(object);
}

void ViewportLayoutWidget::setBackground(ViewportBackground bg) {
    for (GlViewportWidget* v : m_views) v->setBackground(bg);
}

void ViewportLayoutWidget::setShowGrid(bool on) {
    for (GlViewportWidget* v : m_views) v->setShowGrid(on);
}

void ViewportLayoutWidget::setShowAxes(bool on) {
    for (GlViewportWidget* v : m_views) v->setShowAxes(on);
}

void ViewportLayoutWidget::setHudVisible(bool on) {
    for (GlViewportWidget* v : m_views) v->setHudVisible(on);
}

void ViewportLayoutWidget::applyHudStyle(const HudStyle& style) {
    if (style.accent.isValid() && style.accent.alpha() > 0) m_accent = style.accent;
    updateLayoutSwitchStyle();
    for (GlViewportWidget* v : m_views) v->applyHudStyle(style);
}

void ViewportLayoutWidget::applyRendererPalette(const RendererPalette& palette) {
    for (GlViewportWidget* v : m_views) v->applyRendererPalette(palette);
}

void ViewportLayoutWidget::setCameraLinked(bool linked) {
    for (GlViewportWidget* v : m_views) v->setCameraLinked(linked);
}

void ViewportLayoutWidget::setBusy(bool busy) {
    for (GlViewportWidget* v : m_views) v->setBusy(busy);
}

void ViewportLayoutWidget::applyPreset(ViewPreset preset) {
    if (!m_views.isEmpty()) m_views.first()->applyPreset(preset);
    onCameraChanged();
}

void ViewportLayoutWidget::fitAll() {
    if (!m_views.isEmpty()) m_views.first()->fitToBounds();
    onCameraChanged();
}

void ViewportLayoutWidget::onCameraChanged() {
    if (m_syncing) return;
    auto* source = qobject_cast<GlViewportWidget*>(sender());
    if (!source) return;
    if (!source->cameraLinked()) return;
    m_syncing = true;
    for (GlViewportWidget* v : m_views) {
        if (v != source) v->setCamera(source->camera());
    }
    m_syncing = false;
}

}  // namespace pcdv::render
