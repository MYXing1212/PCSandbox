#include "UiSelfCheck.h"

#include "AiAssistantPanel.h"
#include "AlgorithmParamForm.h"
#include "DBTreeWidget.h"
#include "FeatureListPanel.h"
#include "MetricsPanel.h"
#include "MainWindow.h"
#include "SceneDocument.h"
#include "SegCanvasWidget.h"
#include "SegmentationPageController.h"
#include "SegmentationPanel.h"
#include "ShortcutsPanel.h"
#include "ToastHost.h"
#include "WorkContextBar.h"

#include "../algo_sdk/ProviderRegistry.h"
#include "../common/PointCloud.h"
#include "../renderer/Camera.h"
#include "../renderer/GlViewportWidget.h"
#include "../renderer/RenderObject.h"
#include "../renderer/ViewportLayoutWidget.h"
#include "../inference/SegOnnxRunner.h"

#include <QAbstractButton>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QImage>
#include <QItemSelectionModel>
#include <QJsonObject>
#include <QTreeWidget>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QMouseEvent>
#include <QPair>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSize>
#include <QSlider>
#include <QSpinBox>
#include <QStringList>
#include <QThread>
#include <QWheelEvent>
#include <QWindow>
#include <SARibbonBar.h>
#include <SARibbonSystemButtonBar.h>

#include <cmath>
#include <functional>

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

    // ---- v1.5：AI 助手面板（Dock 结构 / 会话与配置控件 / 脚本化内核工具调用 / 写操作审批）----
    {
        auto* aiDock = window->findChild<QDockWidget*>(QStringLiteral("aiAssistantDock"));
        auto* aiPanel = window->findChild<AiAssistantPanel*>(QStringLiteral("aiAssistantPanel"));
        QAction* aiToggle = actionByKey(window, QStringLiteral("ai.assistant"));
        const bool widgetOk =
            window->findChild<QComboBox*>(QStringLiteral("aiSessionCombo")) &&
            window->findChild<QPlainTextEdit*>(QStringLiteral("aiInput")) &&
            window->findChild<QPushButton*>(QStringLiteral("aiSendBtn")) &&
            window->findChild<QPushButton*>(QStringLiteral("aiConfigBtn")) &&
            window->findChild<QWidget*>(QStringLiteral("aiConfigPanel")) &&
            window->findChild<QLineEdit*>(QStringLiteral("aiBaseUrlEdit")) &&
            window->findChild<QLineEdit*>(QStringLiteral("aiModelEdit")) &&
            window->findChild<QLineEdit*>(QStringLiteral("aiKeyEdit")) &&
            window->findChild<QCheckBox*>(QStringLiteral("aiVisionCheck")) &&
            window->findChild<QPushButton*>(QStringLiteral("aiTestBtn")) &&
            window->findChild<QPushButton*>(QStringLiteral("aiSaveBtn")) &&
            window->findChild<QPushButton*>(QStringLiteral("aiResetKeyBtn")) &&
            window->findChild<QWidget*>(QStringLiteral("aiApprovalBar")) &&
            window->findChild<QPushButton*>(QStringLiteral("aiApproveBtn")) &&
            window->findChild<QPushButton*>(QStringLiteral("aiRejectBtn"));
        const bool structOk = aiDock && aiPanel && aiToggle && aiToggle->isCheckable() &&
                              aiToggle->isEnabled() && aiDock->isHidden() && !aiToggle->isChecked() && widgetOk;
        record(structOk,
               QStringLiteral("AI 助手 Dock 结构 停靠=%1 默认隐藏=%2 配置/审批控件=%3 动作=%4")
                   .arg(aiDock ? 1 : 0)
                   .arg(aiDock && aiDock->isHidden() ? 1 : 0)
                   .arg(widgetOk ? 1 : 0)
                   .arg(aiToggle ? 1 : 0));

        bool toggleOk = false;
        bool bridgeOk = false;
        bool chatOk = false;
        bool uiToolOk = false;
        bool approvalOk = false;
        bool captureOk = false;
        QString detail;
        if (aiDock && aiPanel && aiToggle) {
            // 脚本化内核响应（PCDV_AI_MOCK_FILE）：1) 读工作区 → 回答；2) ui_action 改界面；3) 写操作待审批。
            const QString mockPath =
                QDir::cleanPath(QDir(QCoreApplication::applicationDirPath())
                                    .absoluteFilePath(QStringLiteral("../ai/_uitest_mock.json")));
            QDir().mkpath(QFileInfo(mockPath).absolutePath());
            QFile mf(mockPath);
            if (mf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                const QJsonArray script{
                    QJsonObject{{QStringLiteral("role"), QStringLiteral("assistant")}, {QStringLiteral("content"), QString()},
                                {QStringLiteral("tool_calls"), QJsonArray{QJsonObject{
                                    {QStringLiteral("id"), QStringLiteral("u1")},
                                    {QStringLiteral("name"), QStringLiteral("workspace_text")},
                                    {QStringLiteral("arguments"), QJsonObject{}}}}}},
                    QJsonObject{{QStringLiteral("role"), QStringLiteral("assistant")},
                                {QStringLiteral("content"), QStringLiteral("工作区上下文已读取，当前页签为文件。")}},
                    QJsonObject{{QStringLiteral("role"), QStringLiteral("assistant")}, {QStringLiteral("content"), QString()},
                                {QStringLiteral("tool_calls"), QJsonArray{QJsonObject{
                                    {QStringLiteral("id"), QStringLiteral("u2")},
                                    {QStringLiteral("name"), QStringLiteral("ui_action")},
                                    {QStringLiteral("arguments"), QJsonObject{{QStringLiteral("key"), QStringLiteral("view.grid")}}}}}}},
                    QJsonObject{{QStringLiteral("role"), QStringLiteral("assistant")},
                                {QStringLiteral("content"), QStringLiteral("已切换网格显示。")}},
                    QJsonObject{{QStringLiteral("role"), QStringLiteral("assistant")}, {QStringLiteral("content"), QString()},
                                {QStringLiteral("tool_calls"), QJsonArray{QJsonObject{
                                    {QStringLiteral("id"), QStringLiteral("u3")},
                                    {QStringLiteral("name"), QStringLiteral("create_skill")},
                                    {QStringLiteral("arguments"), QJsonObject{
                                        {QStringLiteral("name"), QStringLiteral("uitest-forbidden")},
                                        {QStringLiteral("description"), QStringLiteral("不应被创建")}}}}}}},
                    QJsonObject{{QStringLiteral("role"), QStringLiteral("assistant")},
                                {QStringLiteral("content"), QStringLiteral("已取消该写操作。")}},
                    QJsonObject{{QStringLiteral("role"), QStringLiteral("assistant")}, {QStringLiteral("content"), QString()},
                                {QStringLiteral("tool_calls"), QJsonArray{QJsonObject{
                                    {QStringLiteral("id"), QStringLiteral("u4")},
                                    {QStringLiteral("name"), QStringLiteral("ui_capture_view")},
                                    {QStringLiteral("arguments"), QJsonObject{{QStringLiteral("label"), QStringLiteral("uitest")}}}}}}},
                    QJsonObject{{QStringLiteral("role"), QStringLiteral("assistant")},
                                {QStringLiteral("content"), QStringLiteral("已抓取当前视口截图。")}},
                };
                mf.write(QJsonDocument(script).toJson(QJsonDocument::Compact));
                mf.close();
            }
            qputenv("PCDV_AI_MOCK_FILE", mockPath.toUtf8());

            const auto waitUntil = [&](const std::function<bool()>& pred, int timeoutMs) {
                QElapsedTimer t;
                t.start();
                while (!pred() && t.elapsed() < timeoutMs) {
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
                    QThread::msleep(15);
                }
                return pred();
            };

            // 开关联动（首次打开时惰性启动内核桥）
            aiToggle->trigger();
            const bool shown = aiDock->isVisible() && aiToggle->isChecked();
            aiToggle->trigger();
            const bool hidden = !aiDock->isVisible() && !aiToggle->isChecked();
            toggleOk = shown && hidden;

            aiToggle->trigger();  // 重新打开做内核测试
            bridgeOk = waitUntil([&] { return aiPanel->bridgeReady(); }, 20000);
            const bool statusOk = bridgeOk && aiPanel->statusText().contains(QStringLiteral("脚本化测试"));

            if (bridgeOk) {
                aiPanel->sendMessage(QStringLiteral("当前状态？"));
                const bool answered = waitUntil([&] {
                    return !aiPanel->isBusy() &&
                           aiPanel->transcriptText().contains(QStringLiteral("当前页签为文件"));
                }, 20000);
                const QString tr = aiPanel->transcriptText();
                chatOk = answered && statusOk &&
                         tr.contains(QStringLiteral("已读取工作区上下文")) &&
                         tr.contains(QStringLiteral("当前页签为文件"));

                bool gridBefore = false;
                if (QAction* g = actionByKey(window, QStringLiteral("view.grid"))) gridBefore = g->isChecked();
                aiPanel->sendMessage(QStringLiteral("切换网格"));
                const bool uiAnswered = waitUntil([&] {
                    return !aiPanel->isBusy() &&
                           aiPanel->transcriptText().contains(QStringLiteral("已切换网格显示"));
                }, 20000);
                QAction* g = actionByKey(window, QStringLiteral("view.grid"));
                const bool flipped = g && g->isChecked() != gridBefore;
                if (flipped) g->trigger();  // 还原网格开关
                uiToolOk = uiAnswered && flipped;

                aiPanel->sendMessage(QStringLiteral("建一个技能"));
                const bool pending = waitUntil([&] { return aiPanel->hasPendingApproval(); }, 20000);
                auto* bar = window->findChild<QWidget*>(QStringLiteral("aiApprovalBar"));
                auto* barLabel = window->findChild<QLabel*>(QStringLiteral("aiApprovalLabel"));
                const bool barOk = pending && bar && bar->isVisible() && barLabel &&
                                   barLabel->text().contains(QStringLiteral("写操作需批准")) &&
                                   barLabel->text().contains(QStringLiteral("create_skill"));
                if (pending) aiPanel->approvePending(false);
                const bool finished = waitUntil([&] {
                    return !aiPanel->isBusy() &&
                           aiPanel->transcriptText().contains(QStringLiteral("已取消该写操作"));
                }, 20000);
                approvalOk = barOk && finished &&
                             !QDir(QStringLiteral("skills/uitest-forbidden")).exists() &&
                             aiPanel->transcriptText().contains(QStringLiteral("USER_REJECTED")) &&
                             !aiPanel->hasPendingApproval();
                aiPanel->sendMessage(QStringLiteral("截个图"));
                const bool captured = waitUntil([&] {
                    return !aiPanel->isBusy() &&
                           aiPanel->transcriptText().contains(QStringLiteral("已抓取视口截图"));
                }, 20000);
                const QString shotsDir =
                    QDir::cleanPath(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("../ai/shots")));
                const QStringList shots = QDir(shotsDir).entryList({QStringLiteral("uitest_*.png")}, QDir::Files);
                captureOk = captured && !shots.isEmpty();
                for (const QString& f : shots) QFile::remove(shotsDir + QLatin1Char('/') + f);
                detail = QStringLiteral("就绪=%1 对话=%2 界面工具=%3 审批=%4 抓图=%5")
                             .arg(bridgeOk ? 1 : 0).arg(chatOk ? 1 : 0).arg(uiToolOk ? 1 : 0)
                             .arg(approvalOk ? 1 : 0).arg(captureOk ? 1 : 0);
            }
            aiToggle->trigger();  // 收起
            qputenv("PCDV_AI_MOCK_FILE", QByteArray());
            QFile::remove(mockPath);
            if (!chatOk) {
                detail += QStringLiteral(" | status=%1 | tr=%2")
                              .arg(aiPanel->statusText().left(60),
                                   aiPanel->transcriptText().right(160).simplified());
            }
        }
        record(toggleOk, QStringLiteral("AI 助手 开关联动 显示/隐藏=%1")
                             .arg(toggleOk ? QStringLiteral("正常") : QStringLiteral("失效")));
        record(bridgeOk && chatOk, QStringLiteral("AI 助手 内核桥与工具对话（mock 响应） %1").arg(detail));
        record(uiToolOk, QStringLiteral("AI 助手 界面工具执行 ui_action→view.grid 生效"));
        record(approvalOk, QStringLiteral("AI 助手 写操作审批 拒绝后不落盘且对话继续"));
        record(captureOk, QStringLiteral("AI 助手 界面工具 ui_capture_view 抓取整窗截图"));
    }

    // ---- v1.6：工业级工作台打磨（上下文条 / 数据树筛选与显隐 / 指标四列表 / 参数重置 / 帮助浮层 / Toast）----
    {
        // A. 工作上下文条：常驻显示数据集 / 算法 / 后端 / 单位；切页签随动。
        auto* ctxBar = window->findChild<WorkContextBar*>(QStringLiteral("workContextBar"));
        auto* ribbonBar = window->findChild<SARibbonBar*>();
        bool ctxOk = false;
        QString ctxDetail;
        if (ctxBar && ribbonBar) {
            const bool base = ctxBar->height() > 0 && ctxBar->height() <= 34 &&
                              !ctxBar->datasetText().isEmpty() && !ctxBar->backendText().isEmpty() &&
                              ctxBar->unitsText().contains(QStringLiteral("mm")) &&
                              ctxBar->algorithmText().contains(QStringLiteral("文件"));
            ribbonBar->setCurrentIndex(4);
            for (int i = 0; i < 8; ++i) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
                QThread::msleep(15);
            }
            const bool switched = ctxBar->algorithmText().contains(QStringLiteral("点云测量"));
            ribbonBar->setCurrentIndex(0);
            for (int i = 0; i < 8; ++i) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
                QThread::msleep(15);
            }
            ctxOk = base && switched;
            ctxDetail = QStringLiteral("高=%1 数据集=%2 算法=%3 后端=%4 切页签=%5")
                            .arg(ctxBar->height())
                            .arg(ctxBar->datasetText().isEmpty() ? 0 : 1)
                            .arg(switched ? 1 : 0)
                            .arg(ctxBar->backendText().isEmpty() ? 0 : 1)
                            .arg(switched ? QStringLiteral("随动") : QStringLiteral("未动"));
        }
        record(ctxOk, QStringLiteral("上下文条 工作区信息 %1").arg(ctxDetail));

        // B. 数据树：三列（名称/点数/显隐）+ 名称筛选 + 眼睛切换可见性（独立文档合成验证）。
        bool treeOk = false;
        QString treeDetail;
        {
            SceneDocument doc;
            auto c1 = std::make_shared<pcdv::PointCloud>();
            auto c2 = std::make_shared<pcdv::PointCloud>();
            doc.addPointCloud(QStringLiteral("flange_pipe.xyz"), c1);
            doc.addPointCloud(QStringLiteral("cube_rgb.asc"), c2);
            DBTreeWidget probeTree(&doc);
            const bool cols = probeTree.model()->columnCount() == DBTreeModel::ColCountTotal;
            probeTree.setFilter(QStringLiteral("flange"));
            const bool filtered = probeTree.visibleEntityCount() == 1 &&
                                  probeTree.visibleEntityNames() == QStringList{QStringLiteral("flange_pipe.xyz")};
            probeTree.setFilter(QString());
            const bool unfiltered = probeTree.visibleEntityCount() == 2;
            const QString firstId = doc.ids().isEmpty() ? QString() : doc.ids().first();
            const bool hidden = probeTree.toggleVisibility(firstId) == false &&
                                doc.find(firstId) && doc.find(firstId)->visible == false;
            const bool shown = probeTree.toggleVisibility(firstId) == true &&
                               doc.find(firstId) && doc.find(firstId)->visible == true;
            auto* liveTree = window->findChild<DBTreeWidget*>(QStringLiteral("dbTree"));
            auto* filterEdit = window->findChild<QLineEdit*>(QStringLiteral("dbTreeFilter"));
            treeOk = cols && filtered && unfiltered && hidden && shown && liveTree && filterEdit &&
                     liveTree->model()->columnCount() == DBTreeModel::ColCountTotal;
            treeDetail = QStringLiteral("列=%1 筛选=%2/%3 显隐=%4/%5 真实树=%6")
                             .arg(probeTree.model()->columnCount())
                             .arg(filtered ? 1 : 0).arg(unfiltered ? 1 : 0)
                             .arg(hidden ? 1 : 0).arg(shown ? 1 : 0)
                             .arg(liveTree && filterEdit ? 1 : 0);
        }
        record(treeOk, QStringLiteral("数据树 三列/筛选/显隐 %1").arg(treeDetail));

        // C. 指标表格：四列（指标/实测/判据/判定）+ 判据统计 + 耗时设备脚注（独立面板合成验证）。
        bool metricsOk = false;
        {
            MetricsPanel mp;
            const QJsonArray arr{
                QJsonObject{{QStringLiteral("key"), QStringLiteral("f1")}, {QStringLiteral("value"), 0.82},
                            {QStringLiteral("unit"), QString()}, {QStringLiteral("threshold"), 0.75},
                            {QStringLiteral("higher_is_better"), true}, {QStringLiteral("pass"), true}},
                QJsonObject{{QStringLiteral("key"), QStringLiteral("precision")}, {QStringLiteral("value"), 0.6},
                            {QStringLiteral("threshold"), 0.75}, {QStringLiteral("higher_is_better"), true},
                            {QStringLiteral("pass"), false}},
                QJsonObject{{QStringLiteral("key"), QStringLiteral("recall")}, {QStringLiteral("value"), 0.9},
                            {QStringLiteral("higher_is_better"), true}},
                QJsonObject{{QStringLiteral("key"), QStringLiteral("elapsed_ms")}, {QStringLiteral("value"), 1234.0}},
            };
            const QJsonObject root{{QStringLiteral("algorithm_id"), QStringLiteral("defect.surface-residual")},
                                   {QStringLiteral("metrics"), arr},
                                   {QStringLiteral("device"), QJsonObject{{QStringLiteral("backend"), QStringLiteral("ort")},
                                                                          {QStringLiteral("device"), QStringLiteral("cpu")}}}};
            mp.showResult(QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)),
                          QStringLiteral("defect.surface-residual"), QStringLiteral("ORT · CPU"), false);
            auto* counts = mp.findChild<QLabel*>(QStringLiteral("metricCounts"));
            auto* foot = mp.findChild<QLabel*>(QStringLiteral("metricFoot"));
            auto* failBadge = mp.findChild<QLabel*>(QStringLiteral("metricBadgeFail"));
            auto* failValue = mp.findChild<QLabel*>(QStringLiteral("metricFail"));
            auto* passValue = mp.findChild<QLabel*>(QStringLiteral("metricPass"));
            const auto thresholds = mp.findChildren<QLabel*>(QStringLiteral("metricThreshold"));
            const auto icons = mp.findChildren<QLabel*>(QStringLiteral("metricVerdictIcon"));
            const bool thrOk = thresholds.size() == 3;
            const bool passThr = !thresholds.isEmpty() &&
                                 thresholds.at(0)->text().contains(QStringLiteral("≥ 0.75")) &&
                                 thresholds.at(0)->text().contains(QStringLiteral("达标"));
            metricsOk = counts && foot && failBadge && failValue && passValue &&
                        counts->text().contains(QStringLiteral("判据 2")) &&
                        counts->text().contains(QStringLiteral("达标 1")) &&
                        counts->text().contains(QStringLiteral("超差 1")) &&
                        counts->text().contains(QStringLiteral("仅记录 1")) &&
                        icons.size() == 3 && thrOk && passThr &&
                        foot->text().contains(QStringLiteral("耗时 1234 ms")) &&
                        foot->text().contains(QStringLiteral("ort/cpu")) &&
                        !failValue->text().isEmpty() && !passValue->text().isEmpty();
            mp.showEmpty();
        }
        record(metricsOk, QStringLiteral("指标表格 指标/实测/判据/判定 + 统计 + 脚注"));

        // D. 参数表单：参数计数 + 重置默认（schema 默认值回填）。
        bool paramOk = false;
        QString paramDetail;
        {
            AlgorithmParamForm form;
            const QString schema =
                pcdv::ProviderRegistry::instance().paramSchema(QStringLiteral("measure.feature-extract"));
            const bool setOk = !schema.isEmpty() && form.setSchema(schema) && form.fieldCount() >= 3;
            auto* resetBtn = form.findChild<QPushButton*>(QStringLiteral("paramResetDefaults"));
            auto* countLabel = form.findChild<QLabel*>(QStringLiteral("paramCountLabel"));
            if (setOk && resetBtn && countLabel) {
                const QJsonObject defs = form.defaults();
                QString pick;
                for (auto it = defs.constBegin(); it != defs.constEnd(); ++it) {
                    if (it.value().isDouble() || it.value().isBool()) { pick = it.key(); break; }
                }
                QJsonObject mod = defs;
                if (mod.value(pick).isDouble()) mod.insert(pick, mod.value(pick).toDouble() + 1.0);
                else mod.insert(pick, !mod.value(pick).toBool());
                const int applied = form.applyValues(mod);
                const bool changed = applied > 0 && form.values().value(pick) != defs.value(pick);
                const bool reset = form.resetToDefaults() && form.values() == defs;
                paramOk = changed && reset && resetBtn->isEnabled() && !resetBtn->isHidden() &&
                          countLabel->text().contains(QStringLiteral("项"));
                paramDetail = QStringLiteral("字段=%1 计数=%2 修改=%3 重置=%4")
                                  .arg(form.fieldCount())
                                  .arg(countLabel->text())
                                  .arg(changed ? 1 : 0).arg(reset ? 1 : 0);
            }
        }
        record(paramOk, QStringLiteral("参数表单 计数与重置默认 %1").arg(paramDetail));

        // E. 快捷键与操作帮助浮层（动作命中 / 弹出 / 行数 / 再次触发收起）。
        bool shortcutsOk = false;
        {
            QAction* help = actionByKey(window, QStringLiteral("help.shortcuts"));
            auto* panel = window->findChild<ShortcutsPanel*>(QStringLiteral("shortcutsPanel"));
            if (help && panel && help->isEnabled()) {
                help->trigger();
                QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
                bool hasCtrlK = false;
                for (const QString& k : panel->keys())
                    if (k.contains(QStringLiteral("Ctrl+K"))) hasCtrlK = true;
                const bool shown = panel->isVisible() && panel->rowCount() >= 20 &&
                                   panel->titleText().contains(QStringLiteral("快捷键")) && hasCtrlK;
                help->trigger();
                QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
                shortcutsOk = shown && !panel->isVisible();
            }
        }
        record(shortcutsOk, QStringLiteral("快捷键帮助 浮层弹出/收起与条目"));

        // F. Toast 轻提示：语义分级（success / error）+ 计数 + 清空。
        bool toastOk = false;
        if (auto* toast = window->findChild<ToastHost*>(QStringLiteral("toastHost"))) {
            const bool s1 = toast->showMessage(QStringLiteral("已加载测试数据"), QStringLiteral("success"));
            const bool c1 = toast->visibleCount() == 1 && toast->lastLevel() == QStringLiteral("success");
            const bool s2 = toast->showMessage(QStringLiteral("导出失败：无权限"), QStringLiteral("auto"));
            const bool c2 = toast->visibleCount() == 2 && toast->lastLevel() == QStringLiteral("error");
            toast->dismissAll();
            toastOk = s1 && c1 && s2 && c2 && toast->visibleCount() == 0;
        }
        record(toastOk, QStringLiteral("Toast 轻提示 语义分级与自动消失宿主"));
    }

    // ---- v1.7：智能分割页签（Ribbon 第 6 页签 / 画布覆盖层 / DL+传统模型 / 导出）----
    {
        auto* bar = window->findChild<SARibbonBar*>();
        auto* mw = qobject_cast<MainWindow*>(window);
        auto* seg = mw ? mw->segmentationController() : nullptr;
        auto* canvas = mw ? mw->segCanvas() : nullptr;
        auto* panel = mw ? mw->segPanel() : nullptr;
        const int winW0 = window->width();
        const int winH0 = window->height();
        auto waitUntil = [&](const std::function<bool()>& pred, int timeoutMs) {
            QElapsedTimer t;
            t.start();
            while (!pred() && t.elapsed() < timeoutMs) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
                QThread::msleep(15);
            }
            return pred();
        };
        const auto toggleTab = [&](int idx) {
            if (bar) bar->setCurrentIndex(idx);
            for (int i = 0; i < 12; ++i) { QCoreApplication::processEvents(QEventLoop::AllEvents, 25); QThread::msleep(12); }
        };

        // A. 页签结构 / 模型下拉 / 工具联动
        bool structOk = false;
        bool toolsOk = false;
        QString structDetail;
        if (bar && seg && canvas && panel) {
            toggleTab(5);
            const QStringList keys{"seg.importImage", "seg.importDepth", "seg.sample", "seg.tool.point",
                                   "seg.tool.rect", "seg.tool.circle", "seg.tool.lasso", "seg.clearPrompt",
                                   "seg.run", "seg.export", "seg.exportMask", "seg.exportOverlay",
                                   "seg.showOverlay", "seg.clearResult"};
            int found = 0, enabled = 0;
            for (const QString& k : keys) {
                QAction* a = actionByKey(window, k);
                if (a) { ++found; if (a->isEnabled()) ++enabled; }
            }
            QComboBox* modelCombo = window->findChild<QComboBox*>(QStringLiteral("segModelCombo"));
            QComboBox* assistCombo = window->findChild<QComboBox*>(QStringLiteral("segAssistCombo"));
            int dlModels = 0;
            if (modelCombo) {
                for (int i = 0; i < modelCombo->count(); ++i) {
                    const QString id = modelCombo->itemData(i).toString();
                    if (id == "prompt_unet" || id == "prompt_aspp" || id == "saliency_net" || id == "classic_graphcut" ||
                        id == "classic_regiongrow" || id == "classic_watershed")
                        ++dlModels;
                }
            }
            const QString defModel = seg->currentOptions().model == pcdv::seg::SegMainModel::ClassicGraphCut
                                         ? QStringLiteral("classic_graphcut")
                                         : QString::fromStdString(pcdv::seg::mainModelId(seg->currentOptions().model));
            auto& runner = pcdv::seg::SegOnnxRunner::instance();
            const bool modelsOk = runner.available("prompt_unet") && runner.available("prompt_aspp") &&
                                  runner.available("saliency_net") && runner.available("boundary_refiner");
            const bool aligned = canvas->isVisible() && canvas->geometry() == views->rect() &&
                                 hitTest(window, canvas);
            // 开源 SOTA 模型条目（SAM 家族 / DINOv3）必须出现在下拉里并带来源/许可提示
            bool sotaItems = false;
            if (modelCombo) {
                const int iSlim = modelCombo->findData(QStringLiteral("slimsam"));
                const int iDino = modelCombo->findData(QStringLiteral("dinov3_proto"));
                const int iSam2 = modelCombo->findData(QStringLiteral("sam2_tiny"));
                const int iMob = modelCombo->findData(QStringLiteral("mobilesam"));
                const int iPico = modelCombo->findData(QStringLiteral("picosam3"));
                sotaItems = iSlim > 0 && iDino > 0 && iSam2 > 0 && iMob > 0 && iPico > 0 &&
                            modelCombo->itemText(iSlim).contains(QStringLiteral("SlimSAM")) &&
                            modelCombo->itemText(iDino).contains(QStringLiteral("DINOv3")) &&
                            modelCombo->itemText(iPico).contains(QStringLiteral("PicoSAM3")) &&
                            modelCombo->itemData(iSlim, Qt::ToolTipRole).toString().contains(QStringLiteral("许可")) &&
                            modelCombo->itemData(iDino, Qt::ToolTipRole).toString().contains(QStringLiteral("来源")) &&
                            modelCombo->itemData(iPico, Qt::ToolTipRole).toString().contains(QStringLiteral("许可"));
            }
            structOk = found == keys.size() && enabled == keys.size() && modelCombo && modelCombo->count() >= 11 &&
                       assistCombo && assistCombo->count() == 6 && dlModels == 6 && modelsOk && sotaItems &&
                       defModel == QStringLiteral("prompt_aspp") && aligned &&
                       window->width() == winW0 && window->height() == winH0;
            structDetail = QStringLiteral("动作=%1/%2 模型项=%3 辅助项=%4 DL就绪=%5 默认=%6 画布对齐=%7 窗口=%8x%9 SOTA=%10")
                               .arg(found).arg(enabled).arg(dlModels)
                               .arg(assistCombo ? assistCombo->count() : -1)
                               .arg(modelsOk ? 1 : 0).arg(defModel).arg(aligned ? 1 : 0)
                               .arg(window->width()).arg(window->height()).arg(sotaItems ? 1 : 0);

            // 工具联动：矩形 → 画布工具=Rect 且动作互斥；恢复点提示
            if (QAction* rectAct = actionByKey(window, "seg.tool.rect")) {
                rectAct->trigger();
                QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
                toolsOk = seg->tool() == SegTool::Rect && canvas->tool() == SegTool::Rect && rectAct->isChecked();
                if (QAction* ptAct = actionByKey(window, "seg.tool.point")) {
                    ptAct->trigger();
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
                    toolsOk = toolsOk && seg->tool() == SegTool::Point && ptAct->isChecked() && !rectAct->isChecked();
                }
            }
        }
        record(structOk, QStringLiteral("智能分割 页签/模型下拉/画布对齐 %1").arg(structDetail));
        record(toolsOk, QStringLiteral("智能分割 提示工具互斥切换（矩形→点）"));

        // B. 导入 RGB 样例 + 点提示自动分割 + 相似目标 + 实例选择/显隐 + 清除
        bool segRunOk = false, selectOk = false, clearOk = false;
        QString runDetail;
        QString selectDetail;
        if (seg && canvas && panel && waitUntil([&] { return canvas->isVisible(); }, 500)) {
            const bool loaded = seg->loadSampleImage();
            const bool infoOk = loaded && panel->imageInfoText().contains(QStringLiteral("960×640")) &&
                                panel->imageInfoText().contains(QStringLiteral("RGB"));
            // 点击铜垫圈 (170,160) 环上点 (170,131)
            auto clickImage = [&](const QPointF& img, Qt::KeyboardModifiers mods = Qt::NoModifier) {
                const QPointF local = canvas->widgetPointForImage(img);
                QWindow* wh = canvas->window() ? canvas->window()->windowHandle() : nullptr;
                if (!wh) return;
                const QPointF winPos = canvas->mapTo(canvas->window(), local.toPoint());
                QMouseEvent press(QEvent::MouseButtonPress, winPos, canvas->mapToGlobal(local.toPoint()),
                                  Qt::LeftButton, Qt::LeftButton, mods);
                QCoreApplication::sendEvent(wh, &press);
                QMouseEvent rel(QEvent::MouseButtonRelease, winPos, canvas->mapToGlobal(local.toPoint()),
                                Qt::LeftButton, Qt::NoButton, mods);
                QCoreApplication::sendEvent(wh, &rel);
            };
            clickImage(QPointF(170, 131));
            const bool ran = waitUntil([&] { return seg->result().ok && seg->result().instanceCount() > 0; }, 6000);
            const auto& r = seg->result();
            const bool countOk = ran && r.instances.size() == 6 && r.similarCount() == 5 && r.primary() != nullptr;
            const QString eng = QString::fromStdString(r.engine);
            const bool engineOk = eng.startsWith(QStringLiteral("dl:")) && r.dlUsed;
            segRunOk = infoOk && countOk && engineOk && panel->rowCount() == 6 &&
                       panel->summaryText().contains(QStringLiteral("实例 6")) &&
                       panel->summaryText().contains(QStringLiteral("深度加权")) == false;
            runDetail = QStringLiteral("导入=%1 引擎=%2 实例=%3 相似=%4 行=%5")
                            .arg(loaded ? 1 : 0).arg(eng).arg(r.instances.size()).arg(r.similarCount())
                            .arg(panel->rowCount());

            // 选中第 2 行 → 画布/面板选中标签一致 + 详情含「相似」
            auto* table = panel->findChild<QTreeWidget*>(QStringLiteral("segInstanceTable"));
            if (table && table->topLevelItemCount() >= 2) {
                panel->selectRow(1);
                QCoreApplication::processEvents(QEventLoop::AllEvents, 60);
                const int label = panel->rowLabel(1);
                const bool selSync = seg->selectedLabel() == label && canvas->selectedLabel() == label &&
                                     panel->selectedRow() == 1;
                const bool detailOk = panel->detailText().contains(QStringLiteral("相似")) &&
                                      panel->detailText().contains(QStringLiteral("bbox"));
                // 取消勾选第 2 行 → 隐藏标签集合 +1，再恢复
                table->topLevelItem(1)->setCheckState(0, Qt::Unchecked);
                QCoreApplication::processEvents(QEventLoop::AllEvents, 40);
                const bool hidOk = panel->hiddenLabels().contains(label);
                table->topLevelItem(1)->setCheckState(0, Qt::Checked);
                QCoreApplication::processEvents(QEventLoop::AllEvents, 40);
                const bool showOk = !panel->hiddenLabels().contains(label);
                selectOk = selSync && detailOk && hidOk && showOk;
                selectDetail = QStringLiteral("同步=%1 详情=%2 隐藏=%3 恢复=%4 选中标签=%5 行=%6 详情文本=%7")
                                   .arg(selSync ? 1 : 0).arg(detailOk ? 1 : 0).arg(hidOk ? 1 : 0).arg(showOk ? 1 : 0)
                                   .arg(seg->selectedLabel()).arg(panel->selectedRow())
                                   .arg(panel->detailText().left(40));
                table->clearSelection();
            }
            // 清除提示 → 提示/结果/列表清空
            if (QAction* cp = actionByKey(window, "seg.clearPrompt")) cp->trigger();
            QCoreApplication::processEvents(QEventLoop::AllEvents, 60);
            clearOk = seg->prompts().empty() && !seg->result().ok && panel->rowCount() == 0 &&
                      canvas->prompts().empty();
        }
        record(segRunOk, QStringLiteral("智能分割 RGB 导入+点提示自动分割+相似目标 %1").arg(runDetail));
        record(selectOk, QStringLiteral("智能分割 实例选中联动/逐实例显隐/详情 %1").arg(selectDetail));
        record(clearOk, QStringLiteral("智能分割 清除提示 清空提示/结果/实例列表"));

        // C. 深度+RGB：自动配对深度 → 深度加权分割 → 通道切换 → 导出结果包
        bool depthOk = false, exportOk = false;
        QString depthDetail;
        if (seg && canvas && panel) {
            const bool loaded = seg->importImageFile(QStringLiteral("samples/seg/parts_rgb.png"));
            const bool infoOk = loaded && seg->frame() && seg->frame()->hasDepth() &&
                                panel->imageInfoText().contains(QStringLiteral("深度+RGB")) &&
                                panel->imageInfoText().contains(QStringLiteral("标定"));
            auto clickImage = [&](const QPointF& img) {
                const QPointF local = canvas->widgetPointForImage(img);
                QWindow* wh = canvas->window() ? canvas->window()->windowHandle() : nullptr;
                if (!wh) return;
                const QPointF winPos = canvas->mapTo(canvas->window(), local.toPoint());
                QMouseEvent press(QEvent::MouseButtonPress, winPos, canvas->mapToGlobal(local.toPoint()),
                                  Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(wh, &press);
                QMouseEvent rel(QEvent::MouseButtonRelease, winPos, canvas->mapToGlobal(local.toPoint()),
                                Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                QCoreApplication::sendEvent(wh, &rel);
            };
            clickImage(QPointF(142, 141));
            const bool ran = waitUntil([&] { return seg->result().ok && seg->result().usedDepth; }, 6000);
            const auto& r = seg->result();
            const bool countOk = ran && r.instances.size() == 3 && r.usedDepth &&
                                 panel->summaryText().contains(QStringLiteral("深度加权"));
            depthOk = infoOk && countOk;
            depthDetail = QStringLiteral("深度=%1 实例=%2 深度加权=%3 行=%4")
                              .arg(infoOk ? 1 : 0).arg(r.instances.size())
                              .arg(r.usedDepth ? 1 : 0).arg(panel->rowCount());
            // 显示通道切换
            auto* disp = panel->findChild<QComboBox*>(QStringLiteral("segDisplayCombo"));
            if (disp && disp->isEnabled()) {
                disp->setCurrentIndex(1);
                QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
                const bool pseudo = canvas->displayMode() == SegCanvasWidget::DisplayMode::DepthPseudo;
                disp->setCurrentIndex(2);
                QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
                const bool gray = canvas->displayMode() == SegCanvasWidget::DisplayMode::DepthGray;
                disp->setCurrentIndex(0);
                QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
                depthOk = depthOk && pseudo && gray &&
                          canvas->displayMode() == SegCanvasWidget::DisplayMode::Source;
            }
            // 导出结果包（临时目录，验证文件与掩膜像素数）
            if (ran) {
                const QString dir = QDir::cleanPath(QDir(QCoreApplication::applicationDirPath())
                                                        .absoluteFilePath(QStringLiteral("../exports/_uitest_seg")));
                QDir(dir).removeRecursively();
                QString err;
                const bool exported = seg->exportToDir(dir, &err);
                const QStringList files{"mask_primary.png", "mask_labels.png", "overlay.png", "result.json"};
                bool allFiles = exported;
                for (const QString& f : files) allFiles = allFiles && QFileInfo::exists(dir + "/" + f);
                bool maskOk = false, jsonOk = false;
                if (allFiles) {
                    const QImage mask(dir + "/mask_primary.png");
                    int nz = 0;
                    for (int y = 0; y < mask.height(); ++y)
                        for (int x = 0; x < mask.width(); ++x)
                            if (qAlpha(mask.pixel(x, y)) > 0 && qRed(mask.pixel(x, y)) > 128) ++nz;
                    maskOk = mask.width() == 800 && mask.height() == 600 && !r.instances.empty() &&
                             nz == r.instances[0].area;
                    QFile jf(dir + "/result.json");
                    if (jf.open(QIODevice::ReadOnly)) {
                        const QJsonObject jo = QJsonDocument::fromJson(jf.readAll()).object();
                        jsonOk = jo.value(QStringLiteral("schema")).toString() == QStringLiteral("pcdv.seg.result/1") &&
                                 jo.value(QStringLiteral("instances")).toArray().size() == 3 &&
                                 jo.value(QStringLiteral("used_depth")).toBool();
                    }
                }
                exportOk = allFiles && maskOk && jsonOk;
                QDir(dir).removeRecursively();
            }
        }
        record(depthOk, QStringLiteral("智能分割 深度+RGB 自动配对/深度加权/通道切换 %1").arg(depthDetail));
        record(exportOk, QStringLiteral("智能分割 导出结果包（4 文件/掩膜像素数/JSON 元数据）"));

        // D. 传统模型切换（区域生长/分水岭可选）+ 返回文件页签后画布隐藏、标题还原
        bool classicOk = false;
        if (seg && canvas && panel) {
            seg->clearPrompts();
            seg->selectModel(QStringLiteral("classic_watershed"));
            seg->selectAssist(QStringLiteral("guided"));
            seg->selectAssist(QStringLiteral("watershed"));
            QCoreApplication::processEvents(QEventLoop::AllEvents, 40);
            seg->addPointPrompt(QPointF(142, 141), true);
            const bool ran = seg->result().ok && seg->result().engine == "classic:classic_watershed" &&
                             !seg->result().dlUsed && seg->result().assist == "watershed";
            const bool countOk = ran && seg->result().instances.size() == 3;
            seg->clearPrompts();
            seg->selectModel(QStringLiteral("prompt_aspp"));
            seg->selectAssist(QStringLiteral("graphcut"));
            toggleTab(0);
            auto* propsDock = window->findChild<QDockWidget*>(QStringLiteral("propertiesDock"));
            const bool restored = !canvas->isVisible() && propsDock &&
                                  propsDock->windowTitle().contains(QStringLiteral("属性")) &&
                                  seg->statusLine().contains(QStringLiteral("parts_rgb.png"));
            classicOk = countOk && restored;
        }
        record(classicOk, QStringLiteral("智能分割 传统模型切换（分水岭+分水岭修边）与页签还原"));

        // E. 开源 SOTA 模型实跑：SlimSAM 点提示 / DINOv3-Proto 点提示 + 图割融合（当前图像为 parts_rgb.png）
        bool sotaOk = false;
        QString sotaDetail;
        if (seg && canvas && panel) {
            seg->clearPrompts();
            seg->selectModel(QStringLiteral("slimsam"));
            seg->selectAssist(QStringLiteral("none"));
            QCoreApplication::processEvents(QEventLoop::AllEvents, 40);
            seg->addPointPrompt(QPointF(142, 141), true);
            const bool slimDone = waitUntil([&] {
                return seg->result().ok && seg->result().engine == "dl:slimsam";
            }, 20000);
            const pcdv::seg::SegResult slimRes = seg->result();
            const bool slimOk = slimDone && slimRes.dlUsed && slimRes.instanceCount() >= 1 &&
                                slimRes.primary() && slimRes.primary()->area > 2000 &&
                                slimRes.primary()->area < 14000;
            seg->clearPrompts();
            seg->selectModel(QStringLiteral("dinov3_proto"));
            seg->selectAssist(QStringLiteral("graphcut"));
            QCoreApplication::processEvents(QEventLoop::AllEvents, 40);
            seg->addPointPrompt(QPointF(142, 141), true);
            const bool dinoDone = waitUntil([&] {
                return seg->result().ok && seg->result().engine == "dl:dinov3_proto";
            }, 20000);
            const pcdv::seg::SegResult dinoRes = seg->result();
            const bool dinoOk = dinoDone && dinoRes.dlUsed && dinoRes.primary() &&
                                dinoRes.primary()->area > 2000 && dinoRes.primary()->area < 14000;
            // PicoSAM3（1.37M 纯 CNN）：矩形框提示近景橙块（92,108)-(192,174)
            seg->clearPrompts();
            seg->selectModel(QStringLiteral("picosam3"));
            seg->selectAssist(QStringLiteral("none"));
            QCoreApplication::processEvents(QEventLoop::AllEvents, 40);
            pcdv::seg::PromptRegion picoRect;
            picoRect.kind = pcdv::seg::RegionKind::Rect;
            picoRect.x = 86.0f;
            picoRect.y = 102.0f;
            picoRect.w = 112.0f;
            picoRect.h = 78.0f;
            seg->addRegionPrompt(picoRect);
            const bool picoDone = waitUntil([&] {
                return seg->result().ok && seg->result().engine == "dl:picosam3";
            }, 20000);
            const pcdv::seg::SegResult picoRes = seg->result();
            const bool picoOk = picoDone && picoRes.dlUsed && picoRes.primary() &&
                                picoRes.primary()->area > 4000 && picoRes.primary()->area < 9000 &&
                                picoRes.instanceCount() >= 2;
            sotaOk = slimOk && dinoOk && picoOk;
            sotaDetail = QStringLiteral("SlimSAM=%1(%2px) DINOv3=%3(%4px) PicoSAM3=%5(%6px/%7实例)")
                             .arg(slimOk ? 1 : 0)
                             .arg(slimRes.primary() ? slimRes.primary()->area : -1)
                             .arg(dinoOk ? 1 : 0)
                             .arg(dinoRes.primary() ? dinoRes.primary()->area : -1)
                             .arg(picoOk ? 1 : 0)
                             .arg(picoRes.primary() ? picoRes.primary()->area : -1)
                             .arg(picoRes.instanceCount());
            seg->clearPrompts();
            seg->selectModel(QStringLiteral("prompt_aspp"));
            seg->selectAssist(QStringLiteral("graphcut"));
        }
        record(sotaOk, QStringLiteral("智能分割 开源 SOTA 模型（SlimSAM 点提示 / DINOv3-Proto+图割 / PicoSAM3 矩形框） %1")
                           .arg(sotaDetail));
    }

    // 自检会反复改相机做副作用判定；结束时把视图还原到"贴合"，别让测试污染截图。
    glView->fitToBounds();

    lines << QStringLiteral("RESULT %1 PASS %2 FAIL").arg(pass).arg(fail);
    return lines.join(u'\n');
}

}  // namespace pcdv::app
