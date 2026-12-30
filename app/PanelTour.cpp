#include "PanelTour.h"

#include "AiAssistantPanel.h"
#include "AlgoJobRunner.h"
#include "CommandPalette.h"
#include "DBTreeWidget.h"
#include "FeatureListPanel.h"
#include "MainWindow.h"
#include "RibbonSetup.h"
#include "RunHistoryPanel.h"
#include "SceneDocument.h"
#include "ToastHost.h"

#include <QAction>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMetaObject>
#include <QPainter>
#include <QPixmap>
#include <QScrollArea>
#include <QScrollBar>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <SARibbonBar.h>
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

class Tour {
public:
    Tour(MainWindow* window, const QString& dir)
        : m_window(window), m_dir(dir), m_out(stdout) {
        m_doc = window->findChild<SceneDocument*>();
        m_ribbon = window->findChild<RibbonSetup*>();
        m_runner = window->findChild<AlgoJobRunner*>();
    }

    int run() {
        if (!m_doc || !m_ribbon || !m_runner) return fail(QStringLiteral("缺少 SceneDocument/RibbonSetup/AlgoJobRunner"));
        QDir().mkpath(m_dir);
        pump(1400);

        // 01 空态：HUD 引导卡 + 工作上下文条 + 数据树 0/0
        grab(QStringLiteral("01_empty_state.png"));

        // 02 数据树：导入两份点云后按名称筛选
        const QString cubeId = importAndWait(QStringLiteral("samples/cube_rgb.asc"));
        if (cubeId.isEmpty()) return fail(QStringLiteral("导入 cube_rgb.asc 失败"));
        const QString flangeId = importAndWait(QStringLiteral("samples/industrial/flange_pipe.xyz"));
        if (flangeId.isEmpty()) return fail(QStringLiteral("导入 flange_pipe.xyz 失败"));
        pump(600);
        if (auto* filter = m_window->findChild<QLineEdit*>(QStringLiteral("dbTreeFilter"))) {
            filter->setText(QStringLiteral("flange"));
            pump(300);
            grab(QStringLiteral("02_data_tree_filter.png"));
            filter->clear();
            pump(200);
        }
        if (auto* toast = m_window->findChild<ToastHost*>(QStringLiteral("toastHost"))) toast->dismissAll();

        // 03 参数表单：测量页签选特征抽取（标题 + 参数计数 + 重置默认 + 参数列表）
        switchTab(4);
        chooseAlgo(QStringLiteral("measure"), QStringLiteral("measure.feature-extract"));
        selectEntity(flangeId);
        pump(700);
        grab(QStringLiteral("03_params_form.png"));

        // 04 指标表格：真实跑一次特征抽取 → 滚到右栏下方看 结论 / 判据统计 / 四列指标表 / 读数脚注
        if (!runActiveJob(QStringLiteral("exec.measure"), 60000)) return fail(QStringLiteral("特征抽取未完成"));
        pump(900);
        if (auto* scroll = m_window->findChild<QScrollArea*>(QStringLiteral("propertiesScroll"))) {
            if (scroll->verticalScrollBar())
                scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
            pump(350);
            grab(QStringLiteral("04_result_metrics.png"));
            if (scroll->verticalScrollBar()) scroll->verticalScrollBar()->setValue(0);
            pump(150);
        } else {
            grab(QStringLiteral("04_result_metrics.png"));
        }

        // 05 特征列表：选中圆孔行触发高亮
        if (auto* panel = m_window->findChild<FeatureListPanel*>(QStringLiteral("featureListPanel"))) {
            int pick = -1;
            for (int r = 0; r < panel->rowCount(); ++r) {
                if (panel->typeText(r) == QStringLiteral("圆孔")) { pick = r; break; }
            }
            if (pick >= 0) {
                panel->selectRow(pick);
                pump(500);
                grab(QStringLiteral("05_feature_list_highlight.png"));
                panel->selectRow(-1);
                pump(200);
            }
        }

        // 06 属性面板：选中算法结果实体
        const QVector<QString> ids = m_doc->ids();
        if (!ids.isEmpty()) {
            selectEntity(ids.last());
            pump(450);
            grab(QStringLiteral("06_properties_result.png"));
        }

        // 07 运行历史：打开底部 Dock，自动选最近两条同算法对比
        if (auto* hist = m_window->findChild<RunHistoryPanel*>()) {
            trigger(QStringLiteral("record.history"));
            pump(450);
            hist->refresh();
            hist->compareLatestPair();
            pump(500);
            grab(QStringLiteral("07_run_history_compare.png"));
            trigger(QStringLiteral("record.history"));
            pump(250);
        }

        // 08 命令面板（Qt::Popup 顶层窗：截图合成到主窗口上，和真实屏幕观感一致）
        m_window->openCommandPalette();
        pump(350);
        if (auto* palette = m_window->findChild<CommandPalette*>()) {
            if (auto* input = palette->findChild<QLineEdit*>(QStringLiteral("paletteInput"))) {
                input->setText(QStringLiteral("测量"));
                pump(250);
            }
            grab(QStringLiteral("08_command_palette.png"), palette);
            palette->close();
            pump(200);
        }

        // 09 快捷键与操作帮助（F1 内嵌浮层）
        trigger(QStringLiteral("help.shortcuts"));
        pump(400);
        grab(QStringLiteral("09_shortcuts_help.png"));
        trigger(QStringLiteral("help.shortcuts"));
        pump(250);

        // 10 Toast 轻提示（右上角语义色卡片）
        if (auto* toast = m_window->findChild<ToastHost*>(QStringLiteral("toastHost"))) {
            toast->dismissAll();
            m_window->showToast(QStringLiteral("已导出指标：out/exports/flange_pipe_metrics.csv"), QStringLiteral("success"));
            pump(300);
            grab(QStringLiteral("10_toast_notice.png"));
            toast->dismissAll();
            pump(150);
        }

        // 11/12 AI 助手（脚本化内核响应）+ 配置面板
        if (auto* aiPanel = m_window->findChild<AiAssistantPanel*>(QStringLiteral("aiAssistantPanel"))) {
            const QString mockPath = QDir::cleanPath(QDir(QCoreApplication::applicationDirPath())
                                                         .absoluteFilePath(QStringLiteral("../ai/_tour_mock.json")));
            QDir().mkpath(QFileInfo(mockPath).absolutePath());
            QFile mf(mockPath);
            if (mf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                const QJsonArray script{
                    QJsonObject{{QStringLiteral("role"), QStringLiteral("assistant")}, {QStringLiteral("content"), QString()},
                                {QStringLiteral("tool_calls"), QJsonArray{QJsonObject{
                                    {QStringLiteral("id"), QStringLiteral("t1")},
                                    {QStringLiteral("name"), QStringLiteral("explain_run")},
                                    {QStringLiteral("arguments"), QJsonObject{}}}}}},
                    QJsonObject{{QStringLiteral("role"), QStringLiteral("assistant")},
                                {QStringLiteral("content"),
                                 QStringLiteral("最近一次运行已读取：特征抽取 11 个实例、判定「未判定」（无验收阈值），"
                                                "与同算法上一条基线结果一致。可在「运行历史」里选两条做 digest 对比。")}},
                };
                mf.write(QJsonDocument(script).toJson(QJsonDocument::Compact));
                mf.close();
            }
            qputenv("PCDV_AI_MOCK_FILE", mockPath.toUtf8());
            trigger(QStringLiteral("ai.assistant"));
            if (waitFor([&] { return aiPanel->bridgeReady(); }, 20000)) {
                aiPanel->sendMessage(QStringLiteral("解释最近一次运行"));
                waitFor([&] {
                    return !aiPanel->isBusy() &&
                           aiPanel->transcriptText().contains(QStringLiteral("最近一次运行已读取"));
                }, 20000);
                pump(350);
                grab(QStringLiteral("11_ai_assistant.png"));
                aiPanel->openConfig(true);
                pump(300);
                grab(QStringLiteral("12_ai_config_panel.png"));
                aiPanel->openConfig(false);
            }
            trigger(QStringLiteral("ai.assistant"));
            qputenv("PCDV_AI_MOCK_FILE", QByteArray());
            QFile::remove(mockPath);
            pump(250);
        }

        // 13 Console 展开（底部日志）
        QMetaObject::invokeMethod(m_window, "toggleConsole", Qt::DirectConnection, Q_ARG(bool, true));
        pump(400);
        grab(QStringLiteral("13_console_expanded.png"));

        m_out << "PANELSHOTS DONE " << m_saved << "/" << m_total << "\n";
        return m_saved == m_total ? 0 : 1;
    }

private:
    int fail(const QString& why) {
        m_out << "PANELSHOTS FAIL " << why << "\n";
        return 1;
    }

    void trigger(const QString& key) {
        if (QAction* a = m_window->findChild<RibbonSetup*>()->action(key)) a->trigger();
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

    void selectEntity(const QString& id) {
        if (id.isEmpty()) return;
        m_doc->setSelected(id);
        QMetaObject::invokeMethod(m_window, "onEntitySelected", Qt::DirectConnection, Q_ARG(QString, id));
        pump(160);
    }

    QString importAndWait(const QString& path) {
        if (!QFileInfo::exists(path)) return QString();
        const int before = static_cast<int>(m_doc->ids().size());
        m_window->importPath(path);
        if (!waitFor([&] { return m_doc->ids().size() > before; }, 15000)) return QString();
        const QVector<QString> ids = m_doc->ids();
        return ids.isEmpty() ? QString() : ids.last();
    }

    bool runActiveJob(const QString& execKey, int timeoutMs) {
        const int before = static_cast<int>(m_doc->ids().size());
        trigger(execKey);
        pump(120);
        const bool done = waitFor([&] { return m_doc->ids().size() > before && !m_runner->isRunning(); }, timeoutMs);
        pump(250);
        return done;
    }

    void grab(const QString& name, QWidget* popup = nullptr) {
        ++m_total;
        pump(140);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 60);
        QPixmap shot = m_window->grab();
        if (popup && popup->isVisible()) {
            // Qt::Popup 顶层窗不在主窗口 grab 内：按屏幕坐标换算后叠到同一张截图上。
            const QPoint off = m_window->mapFromGlobal(popup->mapToGlobal(QPoint(0, 0)));
            QPainter p(&shot);
            p.drawPixmap(off, popup->grab());
            p.end();
        }
        const QString path = m_dir + QLatin1Char('/') + name;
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

int runPanelTour(MainWindow* window, const QString& outDir) {
    return Tour(window, outDir).run();
}

}  // namespace pcdv::app
