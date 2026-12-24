#include "UiSelfCheck.h"

#include "FeatureListPanel.h"

#include "../renderer/Camera.h"
#include "../renderer/GlViewportWidget.h"
#include "../renderer/RenderObject.h"
#include "../renderer/ViewportLayoutWidget.h"

#include <QAbstractButton>
#include <QAction>
#include <QCoreApplication>
#include <QDockWidget>
#include <QEvent>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMouseEvent>
#include <QPair>
#include <QPushButton>
#include <QSize>
#include <QSlider>
#include <QSpinBox>
#include <QStringList>
#include <QWheelEvent>
#include <QWindow>
#include <SARibbonBar.h>
#include <SARibbonSystemButtonBar.h>

#include <cmath>

namespace pcdv::app {
namespace {

/** 只统计真正落到目标控件上的鼠标事件，用来判定命中/点击是否穿到了控件本身。 */
class ClickProbe : public QObject {
public:
    int presses = 0;
    int releases = 0;
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::MouseButtonPress) ++presses;
        else if (e->type() == QEvent::MouseButtonRelease) ++releases;
        return false;
    }
};

QPoint centerInWindow(QWidget* w) { return w->mapTo(w->window(), w->rect().center()); }

/**
 * 命中测试：QWidget::childAt 与 Qt 内部 pickMouseReceiver 走的是同一段
 * childAt_helper，且同样会跳过 WA_TransparentForMouseEvents 的整棵子树——
 * 因此它能如实反映"鼠标点上去会不会被这个控件吃掉"。
 */
bool hitTest(QWidget* window, QWidget* target) {
    QWidget* hit = window->childAt(centerInWindow(target));
    if (!hit) return false;
    return hit == target || target->isAncestorOf(hit);
}

/** 把鼠标事件投递给窗口的 QWindow —— 与 Windows 消息进来后 Qt 的分发路径一致。 */
void deliver(QWidget* w, QEvent::Type type, Qt::MouseButtons buttons) {
    QWidget* top = w->window();
    QWindow* wh = top ? top->windowHandle() : nullptr;
    if (!wh) return;
    const QPoint c = w->rect().center();
    QMouseEvent ev(type, QPointF(w->mapTo(top, c)), QPointF(w->mapToGlobal(c)), Qt::LeftButton,
                   buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(wh, &ev);
}

QString num(float v) { return QString::number(static_cast<double>(v), 'f', 1); }

/** 按 RibbonSetup 写入的 ribbonKey 属性找回动作 —— 不靠中文标题匹配（标题会变）。 */
QAction* actionByKey(QWidget* window, const QString& key) {
    if (key.isEmpty()) return nullptr;
    const QList<QAction*> actions = window->findChildren<QAction*>();
    for (QAction* a : actions) {
        if (a->property("ribbonKey").toString() == key) return a;
    }
    return nullptr;
}

}  // namespace

QString runUiSelfCheck(QWidget* window) {
    QStringList lines;
    int pass = 0;
    int fail = 0;
    const auto record = [&](bool ok, const QString& text) {
        lines << QStringLiteral("[%1] %2").arg(ok ? QStringLiteral("PASS") : QStringLiteral("FAIL"),
                                               text);
        if (ok) ++pass;
        else ++fail;
    };
    const auto info = [&](const QString& text) { lines << QStringLiteral("       ") + text; };

    if (!window) return QStringLiteral("FAIL 无窗口");

    auto* views = window->findChild<pcdv::render::ViewportLayoutWidget*>();
    auto* container = window->findChild<QWidget*>(QStringLiteral("viewportControls"));
    auto* viewDock = window->findChild<QDockWidget*>(QStringLiteral("viewControlDock"));
    auto* glView = views ? views->primary() : nullptr;

    {
        const qreal dpr = window->devicePixelRatioF();
        lines << QStringLiteral("== CloudSentry UI 自检 ==  窗口 %1x%2  DPR %3  %4")
                     .arg(window->width())
                     .arg(window->height())
                     .arg(QString::number(dpr, 'f', 2))
                     .arg(window->windowTitle());
    }
    record(views && glView && container && viewDock, QStringLiteral("结构 找到视口与视图侧栏"));
    if (!views || !glView || !container || !viewDock)
        return lines.join(u'\n') + QStringLiteral("\nRESULT 0 PASS 1 FAIL");

    // ---- 结构：视图/显示控制必须停靠在左侧 Dock，不得叠在 3D 视口上 ----
    {
        const QRect panelRect(container->mapTo(window, QPoint(0, 0)), container->size());
        const QRect glRect(glView->mapTo(window, QPoint(0, 0)), glView->size());
        const bool overlap = panelRect.intersects(glRect);
        record(viewDock->isVisible() && !overlap && panelRect.width() > 0 &&
                   panelRect.height() > 0 && container->isVisible(),
               QStringLiteral("结构 视图侧栏停靠 区域=%1,%2 %3x%4 与视口(%5,%6 %7x%8)重叠=%9")
                   .arg(panelRect.x())
                   .arg(panelRect.y())
                   .arg(panelRect.width())
                   .arg(panelRect.height())
                   .arg(glRect.x())
                   .arg(glRect.y())
                   .arg(glRect.width())
                   .arg(glRect.height())
                   .arg(overlap ? 1 : 0));
    }

    // ---- 结构：关键渲染控件不得被侧栏横向裁切（旧悬浮层曾把下拉/滑块切掉一半）----
    {
        const QList<QWidget*> keyControls{
            window->findChild<QWidget*>(QStringLiteral("shadingCombo")),
            window->findChild<QWidget*>(QStringLiteral("colorMapCombo")),
            window->findChild<QWidget*>(QStringLiteral("pointSizeSlider")),
            window->findChild<QWidget*>(QStringLiteral("rgbGainSlider")),
            window->findChild<QWidget*>(QStringLiteral("lodBudgetSlider")),
            window->findChild<QWidget*>(QStringLiteral("lodBudgetSpin")),
        };
        int found = 0;
        int clipped = 0;
        for (QWidget* c : keyControls) {
            if (!c) continue;
            ++found;
            const QPoint tl = c->mapTo(container, QPoint(0, 0));
            if (tl.x() < 0 || tl.x() + c->width() > container->width() + 1) ++clipped;
        }
        record(found >= 4 && clipped == 0,
               QStringLiteral("结构 渲染控件无横向裁切 控件=%1 被裁=%2 侧栏宽=%3")
                   .arg(found)
                   .arg(clipped)
                   .arg(container->width()));
    }

    // ---- 结构：Ribbon 图标尺寸必须是正方形（宽扁 = 图标被压扁的根因）----
    if (auto* bar = window->findChild<SARibbonBar*>()) {
        const QPair<QSize, QSize> sizes = bar->panelToolButtonIconSize();
        const QSize small = sizes.first;
        const QSize large = sizes.second;
        record(small.width() == small.height() && large.width() == large.height(),
               QStringLiteral("结构 Ribbon 图标 small=%1x%2 large=%3x%4（须为正方形）")
                   .arg(small.width())
                   .arg(small.height())
                   .arg(large.width())
                   .arg(large.height()));
    }

    // ---- 悬浮面板：命中 + 真实点击 + 动作副作用 ----
    const QList<QPushButton*> tools =
        container->findChildren<QPushButton*>(QStringLiteral("floatTool"));
    record(!tools.isEmpty(), QStringLiteral("结构 悬浮面板按钮 %1 个").arg(tools.size()));

    pcdv::render::Camera baseline;
    baseline.setPreset(pcdv::render::ViewPreset::Iso, Aabb{});
    baseline.orbit(-20.0f, -10.0f);  // (15,15) —— 与任何预设都不同，便于判定"确实变了"

    for (QPushButton* b : tools) {
        if (!b || !b->isVisible()) continue;
        const QString label = b->text().isEmpty() ? b->toolTip() : b->text();
        const QString key = b->property("actionKey").toString();
        const QAction* act = actionByKey(window, key);
        const bool hit = hitTest(window, b);

        glView->setCamera(baseline);
        const float yaw0 = glView->camera().yawDeg();
        const float pitch0 = glView->camera().pitchDeg();
        const bool checked0 = b->isChecked();
        const bool actionChecked0 = act ? act->isChecked() : false;

        ClickProbe probe;
        b->installEventFilter(&probe);
        deliver(b, QEvent::MouseButtonPress, Qt::LeftButton);
        deliver(b, QEvent::MouseButtonRelease, Qt::NoButton);
        b->removeEventFilter(&probe);

        const bool gotClick = probe.presses > 0 && probe.releases > 0;
        QString effect;
        bool effectOk = true;

        if (b->isCheckable()) {
            const bool toggled = b->isChecked() != checked0;
            const bool actionToggled = act && act->isChecked() != actionChecked0;
            effectOk = toggled && actionToggled;
            effect = QStringLiteral("按钮 %1→%2 / 动作 %3→%4")
                         .arg(checked0)
                         .arg(b->isChecked())
                         .arg(actionChecked0)
                         .arg(act ? act->isChecked() : false);
        } else {
            const float yaw1 = glView->camera().yawDeg();
            const float pitch1 = glView->camera().pitchDeg();
            if (label.contains(QStringLiteral("贴合"))) {
                effect = QStringLiteral("贴合：空场景不改相机（只验命中）");
            } else {
                effectOk = std::fabs(yaw1 - yaw0) > 0.01f || std::fabs(pitch1 - pitch0) > 0.01f;
                effect = QStringLiteral("相机 %1,%2 → %3,%4")
                             .arg(num(yaw0), num(pitch0), num(yaw1), num(pitch1));
            }
        }
        record(hit && gotClick && effectOk,
               QStringLiteral("悬浮 %1(%2)  命中=%3 事件=%4/%5  %6")
                   .arg(label, key)
                   .arg(hit ? 1 : 0)
                   .arg(probe.presses)
                   .arg(probe.releases)
                   .arg(effect));
    }

    // ---- 视口本体必须能收到左键（证明悬浮层没有挡住 3D 交互）----
    {
        ClickProbe probe;
        glView->installEventFilter(&probe);
        deliver(glView, QEvent::MouseButtonPress, Qt::LeftButton);
        deliver(glView, QEvent::MouseButtonRelease, Qt::NoButton);
        glView->removeEventFilter(&probe);
        record(probe.presses > 0 && probe.releases > 0,
               QStringLiteral("视口 左键事件 命中=%1 %2/%3")
                   .arg(hitTest(window, glView) ? 1 : 0)
                   .arg(probe.presses)
                   .arg(probe.releases));
    }

    // ---- 标题栏三按钮：可见 + 有图标 + 命中（不真的点，避免最小化/关闭）----
    if (auto* bar = window->findChild<SARibbonSystemButtonBar*>()) {
        struct Spec {
            QAbstractButton* btn;
            const char* name;
        };
        const Spec specs[] = {
            {bar->minimizeButton(), "最小化"},
            {bar->maximizeButton(), "最大化"},
            {bar->closeButton(), "关闭"},
        };
        for (const Spec& s : specs) {
            if (!s.btn) {
                record(false, QStringLiteral("标题栏 %1 不存在").arg(QString::fromUtf8(s.name)));
                continue;
            }
            const QSize icon = s.btn->iconSize();
            const bool ok = s.btn->isVisible() && !s.btn->icon().isNull() && s.btn->width() >= 16 &&
                            s.btn->height() >= 16 && hitTest(window, s.btn);
            record(ok, QStringLiteral("标题栏 %1  %2x%3 icon=%4x%5 命中=%6")
                           .arg(QString::fromUtf8(s.name))
                           .arg(s.btn->width())
                           .arg(s.btn->height())
                           .arg(icon.width())
                           .arg(icon.height())
                           .arg(hitTest(window, s.btn) ? 1 : 0));
        }
    }

    // ---- 3D 交互：左键拖拽应改变轨道角，滚轮应改变相机距离 ----
    {
        QWidget* top = glView->window();
        QWindow* wh = top ? top->windowHandle() : nullptr;
        const QPoint c = glView->rect().center();
        const QPoint local = glView->mapTo(top, c);
        const QPoint global = glView->mapToGlobal(c);

        const float yaw0 = glView->camera().yawDeg();
        const float pitch0 = glView->camera().pitchDeg();
        if (wh) {
            QMouseEvent press(QEvent::MouseButtonPress, QPointF(local), QPointF(global),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(wh, &press);
            QMouseEvent move(QEvent::MouseMove, QPointF(local + QPoint(80, 0)),
                             QPointF(global + QPoint(80, 0)), Qt::LeftButton, Qt::LeftButton,
                             Qt::NoModifier);
            QCoreApplication::sendEvent(wh, &move);
            QMouseEvent release(QEvent::MouseButtonRelease, QPointF(local + QPoint(80, 0)),
                                QPointF(global + QPoint(80, 0)), Qt::LeftButton, Qt::NoButton,
                                Qt::NoModifier);
            QCoreApplication::sendEvent(wh, &release);
        }
        const float yaw1 = glView->camera().yawDeg();
        const float pitch1 = glView->camera().pitchDeg();
        record(std::fabs(yaw1 - yaw0) > 0.5f || std::fabs(pitch1 - pitch0) > 0.5f,
               QStringLiteral("交互 左键拖拽轨道 yaw %1→%2 pitch %3→%4")
                   .arg(num(yaw0), num(yaw1), num(pitch0), num(pitch1)));

        const float dist0 = glView->camera().distance();
        if (wh) {
            QWheelEvent wheel(QPointF(local), QPointF(global), QPoint(), QPoint(0, 120),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(wh, &wheel);
        }
        const float dist1 = glView->camera().distance();
        record(std::fabs(dist1 - dist0) > 1e-3f,
               QStringLiteral("交互 滚轮缩放 distance %1→%2").arg(num(dist0), num(dist1)));
    }

    // ---- 渲染参数即时生效：拖滑块后必须马上重绘，不需要再点一下视口 ----
    {
        QSlider* sizeSlider = window->findChild<QSlider*>(QStringLiteral("pointSizeSlider"));
        pcdv::render::RenderObject* obj = glView->object();
        // 空场景没有渲染对象，但"改参数是否请求重绘"照样可验——只跳过对象字段的核对。
        if (!sizeSlider) {
            record(false, QStringLiteral("渲染 找不到点大小滑块"));
        } else {
            // QOpenGLWidget 只在收到 UpdateRequest 时重绘；这里统计事件数即可判定
            // "改参数是否请求了重绘"，不用真的等出帧。
            struct RepaintProbe : QObject {
                int count = 0;
                bool eventFilter(QObject* watched, QEvent* event) override {
                    if (event->type() == QEvent::UpdateRequest) ++count;
                    return QObject::eventFilter(watched, event);
                }
            } probe;
            QWidget* topWindow = glView->window();
            topWindow->installEventFilter(&probe);
            // 先抽干上一批事件，别把之前的 UpdateRequest 算进来。
            QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
            probe.count = 0;

            const int before = sizeSlider->value();
            const int target = before < sizeSlider->maximum() ? sizeSlider->maximum()
                                                              : sizeSlider->minimum();
            sizeSlider->setValue(target);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);

            const float applied = obj ? obj->pointSize : static_cast<float>(target);
            const bool appliedOk =
                !obj || std::fabs(applied - static_cast<float>(target)) < 0.01f;
            topWindow->removeEventFilter(&probe);
            record(probe.count > 0 && appliedOk,
                   QStringLiteral("渲染 点大小即时生效 值 %1→%2 对象=%3 重绘请求=%4")
                       .arg(before)
                       .arg(target)
                       .arg(obj ? num(applied) : QStringLiteral("空场景"))
                       .arg(probe.count));
            sizeSlider->setValue(before);  // 还原，别污染截图
        }
    }

    // ---- 法线线段 / LOD 点预算：两个曾"发了信号没人接"的控件 ----
    {
        // 法线：点「开」后应产出线段顶点（点云无法线时按局部邻域拟合）。
        QPushButton* normalsOn = nullptr;
        QPushButton* normalsOff = nullptr;
        for (QPushButton* b : window->findChildren<QPushButton*>(QStringLiteral("segmented"))) {
            if (b->text() == QStringLiteral("开")) normalsOn = b;
            if (b->text() == QStringLiteral("关")) normalsOff = b;
        }
        pcdv::render::RenderObject* obj = glView->object();
        if (normalsOn && obj) {
            normalsOn->click();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
            const size_t segs = obj->normalSegments().size() / 6;
            record(segs > 0,
                   QStringLiteral("法线 开关接线 线段=%1 命中=%2")
                       .arg(segs)
                       .arg(hitTest(window, normalsOn) ? 1 : 0));
            if (normalsOff && !qEnvironmentVariableIsSet("PCDV_KEEP_NORMALS")) normalsOff->click();  // 关回去，别让截图里多一堆线
        }
        // 空场景没有点云，没有线段可验；此时只走一遍点击、不记断言（不假装通过）。

        // LOD 点预算：数字框改值应落到视口引擎上，并夹在缓冲区容量内。
        QSpinBox* lodSpin = window->findChild<QSpinBox*>(QStringLiteral("lodBudgetSpin"));
        if (lodSpin) {
            const int before = lodSpin->value();
            lodSpin->setValue(2);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
            const uint32_t budget = glView->pointBudget();
            record(budget == 2000000u,
                   QStringLiteral("LOD 预算接线 值 %1M→2M 引擎=%2 点")
                       .arg(before)
                       .arg(budget));
            lodSpin->setValue(before);
        } else {
            record(false, QStringLiteral("LOD 找不到点预算输入框"));
        }
    }

    // ---- 迭代 5：点云测量「特征识别」——Ribbon 动作 + 特征列表 Dock + 表解析 ----
    {
        auto* featureDock = window->findChild<QDockWidget*>(QStringLiteral("featureListDock"));
        auto* featurePanel = window->findChild<FeatureListPanel*>(QStringLiteral("featureListPanel"));
        const bool structOk = featureDock && featurePanel && featurePanel->columnCount() == 4 &&
                              featurePanel->rowCount() == 0 && !featurePanel->emptyText().isEmpty() &&
                              !featurePanel->detailText().isEmpty() && featureDock->isHidden();
        record(structOk,
               QStringLiteral("特征 列表 Dock 结构 停靠=%1 列=%2 空态=%3 默认隐藏=%4")
                   .arg(featureDock ? 1 : 0)
                   .arg(featurePanel ? featurePanel->columnCount() : 0)
                   .arg(featurePanel ? (featurePanel->emptyText().isEmpty() ? 0 : 1) : 0)
                   .arg(featureDock && featureDock->isHidden() ? 1 : 0));

        const QStringList keys{QStringLiteral("measure.features"), QStringLiteral("measure.reverse"),
                               QStringLiteral("measure.featureList"),
                               QStringLiteral("measure.stepExport")};
        int foundKeys = 0;
        int enabledKeys = 0;
        QAction* listToggle = nullptr;
        for (const QString& k : keys) {
            QAction* a = actionByKey(window, k);
            if (!a) continue;
            ++foundKeys;
            if (a->isEnabled()) ++enabledKeys;
            if (k == QStringLiteral("measure.featureList")) listToggle = a;
        }
        const bool actionsOk = foundKeys == keys.size() && enabledKeys == keys.size() &&
                               listToggle && listToggle->isCheckable() && featureDock;
        bool toggleOk = false;
        if (actionsOk) {
            const bool beforeVisible = featureDock->isVisible();
            listToggle->trigger();
            const bool shown = featureDock->isVisible() && listToggle->isChecked();
            listToggle->trigger();
            const bool hidden = !featureDock->isVisible() && !listToggle->isChecked();
            toggleOk = shown && hidden && !beforeVisible;
        }
        record(actionsOk && toggleOk,
               QStringLiteral("特征 Ribbon 动作 命中=%1/%2 可用=%3 列表开关联动=%4")
                   .arg(foundKeys).arg(keys.size()).arg(enabledKeys)
                   .arg(toggleOk ? QStringLiteral("显示/隐藏") : QStringLiteral("失效")));

        bool parseOk = false;
        QString parseDetail;
        if (featurePanel) {
            QJsonObject f0{{QStringLiteral("id"), 1}, {QStringLiteral("label"), 3},
                           {QStringLiteral("type"), QStringLiteral("plane")},
                           {QStringLiteral("points"), 1200},
                           {QStringLiteral("axis"), QJsonArray{0.0, 0.0, 1.0}},
                           {QStringLiteral("offset"), 12.5},
                           {QStringLiteral("rms"), 0.021},
                           {QStringLiteral("confidence"), 0.64},
                           {QStringLiteral("dl_support"), 0.71}};
            QJsonObject f1{{QStringLiteral("id"), 2}, {QStringLiteral("label"), 4},
                           {QStringLiteral("type"), QStringLiteral("cylinder")},
                           {QStringLiteral("hole"), true},
                           {QStringLiteral("points"), 320},
                           {QStringLiteral("radius"), 3.2},
                           {QStringLiteral("diameter"), 6.4},
                           {QStringLiteral("height"), 14.0},
                           {QStringLiteral("axis"), QJsonArray{1.0, 0.0, 0.0}},
                           {QStringLiteral("rms"), 0.035},
                           {QStringLiteral("confidence"), 0.48},
                           {QStringLiteral("dl_support"), 0.30}};
            QJsonObject data{{QStringLiteral("features"), QJsonArray{f0, f1}},
                             {QStringLiteral("source"), QStringLiteral("classic+dl")},
                             {QStringLiteral("dl_used"), true},
                             {QStringLiteral("dl_completed_points"), 42}};
            QJsonObject metrics{{QStringLiteral("algorithm_id"), QStringLiteral("measure.feature-extract")},
                                {QStringLiteral("device"), QJsonObject{{QStringLiteral("backend"), QStringLiteral("ort")},
                                                                       {QStringLiteral("device"), QStringLiteral("cpu")}}},
                                {QStringLiteral("data"), data},
                                {QStringLiteral("metrics"), QJsonArray{
                                    QJsonObject{{QStringLiteral("key"), QStringLiteral("coverage")}, {QStringLiteral("value"), 0.8}},
                                    QJsonObject{{QStringLiteral("key"), QStringLiteral("mean_confidence")}, {QStringLiteral("value"), 0.56}},
                                    QJsonObject{{QStringLiteral("key"), QStringLiteral("root_rms")}, {QStringLiteral("value"), 0.027}},
                                    QJsonObject{{QStringLiteral("key"), QStringLiteral("elapsed_ms")}, {QStringLiteral("value"), 1530.0}}}}};
            const bool filled = featurePanel->setResult(QStringLiteral("synthetic"), metrics);
            const bool rowsOk = filled && featurePanel->rowCount() == 2 &&
                                featurePanel->typeText(0) == QStringLiteral("平面") &&
                                featurePanel->typeText(1) == QStringLiteral("圆孔") &&
                                featurePanel->geometryText(0).contains(QStringLiteral("偏置")) &&
                                featurePanel->geometryText(1).contains(QStringLiteral("Ø6.40")) &&
                                featurePanel->labelAt(1) == 4 &&
                                featurePanel->summaryText().contains(QStringLiteral("特征 2")) &&
                                featurePanel->summaryText().contains(QStringLiteral("圆孔 1")) &&
                                featurePanel->summaryText().contains(QStringLiteral("归属 80.0%")) &&
                                featurePanel->summaryText().contains(QStringLiteral("DL classic+dl")) &&
                                featurePanel->summaryText().contains(QStringLiteral("边界补全 42 点"));
            bool selectOk = false;
            if (rowsOk) {
                featurePanel->selectRow(1);
                const bool on = featurePanel->selectedLabel() == 4 &&
                                featurePanel->detailText().contains(QStringLiteral("Ø6.40")) &&
                                featurePanel->detailText().contains(QStringLiteral("DL 一致 30%"));
                featurePanel->selectRow(-1);
                const bool off = featurePanel->selectedLabel() == 0;
                selectOk = on && off;
            }
            featurePanel->clear();
            const bool cleared = featurePanel->rowCount() == 0 && !featurePanel->emptyText().isEmpty() &&
                                 featurePanel->selectedLabel() == 0;
            parseOk = rowsOk && selectOk && cleared;
            parseDetail = QStringLiteral("行=%1 摘要=%2 选中/详情=%3 清空=%4")
                              .arg(featurePanel->rowCount())
                              .arg(rowsOk ? QStringLiteral("命中") : QStringLiteral("不符"))
                              .arg(selectOk ? QStringLiteral("命中") : QStringLiteral("不符"))
                              .arg(cleared ? 1 : 0);
        }
        record(parseOk, QStringLiteral("特征 表解析（类型/几何/置信/摘要） %1").arg(parseDetail));
    }

    // 自检会反复改相机做副作用判定；结束时把视图还原到"贴合"，别让测试污染截图。
    glView->fitToBounds();

    lines << QStringLiteral("RESULT %1 PASS %2 FAIL").arg(pass).arg(fail);
    return lines.join(u'\n');
}

}  // namespace pcdv::app
