/** SegShots.cpp — 智能分割巡检截图：真实鼠标事件驱动点/矩形/圆形/套索提示与多模型切换。 */

#include "SegShots.h"

#include "MainWindow.h"
#include "RibbonSetup.h"
#include "SegCanvasWidget.h"
#include "SegmentationPageController.h"
#include "SegmentationPanel.h"
#include "../inference/SegOnnxRunner.h"
#include "ToastHost.h"

#include <QAction>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QItemSelectionModel>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <QVector>
#include <QWheelEvent>
#include <SARibbonBar.h>
#include <cmath>
#include <functional>

namespace pcdv::app {
namespace {

void pump(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
        QThread::msleep(10);
    }
}

bool waitFor(const std::function<bool()>& pred, int timeoutMs) {
    QElapsedTimer t;
    t.start();
    while (!pred()) {
        if (t.elapsed() > timeoutMs) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
        QThread::msleep(15);
    }
    return true;
}

void sendMouse(QWidget* w, QEvent::Type type, const QPointF& local, Qt::MouseButton button,
               Qt::MouseButtons buttons, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    const QPointF global = w->mapToGlobal(local.toPoint());
    QMouseEvent ev(type, local, global, button, buttons, mods);
    QCoreApplication::sendEvent(w, &ev);
}

class SegTour {
public:
    SegTour(MainWindow* window, const QString& dir) : m_window(window), m_dir(dir), m_out(stdout) {
        m_controller = window->segmentationController();
        m_canvas = window->segCanvas();
        m_panel = window->segPanel();
        m_ribbon = window->findChild<RibbonSetup*>();
        m_bar = window->findChild<SARibbonBar*>();
    }

    int run() {
        if (!m_controller || !m_canvas || !m_panel) return fail(QStringLiteral("缺少智能分割组件"));
        QDir().mkpath(m_dir);
        pump(900);

        // 01 空态：切到第 6 页签，空状态引导卡 + 右栏默认态
        if (m_bar) m_bar->setCurrentIndex(5);
        pump(550);
        grab(QStringLiteral("01_seg_empty.png"));

        // 02 导入 RGB 样例（panel_rgb.png）
        if (!m_controller->loadSampleImage()) return fail(QStringLiteral("导入 panel_rgb.png 失败"));
        pump(550);
        grab(QStringLiteral("02_seg_rgb_loaded.png"));

        // 03 点提示：点击铜垫圈环上一点（(170,160) 圆心，环带 17..42 → 点 (170,131)）→ 自动分割
        m_controller->setTool(SegTool::Point);
        clickImage(QPointF(170, 131));
        if (!waitFor([&] { return m_controller->result().ok && m_controller->result().instanceCount() >= 2; }, 8000))
            return fail(QStringLiteral("点提示自动分割未完成：%1").arg(QString::fromStdString(m_controller->result().error)));
        pump(650);
        logResult(QStringLiteral("point_rgb"));
        grab(QStringLiteral("03_seg_point_auto.png"));

        // 04 实例列表选中相似目标行 → 画布高亮该实例（其余压暗）
        if (auto* table = m_panel->findChild<QTreeWidget*>(QStringLiteral("segInstanceTable"))) {
            if (table->topLevelItemCount() >= 2) {
                m_panel->selectRow(1);
                pump(450);
                grab(QStringLiteral("04_seg_instance_selected.png"));
                m_panel->selectRow(-1);
                pump(150);
            }
        }

        // 05 矩形提示：框选左侧蓝色六角螺栓 (44,298)-(140,386) → 自动分割 + 相似螺栓
        m_controller->setTool(SegTool::Rect);
        dragImage(QPointF(40, 296), QPointF(142, 388));
        if (!waitFor([&] { return m_controller->result().ok && m_controller->result().instanceCount() >= 1; }, 8000))
            return fail(QStringLiteral("矩形提示分割失败"));
        pump(500);
        logResult(QStringLiteral("rect_bolt"));
        grab(QStringLiteral("05_seg_rect_prompt.png"));

        // 06 圆形提示：圈选绿色 PCB（中心 (505,464) 半径 88）
        m_controller->setTool(SegTool::Circle);
        dragImage(QPointF(505, 464), QPointF(591, 464));
        if (!waitFor([&] { return m_controller->result().ok; }, 8000)) return fail(QStringLiteral("圆形提示分割失败"));
        pump(500);
        logResult(QStringLiteral("circle_pcb"));
        grab(QStringLiteral("06_seg_circle_prompt.png"));

        // 07 套索提示：沿铜垫圈 (282,470) 外围圈一圈
        m_controller->setTool(SegTool::Lasso);
        lassoImage(QPointF(282, 470), 54.0, 16);
        if (!waitFor([&] { return m_controller->result().ok; }, 8000)) return fail(QStringLiteral("套索提示分割失败"));
        pump(500);
        logResult(QStringLiteral("lasso_washer"));
        grab(QStringLiteral("07_seg_lasso_prompt.png"));

        // 08 灰样例：自动切换到 panel_gray.png，点浅灰圆盘
        if (!m_controller->importNextSample()) return fail(QStringLiteral("导入 panel_gray.png 失败"));
        pump(350);
        m_controller->setTool(SegTool::Point);
        clickImage(QPointF(150, 124));
        if (!waitFor([&] { return m_controller->result().ok && m_controller->result().instanceCount() >= 2; }, 8000))
            return fail(QStringLiteral("灰度图分割失败"));
        pump(500);
        logResult(QStringLiteral("point_gray"));
        grab(QStringLiteral("08_seg_gray_point.png"));

        // 09 深度+RGB 样例：parts_rgb.png 自动配对 parts_depth.png；点近景橙块 → 深度加权排除远景同色块
        if (!m_controller->importNextSample()) return fail(QStringLiteral("导入 parts_rgb.png 失败"));
        pump(350);
        m_controller->setTool(SegTool::Point);
        clickImage(QPointF(142, 141));
        if (!waitFor([&] { return m_controller->result().ok; }, 8000))
            return fail(QStringLiteral("深度+RGB 分割失败：%1").arg(QString::fromStdString(m_controller->result().error)));
        pump(500);
        logResult(QStringLiteral("point_depth_rgb"));
        grab(QStringLiteral("09_seg_depth_rgb.png"));

        // 10 深度伪彩显示通道
        if (auto* combo = m_panel->findChild<QComboBox*>(QStringLiteral("segDisplayCombo"))) {
            combo->setCurrentIndex(1);
            pump(500);
            grab(QStringLiteral("10_seg_depth_view.png"));
            combo->setCurrentIndex(0);
            pump(250);
        }

        // 11 切换主模型 PromptUNet + 辅助=区域生长精修，点选第二个近景橙块 (300,96)-(400,162)
        m_controller->clearPrompts();
        pump(150);
        m_controller->selectModel(QStringLiteral("prompt_unet"));
        m_controller->selectAssist(QStringLiteral("regiongrow"));
        pump(200);
        clickImage(QPointF(352, 129));
        if (!waitFor([&] { return m_controller->result().ok; }, 8000))
            return fail(QStringLiteral("PromptUNet 分割失败"));
        pump(500);
        logResult(QStringLiteral("unet_regiongrow"));
        grab(QStringLiteral("11_seg_unet_regiongrow.png"));

        // 12 SaliencyNet 无提示自动分割
        m_controller->clearPrompts();
        pump(200);
        m_controller->selectModel(QStringLiteral("saliency_net"));
        m_controller->selectAssist(QStringLiteral("graphcut"));
        if (!waitFor([&] { return m_controller->result().ok && m_controller->result().autoSegmented; }, 8000))
            return fail(QStringLiteral("SaliencyNet 自动分割失败"));
        pump(550);
        logResult(QStringLiteral("saliency_auto"));
        grab(QStringLiteral("12_seg_saliency_auto.png"));

        // 13 导出结果包（toast + 状态栏）
        const QString dir = m_controller->exportPackage();
        if (dir.isEmpty()) return fail(QStringLiteral("导出结果包失败"));
        pump(400);
        grab(QStringLiteral("13_seg_export.png"));
        m_out << "EXPORT_DIR " << dir << "\n";
        if (auto* toast = m_window->findChild<ToastHost*>(QStringLiteral("toastHost"))) toast->dismissAll();

        // 14 滚轮缩放（以主目标质心为锚点）+ 双击复位（含缩放后的叠加清晰度）
        if (m_bar) m_bar->setCurrentIndex(5);
        pump(200);
        QPointF anchor = QPointF(m_canvas->rect().width() * 0.5, m_canvas->rect().height() * 0.5);
        if (const auto* prim = m_controller->result().primary())
            anchor = m_canvas->widgetPointForImage(QPointF(prim->cx, prim->cy));
        for (int i = 0; i < 2; ++i) {
            QWheelEvent we(anchor, m_canvas->mapToGlobal(anchor.toPoint()), QPoint(0, 0), QPoint(0, 360),
                           Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(m_canvas, &we);
            pump(150);
        }
        pump(350);
        grab(QStringLiteral("14_seg_zoom.png"));
        m_canvas->fitToWindow();
        pump(150);

        // 15 开源 SOTA：SlimSAM（SAM 蒸馏，8bit）点提示铜垫圈
        if (!m_controller->importImageFile(QStringLiteral("samples/seg/panel_rgb.png")))
            return fail(QStringLiteral("导入 panel_rgb.png 失败"));
        pump(250);
        m_controller->clearPrompts();
        m_controller->selectModel(QStringLiteral("slimsam"));
        m_controller->selectAssist(QStringLiteral("guided"));
        pump(200);
        m_controller->setTool(SegTool::Point);
        clickImage(QPointF(282, 441));
        if (!waitFor([&] { return m_controller->result().ok; }, 20000))
            return fail(QStringLiteral("SlimSAM 分割失败：%1").arg(QString::fromStdString(m_controller->result().error)));
        pump(550);
        logResult(QStringLiteral("slimsam_point"));
        grab(QStringLiteral("15_seg_slimsam.png"));

        // 16 DINOv3-Proto（ViT-S/16 补丁特征原型匹配）+ 图割融合精修
        m_controller->clearPrompts();
        m_controller->selectModel(QStringLiteral("dinov3_proto"));
        m_controller->selectAssist(QStringLiteral("graphcut"));
        pump(200);
        clickImage(QPointF(282, 441));
        if (!waitFor([&] { return m_controller->result().ok; }, 20000))
            return fail(QStringLiteral("DINOv3-Proto 分割失败：%1").arg(QString::fromStdString(m_controller->result().error)));
        pump(550);
        logResult(QStringLiteral("dinov3_proto"));
        grab(QStringLiteral("16_seg_dinov3_proto.png"));

        // 17 SAM 2.1 Hiera-Tiny（点 + 框原生提示；权重未拉取时跳过）
        std::string why;
        if (pcdv::seg::SegOnnxRunner::instance().available("sam2_tiny", &why)) {
            m_controller->clearPrompts();
            m_controller->selectModel(QStringLiteral("sam2_tiny"));
            m_controller->selectAssist(QStringLiteral("none"));
            pump(200);
            clickImage(QPointF(282, 441));
            if (!waitFor([&] { return m_controller->result().ok; }, 30000))
                return fail(QStringLiteral("SAM 2.1 分割失败：%1").arg(QString::fromStdString(m_controller->result().error)));
            pump(550);
            logResult(QStringLiteral("sam2_point"));
            grab(QStringLiteral("17_seg_sam2.png"));
        } else {
            m_out << "SKIP 17_seg_sam2.png (" << QString::fromStdString(why) << ")\n";
        }

        // 18 PicoSAM3（1.37M 纯 CNN，ROI 框提示）：矩形框左螺栓 (40,296)-(142,388)，单框 ~4 ms
        m_controller->clearPrompts();
        m_controller->selectModel(QStringLiteral("picosam3"));
        m_controller->selectAssist(QStringLiteral("none"));
        pump(200);
        m_controller->setTool(SegTool::Rect);
        dragImage(QPointF(40, 296), QPointF(142, 388));
        if (!waitFor([&] { return m_controller->result().ok && m_controller->result().instanceCount() >= 1; }, 15000))
            return fail(QStringLiteral("PicoSAM3 分割失败：%1")
                            .arg(QString::fromStdString(m_controller->result().error)));
        pump(550);
        logResult(QStringLiteral("picosam3_rect"));
        grab(QStringLiteral("18_seg_picosam3.png"));

        m_controller->selectModel(QStringLiteral("prompt_aspp"));
        m_controller->selectAssist(QStringLiteral("graphcut"));

        m_out << "SEGSHOTS DONE " << m_saved << "/" << m_total << "\n";
        return m_saved == m_total ? 0 : 1;
    }

private:
    int fail(const QString& why) {
        m_out << "SEGSHOTS FAIL " << why << "\n";
        return 1;
    }
    void logResult(const QString& stage) {
        const auto& r = m_controller->result();
        QString inst;
        for (const auto& in : r.instances) {
            inst += QStringLiteral("#%1(%2,%3 %4x%5 a=%6 %7) ").arg(in.label).arg(in.bx).arg(in.by).arg(in.bw).arg(in.bh)
                        .arg(in.area).arg(in.similarity, 0, 'f', 2);
        }
        m_out << "SEG " << stage << " engine=" << QString::fromStdString(r.engine) << " assist="
              << QString::fromStdString(r.assist) << " instances=" << r.instances.size() << " ms=" << r.elapsedMs
              << " dl=" << (r.dlUsed ? 1 : 0) << " depth=" << (r.usedDepth ? 1 : 0) << " note="
              << QString::fromStdString(r.note) << "\n     " << inst << "\n";
    }
    void clickImage(const QPointF& imgPt, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        const QPointF pos = m_canvas->widgetPointForImage(imgPt);
        sendMouse(m_canvas, QEvent::MouseButtonPress, pos, Qt::LeftButton, Qt::LeftButton, mods);
        sendMouse(m_canvas, QEvent::MouseButtonRelease, pos, Qt::LeftButton, Qt::NoButton, mods);
        pump(250);
    }
    void dragImage(const QPointF& a, const QPointF& b, int steps = 8) {
        const QPointF pa = m_canvas->widgetPointForImage(a);
        const QPointF pb = m_canvas->widgetPointForImage(b);
        sendMouse(m_canvas, QEvent::MouseButtonPress, pa, Qt::LeftButton, Qt::LeftButton);
        for (int i = 1; i <= steps; ++i) {
            const QPointF p = pa + (pb - pa) * (static_cast<double>(i) / steps);
            sendMouse(m_canvas, QEvent::MouseMove, p, Qt::NoButton, Qt::LeftButton);
            pump(15);
        }
        sendMouse(m_canvas, QEvent::MouseButtonRelease, pb, Qt::LeftButton, Qt::NoButton);
        pump(250);
    }
    void lassoImage(const QPointF& center, double radius, int n) {
        const auto ptAt = [&](double t) {
            return QPointF(center.x() + radius * std::cos(t), center.y() + radius * std::sin(t));
        };
        QPointF img = ptAt(0.0);
        QPointF pos = m_canvas->widgetPointForImage(img);
        sendMouse(m_canvas, QEvent::MouseButtonPress, pos, Qt::LeftButton, Qt::LeftButton);
        for (int i = 1; i <= n; ++i) {
            img = ptAt(2.0 * M_PI * i / n);
            pos = m_canvas->widgetPointForImage(img);
            sendMouse(m_canvas, QEvent::MouseMove, pos, Qt::NoButton, Qt::LeftButton);
            pump(12);
        }
        // 回到起点附近闭合
        img = ptAt(0.02);
        pos = m_canvas->widgetPointForImage(img);
        sendMouse(m_canvas, QEvent::MouseMove, pos, Qt::NoButton, Qt::LeftButton);
        pump(12);
        sendMouse(m_canvas, QEvent::MouseButtonRelease, pos, Qt::LeftButton, Qt::NoButton);
        pump(250);
    }
    void grab(const QString& name) {
        ++m_total;
        pump(160);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 60);
        const QPixmap shot = m_window->grab();
        const QString path = m_dir + QLatin1Char('/') + name;
        const bool ok = !shot.isNull() && shot.save(path);
        if (ok) ++m_saved;
        m_out << "SHOT " << name << " " << shot.width() << "x" << shot.height()
              << (ok ? " saved" : " FAILED") << "\n";
    }

    MainWindow* m_window = nullptr;
    SegmentationPageController* m_controller = nullptr;
    SegCanvasWidget* m_canvas = nullptr;
    SegmentationPanel* m_panel = nullptr;
    RibbonSetup* m_ribbon = nullptr;
    SARibbonBar* m_bar = nullptr;
    QString m_dir;
    QTextStream m_out;
    int m_total = 0;
    int m_saved = 0;
};

}  // namespace

int runSegTour(MainWindow* window, const QString& outDir) { return SegTour(window, outDir).run(); }

}  // namespace pcdv::app
