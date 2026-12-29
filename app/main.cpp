/**
 * main.cpp — 仅装配：GL 格式 / 高 DPI / 日志 / Provider 扫描 / 主题 / 主窗口。
 * 任何业务逻辑都在 Controller、Renderer 与后端库中，入口不写业务。
 */

#include "MainWindow.h"
#include "DocShots.h"
#include "PanelTour.h"
#include "SegShots.h"
#include "ReportProbe.h"
#include "ThemeManager.h"
#include "UiSelfCheck.h"

#include "../algo_sdk/ProviderRegistry.h"
#include "../common/Log.h"
#include "../common/Telemetry.h"
#include "../inference/ModelRegistry.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPixmap>
#include <QSurfaceFormat>
#include <QRegularExpression>
#include <QTextStream>
#include <QTimer>

int main(int argc, char* argv[]) {
    QSurfaceFormat format;
    format.setVersion(4, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setDepthBufferSize(24);
    format.setSamples(4);
    format.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    QSurfaceFormat::setDefaultFormat(format);

    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("Hexagon"));
    QCoreApplication::setApplicationName(QStringLiteral("CloudSentry"));
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    if (!pcdv::app::ThemeManager::instance().initialize()) {
        QTextStream(stderr) << QStringLiteral("致命错误：design-tokens.json 未能加载\n");
        return 2;
    }

    const QString root = QCoreApplication::applicationDirPath();
    pcdv::Log::init((root + QStringLiteral("/../logs")).toStdString());
    // 埋点目录与 run 存储同级（<exe>/../telemetry，避免从别处启动时与 out/runs 分家）。
    pcdv::Telemetry::init((root + QStringLiteral("/../telemetry")).toStdString());
    const QString plugins = root + QStringLiteral("/plugins");
    pcdv::ProviderRegistry::instance().scanPlugins(plugins);

    // app 侧 ModelRegistry 单例扫描：backend_status() 的状态灯读这份注册表，
    // 不 scan 会永远显示"模型缺失"（DLL 侧各有自己的单例，由 DLL 内 scan）。
    const QString models = root + QStringLiteral("/../models");
    const size_t nModels = pcdv::ModelRegistry::instance().scan(models.toStdString());
    pcdv::Log::info("main", "模型注册表扫描：" + std::to_string(nModels) + " 条");

    if (QCoreApplication::arguments().contains(QStringLiteral("--selftest"))) {
        const QString report = pcdv::ProviderRegistry::instance().runSelftests(models);
        QTextStream(stdout) << report << "\n";
        return report.contains(QStringLiteral("FAIL")) ? 1 : 0;
    }

    pcdv::app::MainWindow window;
    window.show();

    // 无头验收入口：--uitest 走进程内命中测试；--shot=<png> 用 Qt 自身渲染截图；
    // --open=<文件> 启动即导入样例数据。三者都不依赖窗口是否被别的程序盖住
    // （宿主 IDE 常驻置顶，系统级截屏/合成点击都不可靠）。
    const QStringList args = QCoreApplication::arguments();
    const bool uiTest = args.contains(QStringLiteral("--uitest"));
    QString shotPath;
    QString openPath;
    QString docShotsDir;
    QString probeDir;
    QString probeDataDir;
    QString aiContextPath;
    QString panelShotsDir;
    QString segShotsDir;
    for (const QString& a : args) {
        if (a.startsWith(QStringLiteral("--shot="))) shotPath = a.mid(7);
        else if (a.startsWith(QStringLiteral("--open="))) openPath = a.mid(7);
        else if (a.startsWith(QStringLiteral("--docshots="))) docShotsDir = a.mid(11);
        else if (a.startsWith(QStringLiteral("--panelshots="))) panelShotsDir = a.mid(13);
        else if (a.startsWith(QStringLiteral("--segshots="))) segShotsDir = a.mid(11);
        else if (a.startsWith(QStringLiteral("--probe="))) probeDir = a.mid(8);
        else if (a.startsWith(QStringLiteral("--probe-data="))) probeDataDir = a.mid(13);
        else if (a == QStringLiteral("--ai-context")) aiContextPath = QStringLiteral("default");
        else if (a.startsWith(QStringLiteral("--ai-context="))) aiContextPath = a.mid(13);
    }
    // AI 工作区快照导出：--ai-context[=<file>]（缺省 out/ai/context.json），供外部 MCP/CLI 读取；导出后退出。
    if (!aiContextPath.isEmpty()) {
        int code = 0;
        const QString target = aiContextPath == QStringLiteral("default") ? QString() : aiContextPath;
        QTimer::singleShot(500, &window, [&window, &target, &code]() {
            const bool ok = window.writeAiContext(target);
            QTextStream(stdout) << "AI_CONTEXT " << (ok ? "WROTE " : "FAILED ")
                                << (target.isEmpty() ? QStringLiteral("out/ai/context.json") : target) << "\n";
            code = ok ? 0 : 1;
            QCoreApplication::exit(code);
        });
        return app.exec();
    }
    if (!openPath.isEmpty()) {
        QTimer::singleShot(400, &window, [&window, &openPath]() { window.importPath(openPath); });
    }
    // 测试报告探针：进程内驱动全模块场景，写 probe_result.json + 截图（reports/ 的原始数据源）。
    if (!probeDir.isEmpty()) {
        int code = 0;
        QTimer::singleShot(300, &window, [&window, &probeDir, &probeDataDir, &code]() {
            code = pcdv::app::runReportProbe(&window, probeDir, probeDataDir);
            QCoreApplication::exit(code);
        });
        return app.exec();
    }
    if (!docShotsDir.isEmpty() && !uiTest) {
        int code = 0;
        QTimer::singleShot(300, &window, [&window, &docShotsDir, &code]() {
            code = pcdv::app::runDocShots(&window, docShotsDir);
            QCoreApplication::exit(code);
        });
        return app.exec();
    }
    // 功能面板巡检截图：逐面板状态切换并落盘（与 --docshots 的文档全流程互补）。
    if (!panelShotsDir.isEmpty() && !uiTest) {
        int code = 0;
        QTimer::singleShot(300, &window, [&window, &panelShotsDir, &code]() {
            code = pcdv::app::runPanelTour(&window, panelShotsDir);
            QCoreApplication::exit(code);
        });
        return app.exec();
    }
    // 智能分割巡检截图：真实鼠标事件驱动点/矩形/圆形/套索提示 + 多模型切换 + 导出。
    if (!segShotsDir.isEmpty() && !uiTest) {
        int code = 0;
        QTimer::singleShot(300, &window, [&window, &segShotsDir, &code]() {
            code = pcdv::app::runSegTour(&window, segShotsDir);
            QCoreApplication::exit(code);
        });
        return app.exec();
    }
    if (uiTest || !shotPath.isEmpty()) {
        int code = 0;
        // 导入点云要等 IO + 建 VBO，截图/自检都往后挪，否则抓到的是空场景。
        const int delay = openPath.isEmpty() ? 1000 : 2600;
        QTimer::singleShot(delay, &window, [&window, &shotPath, uiTest, &code]() {
            if (uiTest) {
                const QString report = pcdv::app::runUiSelfCheck(&window);
                QTextStream(stdout) << report << "\n";
                // 不能直接搜 "FAIL"：报告末尾的 "RESULT N PASS 0 FAIL" 本身含这个词，
                // 会让全通过也返回 1。只认 RESULT 行的失败计数。
                static const QRegularExpression kResult(
                    QStringLiteral("RESULT (\\d+) PASS (\\d+) FAIL"));
                const auto m = kResult.match(report);
                code = (m.hasMatch() && m.captured(2) == QStringLiteral("0")) ? 0 : 1;
            }
            if (!shotPath.isEmpty()) {
                const QPixmap shot = window.grab();
                const bool ok = shot.save(shotPath);
                QTextStream(stdout) << "SHOT " << shotPath << " " << shot.width() << "x"
                                    << shot.height() << (ok ? " saved" : " FAILED") << "\n";
            }
            QCoreApplication::exit(code);
        });
        return app.exec();
    }
    return app.exec();
}
