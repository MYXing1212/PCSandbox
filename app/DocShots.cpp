#include "DocShots.h"

#include "AlgoJobRunner.h"
#include "FeatureListPanel.h"
#include "MainWindow.h"
#include "RibbonSetup.h"
#include "SceneDocument.h"

#include <QAction>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLineEdit>
#include <QMetaObject>
#include <QPixmap>
#include <SARibbonBar.h>
#include <QTextStream>
#include <QThread>
#include <QTimer>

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
        QThread::msleep(20);
    }
    return true;
}

class Driver {
public:
    Driver(MainWindow* window, const QString& dir)
        : m_window(window), m_dir(dir), m_out(stdout) {
        m_doc = window->findChild<SceneDocument*>();
        m_ribbon = window->findChild<RibbonSetup*>();
        m_runner = window->findChild<AlgoJobRunner*>();
    }

    int run() {
        if (!m_doc || !m_ribbon || !m_runner) {
            m_out << "DOCSHOTS FAIL 缺少 SceneDocument/RibbonSetup/AlgoJobRunner\n";
            return 1;
        }
        pump(1200);
        grab(QStringLiteral("01_main_empty.png"));

        // ---- 文件页签：导入点云样例 ----
        switchTab(0);
        const QString cubeId = importAndWait(QStringLiteral("samples/cube_rgb.asc"));
        if (cubeId.isEmpty()) return fail("导入 samples/cube_rgb.asc 失败");
        pump(900);
        grab(QStringLiteral("02_file_imported.png"));

        // ---- 视口布局：四视口（随后还原单视口） ----
        trigger(QStringLiteral("layout.quad"));
        pump(700);
        grab(QStringLiteral("03_viewports_quad.png"));
        trigger(QStringLiteral("layout.single"));
        pump(350);

        // ---- 深度图：伪彩 / 灰度 ----
        const int beforeDepth = m_doc->ids().size();
        m_window->importPath(QStringLiteral("samples/depth_sample.png"));
        waitFor([&] { return m_doc->ids().size() > beforeDepth; }, 8000);
        pump(900);
        grab(QStringLiteral("04_depth_pseudo.png"));
        trigger(QStringLiteral("depth.pseudoColor"));
        pump(500);
        grab(QStringLiteral("05_depth_grayscale.png"));
        trigger(QStringLiteral("depth.pseudoColor"));
        pump(250);
        selectEntity(cubeId);  // 切回点云，撤掉深度图二维叠加层
        pump(300);

        // ---- 去噪页签：DMR-Denoise ----
        switchTab(1);
        selectEntity(cubeId);
        chooseAlgo(QStringLiteral("denoise"), QStringLiteral("denoise.dmrdenoise"));
        pump(600);
        grab(QStringLiteral("06_denoise_ready.png"));
        if (!runActiveJob(QStringLiteral("exec.denoise"), 25000)) return fail("去噪推理未完成");
        pump(800);
        grab(QStringLiteral("07_denoise_result.png"));

        // ---- 配准页签：导入第二份点云，指定目标→指定源→GeoTransformer+ICP ----
        const QString planeId = importAndWait(QStringLiteral("samples/plane_defect.xyz"));
        if (planeId.isEmpty()) return fail("导入 samples/plane_defect.xyz 失败");
        pump(700);
        switchTab(2);
        chooseAlgo(QStringLiteral("register"), QStringLiteral("register.geotrans-icp"));
        selectEntity(planeId);
        trigger(QStringLiteral("register.target"));
        selectEntity(cubeId);
        trigger(QStringLiteral("register.source"));
        pump(600);
        grab(QStringLiteral("08_register_ready.png"));
        if (!runActiveJob(QStringLiteral("exec.register"), 30000)) return fail("配准推理未完成");
        pump(800);
        grab(QStringLiteral("09_register_result.png"));

        // ---- 缺陷页签：PointNet 语义分割 + 缺陷计数 ----
        switchTab(3);
        chooseAlgo(QStringLiteral("defect"), QStringLiteral("defect.pointnet2-seg"));
        selectEntity(planeId);
        pump(600);
        grab(QStringLiteral("10_defect_ready.png"));
        if (!runActiveJob(QStringLiteral("exec.defect"), 25000)) return fail("缺陷推理未完成");
        trigger(QStringLiteral("defect.count"));
        pump(800);
        grab(QStringLiteral("11_defect_result.png"));

        // ---- 测量页签：尺寸测量 + 基元分割 ----
        switchTab(4);
        chooseAlgo(QStringLiteral("measure"), QStringLiteral("measure.dimensions"));
        selectEntity(cubeId);
        pump(600);
        grab(QStringLiteral("12_measure_ready.png"));
        if (!runActiveJob(QStringLiteral("exec.measure"), 25000)) return fail("尺寸测量未完成");
        pump(800);
        grab(QStringLiteral("13_measure_result.png"));
        chooseAlgo(QStringLiteral("measure"), QStringLiteral("measure.primitive-seg"));
        pump(300);
        if (!runActiveJob(QStringLiteral("exec.measure"), 25000)) return fail("基元分割未完成");
        pump(800);
        grab(QStringLiteral("14_measure_primitive.png"));

        // ---- 测量页签 · 迭代 5：特征自动识别抽取（经典+DL 先验）/ 特征列表高亮 / OCCT 逆向建模 ----
        const QString flangeId = importAndWait(QStringLiteral("samples/industrial/flange_pipe.xyz"));
        if (flangeId.isEmpty()) return fail("导入 samples/industrial/flange_pipe.xyz 失败");
        pump(900);
        switchTab(4);
        chooseAlgo(QStringLiteral("measure"), QStringLiteral("measure.feature-extract"));
        selectEntity(flangeId);
        pump(700);
        grab(QStringLiteral("14a_measure_feature_ready.png"));
        if (!runActiveJob(QStringLiteral("measure.features"), 60000)) return fail("特征抽取未完成");
        pump(900);
        grab(QStringLiteral("14b_measure_features.png"));
        if (auto* panel = m_window->findChild<FeatureListPanel*>(QStringLiteral("featureListPanel"))) {
            int pick = -1;
            for (int r = 0; r < panel->rowCount(); ++r) {
                if (panel->typeText(r) == QStringLiteral("圆孔")) { pick = r; break; }
            }
            if (pick >= 0) {
                panel->selectRow(pick);
                pump(450);
                grab(QStringLiteral("14c_feature_highlight.png"));
                panel->selectRow(-1);
                pump(200);
            }
        }
        chooseAlgo(QStringLiteral("measure"), QStringLiteral("measure.reverse-model"));
        pump(300);
        if (!runActiveJob(QStringLiteral("measure.reverse"), 60000)) return fail("逆向建模未完成");
        pump(900);
        grab(QStringLiteral("14d_reverse_model.png"));
        // 导出 STEP（out/exports/）与含 feature_summary / reverse_model 的会话测量报告。
        trigger(QStringLiteral("measure.stepExport"));
        pump(350);
        trigger(QStringLiteral("measure.report"));
        pump(450);

        // ---- 智能助手（文件页签）+ Console 展开 ----
        switchTab(0);
        pump(400);
        if (QLineEdit* edit = m_ribbon->commandEdit()) {
            edit->setFocus();
            edit->setText(QStringLiteral("俯视"));
        }
        pump(300);
        grab(QStringLiteral("15_nl_assistant.png"));
        if (QDockWidget* console = m_window->findChild<QDockWidget*>(QStringLiteral("consoleDock"))) {
            console->setFixedHeight(230);
            console->setWindowTitle(QStringLiteral("Console  ·  Ctrl+` 收起"));
        }
        pump(450);
        grab(QStringLiteral("16_console.png"));

        m_out << "DOCSHOTS DONE " << m_saved << "/" << m_total << "\n";
        return m_saved == m_total ? 0 : 1;
    }

private:
    int fail(const QString& why) {
        m_out << "DOCSHOTS FAIL " << why << "\n";
        return 1;
    }

    QAction* act(const QString& key) const { return m_ribbon ? m_ribbon->action(key) : nullptr; }

    void trigger(const QString& key) {
        if (QAction* a = act(key)) a->trigger();
    }

    void switchTab(int index) {
        if (auto* bar = m_window->findChild<SARibbonBar*>()) bar->setCurrentIndex(index);
        pump(250);
    }

    void chooseAlgo(const QString& kind, const QString& algoId) {
        auto* combo = m_window->findChild<QComboBox*>(QStringLiteral("algorithmCombo_") + kind);
        if (!combo) return;
        const int idx = combo->findData(algoId, Qt::UserRole);
        if (idx >= 0) combo->setCurrentIndex(idx);
    }

    /** 通过主窗口私有槽 onEntitySelected 同步触发“选中实体”完整链路。 */
    void selectEntity(const QString& id) {
        if (id.isEmpty()) return;
        m_doc->setSelected(id);
        QMetaObject::invokeMethod(m_window, "onEntitySelected", Qt::DirectConnection,
                                  Q_ARG(QString, id));
        pump(120);
    }

    QString importAndWait(const QString& path) {
        if (!QFileInfo::exists(path)) return QString();
        const int before = m_doc->ids().size();
        m_window->importPath(path);
        if (!waitFor([&] { return m_doc->ids().size() > before; }, 15000)) return QString();
        // 新导入实体是最后一个
        const QVector<QString> ids = m_doc->ids();
        return ids.isEmpty() ? QString() : ids.last();
    }

    bool runActiveJob(const QString& execKey, int timeoutMs) {
        const int before = m_doc->ids().size();
        trigger(execKey);
        pump(120);
        const bool done = waitFor(
            [&] { return m_doc->ids().size() > before && !m_runner->isRunning(); }, timeoutMs);
        pump(250);
        return done;
    }

    void grab(const QString& name) {
        ++m_total;
        pump(120);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        const QPixmap shot = m_window->grab();
        const QString path = m_dir + QStringLiteral("/") + name;
        const bool ok = !shot.isNull() && shot.save(path);
        if (ok) ++m_saved;
        m_out << "SHOT " << name << " " << shot.width() << "x" << shot.height()
              << (ok ? " saved" : " FAILED") << "\n";
    }

    MainWindow* m_window = nullptr;
    SceneDocument* m_doc = nullptr;
    RibbonSetup* m_ribbon = nullptr;
    AlgoJobRunner* m_runner = nullptr;
    QString m_dir;
    QTextStream m_out;
    int m_total = 0;
    int m_saved = 0;
};

}  // namespace

int runDocShots(MainWindow* window, const QString& outDir) {
    QDir().mkpath(outDir);
    Driver driver(window, outDir);
    return driver.run();
}

}  // namespace pcdv::app
