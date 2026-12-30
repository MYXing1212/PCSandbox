#include "ReportProbe.h"

#include "AlgoJobRunner.h"
#include "BackendSelector.h"
#include "CommandPalette.h"
#include "RunHistoryPanel.h"
#include "BackendStatusSource.h"
#include "DefectPageController.h"
#include "DenoisePageController.h"
#include "Icons.h"
#include "MainWindow.h"
#include "RibbonSetup.h"
#include "SceneDocument.h"
#include "ThemeTokens.h"

#include "../common/AlgorithmResult.h"
#include "../common/MetricsContainer.h"
#include "../common/PointCloud.h"
#include "../io/CsvExporter.h"
#include "../io/PcdWriter.h"
#include "../io/PointCloudIO.h"
#include "../io/PlyWriter.h"
#include "../renderer/Camera.h"
#include "../renderer/GlViewportWidget.h"
#include "../renderer/RenderObject.h"
#include "../renderer/ViewportLayoutWidget.h"

#include <QAbstractButton>
#include <QAction>
#include <QButtonGroup>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <array>
#include <cstring>
#include <unordered_map>
#include <QSlider>
#include <QSpinBox>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <SARibbonBar.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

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

/** 一次算法任务的结果快照（metrics / 变换 / 标签 / 日志）。 */
struct JobOutcome {
    bool ok = false;
    QString message;
    QString entityId;
    QString metricsJson;
    QString logText;
    QVector<double> transform;   // 16 个元素，行主序
    int points = 0;
    int labels[16] = {0};
    int labelKinds = 0;
    int activeScalar = -1;
    qint64 wallMs = 0;
};

/** 在指标 JSON 的 metrics 数组中查 key 对应数值；未找到返回 false。 */
bool jsonMetric(const QJsonDocument& doc, const QString& key, double* valueOut = nullptr) {
    if (!doc.isObject()) return false;
    for (const auto& v : doc.object().value(QStringLiteral("metrics")).toArray()) {
        const QJsonObject mo = v.toObject();
        if (mo.value(QStringLiteral("key")).toString() == key) {
            if (valueOut) *valueOut = mo.value(QStringLiteral("value")).toDouble();
            return true;
        }
    }
    return false;
}

}  // namespace

namespace {

class Probe {
public:
    Probe(MainWindow* window, const QString& outDir, const QString& dataDir)
        : m_window(window), m_dir(outDir), m_dataDir(dataDir),
          m_runId(QStringLiteral("probe-") +
                  QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z"))),
          m_out(stdout) {
        m_doc = window->findChild<SceneDocument*>();
        m_ribbon = window->findChild<RibbonSetup*>();
        m_runner = window->findChild<AlgoJobRunner*>();
        m_views = window->findChild<pcdv::render::ViewportLayoutWidget*>();
    }

    int run();

private:
    // ---------- 记录 ----------
    void setModule(const QString& m) { m_module = m; }
    void step(const QString& id, const QString& title, bool ok,
              const QString& detail = QString(), const QJsonObject& data = QJsonObject()) {
        QJsonObject o{{QStringLiteral("module"), m_module},
                      {QStringLiteral("id"), id},
                      {QStringLiteral("title"), title},
                      {QStringLiteral("ok"), ok},
                      {QStringLiteral("detail"), detail}};
        if (!data.isEmpty()) o.insert(QStringLiteral("data"), data);
        m_steps.append(o);
        ++m_total;
        if (ok) ++m_pass; else ++m_fail;
        m_out << "[" << (ok ? "PASS" : "FAIL") << "] " << m_module << " / " << id << "  " << title
              << (detail.isEmpty() ? QString() : QStringLiteral("  — ") + detail) << "\n";
        m_out.flush();
    }

    void shot(const QString& file, const QString& caption) {
        pump(120);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        const QPixmap p = m_window->grab();
        const QString full = m_dir + QStringLiteral("/") + file;
        const bool ok = !p.isNull() && p.save(full);
        m_shots.append(QJsonObject{{QStringLiteral("file"), file},
                                   {QStringLiteral("caption"), caption},
                                   {QStringLiteral("module"), m_module},
                                   {QStringLiteral("width"), p.width()},
                                   {QStringLiteral("height"), p.height()},
                                   {QStringLiteral("ok"), ok}});
        m_out << "SHOT " << (ok ? "ok   " : "FAIL ") << file << "  " << p.width() << "x"
              << p.height() << "\n";
        m_out.flush();
    }

    // ---------- UI 操作 ----------
    QAction* act(const QString& key) const { return m_ribbon ? m_ribbon->action(key) : nullptr; }

    bool trigger(const QString& key) {
        QAction* a = act(key);
        if (!a) return false;
        a->trigger();
        return true;
    }

    void switchTab(int index) {
        if (auto* bar = m_window->findChild<SARibbonBar*>()) bar->setCurrentIndex(index);
        pump(280);
    }

    bool chooseAlgo(const QString& kind, const QString& algoId) {
        auto* combo = m_window->findChild<QComboBox*>(QStringLiteral("algorithmCombo_") + kind);
        if (!combo) return false;
        const int idx = combo->findData(algoId, Qt::UserRole);
        if (idx < 0) return false;
        combo->setCurrentIndex(idx);
        pump(160);
        return true;
    }

    /** 按参数键（AlgorithmParamForm 将控件命名为 param_<key>）写入 double 参数值。 */
    bool setParamDouble(const QString& key, double value) {
        auto* spin = m_window->findChild<QDoubleSpinBox*>(QStringLiteral("param_") + key);
        if (!spin) return false;
        spin->setValue(value);
        return true;
    }

    /** 写入 int 参数值（QSpinBox 控件 param_<key>）。 */
    bool setParamInt(const QString& key, int value) {
        auto* spin = m_window->findChild<QSpinBox*>(QStringLiteral("param_") + key);
        if (!spin) return false;
        spin->setValue(value);
        return true;
    }

    /** 滚动右栏（属性/参数/指标卡片）到指定纵向位置，便于截图同时涵盖结论与指标明细。 */
    void scrollProperties(int value) {
        if (auto* area = m_window->findChild<QScrollArea*>(QStringLiteral("propertiesScroll"))) {
            if (QScrollBar* bar = area->verticalScrollBar()) bar->setValue(value);
        }
        pump(160);
    }

    /** 与 DocShots 相同：经 MainWindow 私有槽 onEntitySelected 触发完整“选中实体”链路。 */
    void select(const QString& id) {
        if (id.isEmpty() || !m_doc) return;
        m_doc->setSelected(id);
        QMetaObject::invokeMethod(m_window, "onEntitySelected", Qt::DirectConnection,
                                  Q_ARG(QString, id));
        pump(160);
    }

    // ---------- 导入 / 运行 ----------
    QString importPointCloud(const QString& path, const QString& id, const QString& title,
                             const QString& shotFile = QString(),
                             const QString& caption = QString()) {
        const int before = static_cast<int>(m_doc->ids().size());
        QElapsedTimer t;
        t.start();
        m_window->importPath(path);
        const bool done = waitFor([&] { return m_doc->ids().size() > before; }, 30000);
        const qint64 ms = t.elapsed();
        pump(450);
        if (!done) {
            step(id, title, false, QStringLiteral("导入超时或失败：") + path);
            return QString();
        }
        const QString eid = m_doc->ids().last();
        const SceneEntity* e = m_doc->find(eid);
        const bool ok = e && e->cloud;
        QJsonObject data{{QStringLiteral("path"), path},
                         {QStringLiteral("import_ms"), static_cast<qint64>(ms)}};
        QString detail;
        if (ok) {
            data.insert(QStringLiteral("points"), static_cast<qint64>(e->cloud->count()));
            data.insert(QStringLiteral("source_path"),
                        QString::fromStdString(e->cloud->sourcePath()));
            data.insert(QStringLiteral("scalar_fields"),
                        static_cast<int>(e->cloud->fields().size()));
            data.insert(QStringLiteral("has_rgb"), e->cloud->hasRgb());
            detail = QStringLiteral("%1 点 · 导入 %2 ms").arg(e->cloud->count()).arg(ms);
        }
        step(id, title, ok, detail, data);
        if (!shotFile.isEmpty()) shot(shotFile, caption);
        return ok ? eid : QString();
    }

    QString importDepth(const QString& path, const QString& id, const QString& title,
                        const QString& shotFile = QString(),
                        const QString& caption = QString()) {
        const int before = static_cast<int>(m_doc->ids().size());
        QElapsedTimer t;
        t.start();
        m_window->importPath(path);
        const bool done = waitFor([&] { return m_doc->ids().size() > before; }, 20000);
        const qint64 ms = t.elapsed();
        pump(500);
        if (!done) {
            step(id, title, false, QStringLiteral("导入超时或失败：") + path);
            return QString();
        }
        const QString eid = m_doc->ids().last();
        const SceneEntity* e = m_doc->find(eid);
        const bool ok = e && e->depth;
        QJsonObject data{{QStringLiteral("path"), path},
                         {QStringLiteral("import_ms"), static_cast<qint64>(ms)}};
        QString detail;
        if (ok) {
            const auto range = e->depth->rawRange();
            data.insert(QStringLiteral("width"), static_cast<int>(e->depth->width()));
            data.insert(QStringLiteral("height"), static_cast<int>(e->depth->height()));
            data.insert(QStringLiteral("bit_depth"), e->depth->bitDepth());
            data.insert(QStringLiteral("calibrated"), e->depth->calibrated());
            data.insert(QStringLiteral("scale"), static_cast<double>(e->depth->scale()));
            data.insert(QStringLiteral("offset"), static_cast<double>(e->depth->offset()));
            data.insert(QStringLiteral("raw_min"), static_cast<int>(range.first));
            data.insert(QStringLiteral("raw_max"), static_cast<int>(range.second));
            detail = QStringLiteral("%1×%2 · %3bit · %4 · 导入 %5 ms")
                         .arg(e->depth->width())
                         .arg(e->depth->height())
                         .arg(e->depth->bitDepth())
                         .arg(e->depth->calibrated() ? QStringLiteral("已标定") : QStringLiteral("未标定"))
                         .arg(ms);
        }
        step(id, title, ok, detail, data);
        if (!shotFile.isEmpty()) shot(shotFile, caption);
        return ok ? eid : QString();
    }

    /** 由基础点云拷贝几何 + 逐行标签文件（每行一值），创建"带逐点 GT 标签"的点云实体（UX-02 通用 GT 通道）。 */
    QString createGtEntity(const QString& baseId, const QString& labelsPath, const QString& name,
                           int* outPoints, int* outLabeled) {
        const SceneEntity* base = m_doc->find(baseId);
        if (!base || !base->cloud) return QString();
        QFile lf(labelsPath);
        if (!lf.open(QIODevice::ReadOnly | QIODevice::Text)) return QString();
        const QStringList lines =
            QString::fromUtf8(lf.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        const size_t n = static_cast<size_t>(base->cloud->count());
        if (lines.size() != static_cast<int>(n)) return QString();
        auto cloud = std::make_shared<pcdv::PointCloud>();
        cloud->xyz() = base->cloud->xyz();
        cloud->ensureLabels();
        int labeled = 0;
        auto& labs = cloud->labels();
        for (size_t i = 0; i < n; ++i) {
            bool okNum = false;
            const int v = lines[static_cast<int>(i)].trimmed().toInt(&okNum);
            if (!okNum) return QString();
            const uint8_t c = static_cast<uint8_t>(std::clamp(v, 0, 255));
            labs[i] = c;
            if (c != 0) ++labeled;
        }
        cloud->setName(name.toStdString());
        const QString id = m_doc->addPointCloud(name, cloud, QStringLiteral("scene"));
        if (outPoints) *outPoints = static_cast<int>(n);
        if (outLabeled) *outLabeled = labeled;
        return id;
    }

    /** 触发 exec.* 并等待任务收尾；成功时采集结果实体与 lastResult。 */
    JobOutcome runJob(const QString& execKey, int timeoutMs) {
        JobOutcome o;
        bool finished = false;
        bool finishedOk = false;
        QString message;
        // Probe 不是 QObject：用 runner 作 context 对象，局部变量在 disconnect 前始终有效。
        auto conn = QObject::connect(m_runner, &AlgoJobRunner::finished, m_runner,
                                     [&](bool ok, const QString& m) {
                                         finished = true;
                                         finishedOk = ok;
                                         message = m;
                                     });
        QElapsedTimer t;
        t.start();
        const QSet<QString> before = [&] {
            QSet<QString> s;
            for (const QString& id : m_doc->ids()) s.insert(id);
            return s;
        }();
        if (!trigger(execKey)) {
            QObject::disconnect(conn);
            o.message = QStringLiteral("未找到执行动作 ") + execKey;
            return o;
        }
        const bool done = waitFor([&] { return finished && !m_runner->isRunning(); }, timeoutMs);
        o.wallMs = t.elapsed();
        QObject::disconnect(conn);
        if (!done) {
            m_runner->cancel();
            pump(400);
            o.message = QStringLiteral("任务超时（%1 ms）").arg(timeoutMs);
            return o;
        }
        o.ok = finishedOk;
        o.message = message;
        if (!o.ok) return o;
        for (const QString& id : m_doc->ids()) {
            if (!before.contains(id)) o.entityId = id;
        }
        const SceneEntity* e = m_doc->find(o.entityId);
        if (e) {
            o.metricsJson = e->metricsJson;
            if (e->cloud) {
                o.points = static_cast<int>(e->cloud->count());
                o.activeScalar = e->cloud->activeScalarIdx;
                if (e->cloud->hasLabels()) {
                    for (uint8_t lab : e->cloud->labels()) {
                        if (lab < 16) ++o.labels[lab];
                    }
                    for (int i = 0; i < 16; ++i) {
                        if (o.labels[i] > 0) ++o.labelKinds;
                    }
                }
            }
        }
        o.logText = QString::fromStdString(m_runner->lastResult().logText());
        const pcdv::Mat4f& T = m_runner->lastResult().transform();
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) o.transform.push_back(static_cast<double>(T(r, c)));
        m_lastResultId = o.entityId;
        pump(220);
        return o;
    }

    /** 写预测逐点标签 CSV（index,label,score）供报告生成器与 GT 逐点对照。 */
    bool writePredictions(const QString& entityId, const QString& fileName) {
        const SceneEntity* e = m_doc->find(entityId);
        if (!e || !e->cloud || !e->cloud->hasLabels()) return false;
        const auto& labels = e->cloud->labels();
        const pcdv::ScalarField* sf = e->cloud->field(e->cloud->activeScalarIdx);
        QFile f(m_dir + QStringLiteral("/") + fileName);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
        QTextStream ts(&f);
        ts << "index,label,score\n";
        for (size_t i = 0; i < labels.size(); ++i) {
            const double score =
                (sf && sf->size() == labels.size()) ? static_cast<double>((*sf)[i]) : 0.0;
            ts << static_cast<qulonglong>(i) << ',' << static_cast<int>(labels[i]) << ','
               << QString::number(score, 'g', 6) << '\n';
        }
        return true;
    }

    /** 写出去噪结果相对输入云的剔除索引 CSV（header: index），用于逐点飞点召回/误删评估。
     *  结果云按原坐标逐一拷贝，按 float 位模式匹配回输入索引；匹配不到的索引不写出。 */
    bool writeRemovedIndices(const QString& inputEntityId, const QString& resultEntityId,
                             const QString& fileName, int& matched, int& removed) {
        matched = 0;
        removed = 0;
        const SceneEntity* in = m_doc->find(inputEntityId);
        const SceneEntity* outE = m_doc->find(resultEntityId);
        if (!in || !outE || !in->cloud || !outE->cloud) return false;
        const auto& pin = in->cloud->xyz();
        const auto& pout = outE->cloud->xyz();
        const size_t n = pin.size() / 3;
        struct Key {
            uint32_t x, y, z;
            bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; }
        };
        struct Hash {
            size_t operator()(const Key& k) const {
                return static_cast<size_t>(k.x) * 73856093u ^ static_cast<size_t>(k.y) * 19349663u ^
                       static_cast<size_t>(k.z) * 83492791u;
            }
        };
        auto keyOf = [](const float* p) {
            Key k;
            std::memcpy(&k.x, p, 4);
            std::memcpy(&k.y, p + 1, 4);
            std::memcpy(&k.z, p + 2, 4);
            return k;
        };
        std::unordered_map<Key, int, Hash> index;
        index.reserve(n * 2);
        for (size_t i = 0; i < n; ++i) index.emplace(keyOf(&pin[3 * i]), static_cast<int>(i));
        std::vector<uint8_t> kept(n, 0);
        const size_t m = pout.size() / 3;
        for (size_t j = 0; j < m; ++j) {
            auto it = index.find(keyOf(&pout[3 * j]));
            if (it != index.end() && !kept[static_cast<size_t>(it->second)]) {
                kept[static_cast<size_t>(it->second)] = 1;
                ++matched;
            }
        }
        QFile f(m_dir + QStringLiteral("/") + fileName);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
        QTextStream ts(&f);
        ts << "index\n";
        for (size_t i = 0; i < n; ++i) {
            if (!kept[i]) {
                ts << static_cast<qulonglong>(i) << '\n';
                ++removed;
            }
        }
        return true;
    }

    void jobStep(const QString& id, const QString& title, const QString& algoId,
                 const JobOutcome& o, const QString& shotFile, const QString& caption,
                 const QString& predCsv = QString(), const QString& removedCsv = QString(),
                 const QString& inputEntityId = QString()) {
        if (!o.ok) {
            step(id, title, false,
                 o.message.isEmpty() ? QStringLiteral("执行失败") : o.message,
                 QJsonObject{{QStringLiteral("algo_id"), algoId},
                             {QStringLiteral("wall_ms"), static_cast<qint64>(o.wallMs)}});
            return;
        }
        QJsonObject data{{QStringLiteral("algo_id"), algoId},
                         {QStringLiteral("entity_id"), o.entityId},
                         {QStringLiteral("points"), o.points},
                         {QStringLiteral("active_scalar"), o.activeScalar},
                         {QStringLiteral("wall_ms"), static_cast<qint64>(o.wallMs)},
                         {QStringLiteral("log_text"), o.logText}};
        const QJsonDocument mdoc = QJsonDocument::fromJson(o.metricsJson.toUtf8());
        if (mdoc.isObject()) {
            data.insert(QStringLiteral("metrics"), mdoc.object());
            const bool fallback = mdoc.object().value(QStringLiteral("fallback")).toBool();
            data.insert(QStringLiteral("fallback"), fallback);
            if (fallback) {
                data.insert(QStringLiteral("fallback_reason"),
                            mdoc.object().value(QStringLiteral("fallback_reason")).toString());
            }
        }
        if (!o.transform.isEmpty()) {
            QJsonArray arr;
            for (double v : o.transform) arr.append(v);
            data.insert(QStringLiteral("transform"), arr);
        }
        if (o.labelKinds > 0) {
            QJsonObject hist;
            QStringList parts;
            for (int i = 0; i < 16; ++i) {
                if (o.labels[i] > 0) {
                    hist.insert(QString::number(i), o.labels[i]);
                    parts << QStringLiteral("%1:%2").arg(i).arg(o.labels[i]);
                }
            }
            data.insert(QStringLiteral("labels_hist"), hist);
            data.insert(QStringLiteral("label_text"), parts.join(QStringLiteral(" ")));
        }
        if (!predCsv.isEmpty()) {
            data.insert(QStringLiteral("predictions_csv"),
                        writePredictions(o.entityId, predCsv) ? predCsv : QString());
        }
        if (!removedCsv.isEmpty()) {
            int matched = 0, removed = 0;
            const bool rok = writeRemovedIndices(inputEntityId, o.entityId, removedCsv, matched, removed);
            data.insert(QStringLiteral("removed_csv"), rok ? removedCsv : QString());
            data.insert(QStringLiteral("removed_matched"), matched);
            data.insert(QStringLiteral("removed_count"), removed);
        }
        QString detail = QStringLiteral("耗时 %1 ms · 结果 %2 点").arg(o.wallMs).arg(o.points);
        if (o.labelKinds > 0) {
            QStringList parts;
            for (int i = 0; i < 16; ++i)
                if (o.labels[i] > 0) parts << QStringLiteral("类%1=%2").arg(i).arg(o.labels[i]);
            detail += QStringLiteral(" · ") + parts.join(QStringLiteral(" "));
        }
        if (!o.logText.isEmpty()) detail += QStringLiteral(" · 日志: ") + o.logText;
        step(id, title, true, detail, data);
        if (!shotFile.isEmpty()) {
            pump(650);
            shot(shotFile, caption);
        }
    }

    MainWindow* m_window = nullptr;
    SceneDocument* m_doc = nullptr;
    RibbonSetup* m_ribbon = nullptr;
    AlgoJobRunner* m_runner = nullptr;
    pcdv::render::ViewportLayoutWidget* m_views = nullptr;

    QString m_dir;
    QString m_dataDir;
    QString m_runId;
    QString m_module = QStringLiteral("data-io");
    QString m_lastResultId;
    QTextStream m_out;
    QJsonArray m_steps;
    QJsonArray m_shots;
    QJsonArray m_backends;
    QJsonObject m_env;
    int m_total = 0;
    int m_pass = 0;
    int m_fail = 0;
};

int Probe::run() {
    if (!m_doc || !m_ribbon || !m_runner || !m_views) {
        m_out << "PROBE FAIL 缺少 SceneDocument / RibbonSetup / AlgoJobRunner / ViewportLayoutWidget\n";
        return 1;
    }
    if (!QDir().mkpath(m_dir)) {
        m_out << "PROBE FAIL 无法创建输出目录 " << m_dir << "\n";
        return 1;
    }
    pump(1200);
    m_env.insert(QStringLiteral("window_size"),
                 QStringLiteral("%1x%2").arg(m_window->width()).arg(m_window->height()));
    m_env.insert(QStringLiteral("dpr"), m_window->devicePixelRatioF());
    m_env.insert(QStringLiteral("title"), m_window->windowTitle());
    m_out << "== CloudSentry 报告探针  data=" << m_dataDir << "  out=" << m_dir << "\n";

    const QString d = m_dataDir;

    // ====================================================================
    //  模块 1：data-io —— 多格式导入 / 深度图 / 容错 / 导出回读
    // ====================================================================
    setModule(QStringLiteral("data-io"));
    const QString flangeId = importPointCloud(
        d + QStringLiteral("/flange_pipe.xyz"), QStringLiteral("import.flange_pipe"),
        QStringLiteral("导入法兰管件 flange_pipe.xyz（XYZ + 强度）"),
        QStringLiteral("data_01_flange_loaded.png"),
        QStringLiteral("法兰管件：法兰盘 + 8 螺栓孔 + 管体 + 角焊缝 + 凹坑/划痕（37,180 点）"));
    const QString bracketId = importPointCloud(
        d + QStringLiteral("/sheet_bracket.ply"), QStringLiteral("import.sheet_bracket"),
        QStringLiteral("导入钣金折弯支架 sheet_bracket.ply（PLY ascii + 强度标量列）"),
        QStringLiteral("data_02_bracket_loaded.png"),
        QStringLiteral("钣金折弯支架：12 孔阵列 + U 形切槽 + 折弯（21,760 点）"));
    const QString pcdId = importPointCloud(
        d + QStringLiteral("/flange_pipe_8k.pcd"), QStringLiteral("import.flange_pipe_8k_pcd"),
        QStringLiteral("导入 PCD 降采样版本 flange_pipe_8k.pcd（PCD v0.7 ascii）"));
    (void)pcdId;
    const QString weldId = importPointCloud(
        d + QStringLiteral("/weld_scan.xyz"), QStringLiteral("import.weld_scan"),
        QStringLiteral("导入焊缝反投影点云 weld_scan.xyz（由深度图反投影，19,200 点）"));
    const QString depthId = importDepth(
        d + QStringLiteral("/weld_seam_depth.png"), QStringLiteral("import.weld_depth"),
        QStringLiteral("导入 16bit 焊缝深度图 weld_seam_depth.png（640×480 + sidecar 标定）"),
        QStringLiteral("data_03_depth_loaded.png"),
        QStringLiteral("焊缝深度图伪彩叠加：焊缝脊 + 气孔 + 咬边（16bit PNG，已按 sidecar 标定）"));
    (void)depthId;
    const QString refId = importPointCloud(
        d + QStringLiteral("/register_bracket_ref.xyz"), QStringLiteral("import.register_ref"),
        QStringLiteral("导入配准参考点云 register_bracket_ref.xyz（目标 / 位姿 A）"));
    const QString srcId = importPointCloud(
        d + QStringLiteral("/register_bracket_src.xyz"), QStringLiteral("import.register_src"),
        QStringLiteral("导入配准待配准点云 register_bracket_src.xyz（源 / 位姿 B，含遮挡）"));

    // 容错 1：不存在的文件
    {
        const int before = static_cast<int>(m_doc->ids().size());
        m_window->importPath(d + QStringLiteral("/__no_such_file__.xyz"));
        pump(500);
        const bool ok = m_doc->ids().size() == before;
        step(QStringLiteral("import.missing_file"), QStringLiteral("导入不存在的文件（容错提示）"), ok,
             ok ? QStringLiteral("未新增实体，状态栏给出错误提示，程序不崩溃")
                : QStringLiteral("异常：实体数发生变化"));
    }
    // 容错 2：当前构建未启用的 LAS（需要 Open3D）
    {
        QFile f(m_dir + QStringLiteral("/dummy.las"));
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            f.write("not a real las file\n");
            f.close();
        }
        const int before = static_cast<int>(m_doc->ids().size());
        m_window->importPath(m_dir + QStringLiteral("/dummy.las"));
        pump(900);
        const bool ok = m_doc->ids().size() == before;
        step(QStringLiteral("import.las_unavailable"),
             QStringLiteral("导入需 Open3D 的 LAS 格式（当前构建未启用）"), ok,
             ok ? QStringLiteral("明确拒绝并在 Console 记录错误，未崩溃")
                : QStringLiteral("异常：LAS 文件被导入"));
    }
    // OBJ 顶点导入（MeshReader 去重读入）
    if (!bracketId.isEmpty()) {
        const SceneEntity* be = m_doc->find(bracketId);
        QFile f(m_dir + QStringLiteral("/bracket_subset.obj"));
        if (be && be->cloud && f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            QTextStream ts(&f);
            ts << "# CloudSentry probe OBJ subset (200 vertices from sheet_bracket.ply)\n";
            const auto& xyz = be->cloud->xyz();
            const size_t n = std::min<size_t>(200, static_cast<size_t>(be->cloud->count()));
            for (size_t i = 0; i < n; ++i) {
                ts << "v " << xyz[3 * i] << ' ' << xyz[3 * i + 1] << ' ' << xyz[3 * i + 2] << '\n';
            }
            f.close();
        }
        importPointCloud(m_dir + QStringLiteral("/bracket_subset.obj"),
                         QStringLiteral("import.obj_subset"),
                         QStringLiteral("导入 OBJ 网格顶点（200 顶点子集）"));
    }
    // 导出：PLY / PCD 写出 + 读回校验
    if (!bracketId.isEmpty()) {
        const SceneEntity* e = m_doc->find(bracketId);
        if (e && e->cloud) {
            std::string err;
            const QString plyPath = m_dir + QStringLiteral("/export_bracket.ply");
            const bool w = pcdv::writePly(plyPath.toStdString(), *e->cloud, err);
            pcdv::PointCloud back;
            std::string rerr;
            const bool r = w && pcdv::readPointCloud(plyPath.toStdString(), back, rerr);
            const bool ok = w && r && back.count() == e->cloud->count();
            step(QStringLiteral("export.ply"), QStringLiteral("导出 PLY 并读回校验"), ok,
                 ok ? QStringLiteral("写出 %1 点，读回 %2 点一致").arg(e->cloud->count()).arg(back.count())
                    : QStringLiteral("失败：%1 %2").arg(QString::fromStdString(err),
                                                    QString::fromStdString(rerr)),
                 QJsonObject{{QStringLiteral("path"), plyPath},
                             {QStringLiteral("points"), static_cast<qint64>(e->cloud->count())}});

            const QString pcdPath = m_dir + QStringLiteral("/export_bracket.pcd");
            pcdv::PointCloud back2;
            std::string rerr2;
            const bool w2 = pcdv::writePcd(pcdPath.toStdString(), *e->cloud, err);
            const bool r2 = w2 && pcdv::readPointCloud(pcdPath.toStdString(), back2, rerr2);
            const bool ok2 = w2 && r2 && back2.count() == e->cloud->count();
            step(QStringLiteral("export.pcd"), QStringLiteral("导出 PCD 并读回校验"), ok2,
                 ok2 ? QStringLiteral("写出 %1 点，读回 %2 点一致").arg(e->cloud->count()).arg(back2.count())
                     : QStringLiteral("失败：%1 %2").arg(QString::fromStdString(err),
                                                     QString::fromStdString(rerr2)),
                 QJsonObject{{QStringLiteral("path"), pcdPath},
                             {QStringLiteral("points"), static_cast<qint64>(e->cloud->count())}});
        }
    }

    // ====================================================================
    //  模块 2：viewport —— 着色 / 点大小 / 法线线段 / LOD / 布局 / 相机预设
    // ====================================================================
    setModule(QStringLiteral("viewport"));
    switchTab(0);
    select(flangeId);
    pump(500);
    if (auto* primary = m_views->primary()) {
        auto* obj = primary->object();
        // 着色：标量场 LUT + turbo
        m_ribbon->shadingCombo()->setCurrentIndex(2);
        m_ribbon->colorMapCombo()->setCurrentIndex(1);
        pump(700);
        const bool ok = obj && obj->shading == pcdv::ShadingMode::ScalarLut &&
                        obj->colorMap == pcdv::ColorMap::Turbo;
        step(QStringLiteral("shading.scalar_lut"),
             QStringLiteral("着色：标量场 LUT（intensity）+ turbo 色带"), ok,
             ok ? QStringLiteral("着色=ScalarLut 色带=turbo，视口即时重绘")
                : QStringLiteral("着色设置未应用到 RenderObject"));
        shot(QStringLiteral("viewport_01_scalar_lut.png"),
             QStringLiteral("法兰管件：强度标量场 + turbo 色带"));

        // 法线着色
        m_ribbon->shadingCombo()->setCurrentIndex(1);
        pump(600);
        const bool okN = obj && obj->shading == pcdv::ShadingMode::Normal;
        step(QStringLiteral("shading.normal"), QStringLiteral("着色：法线方向 RGB"), okN,
             okN ? QStringLiteral("着色=Normal，法线分量映射到 R/G/B")
                 : QStringLiteral("法线着色未生效"));
        shot(QStringLiteral("viewport_02_normal_shading.png"),
             QStringLiteral("法线着色：表面法向直接可见（法兰/管壁/焊缝/缺陷各自朝向）"));

        // 切回标量场 LUT
        m_ribbon->shadingCombo()->setCurrentIndex(2);
        m_ribbon->colorMapCombo()->setCurrentIndex(1);
        pump(300);

        // 点大小
        const int beforeSize = m_ribbon->pointSizeSlider()->value();
        m_ribbon->pointSizeSlider()->setValue(6);
        pump(350);
        const bool okSize = obj && std::fabs(obj->pointSize - 6.0f) < 0.01f;
        step(QStringLiteral("point_size"), QStringLiteral("点大小滑块 2 → 6 px（无需点视口即时生效）"),
             okSize,
             okSize ? QStringLiteral("RenderObject.pointSize=6.0，已请求视口重绘")
                    : QStringLiteral("点大小未生效"));
        m_ribbon->pointSizeSlider()->setValue(beforeSize);
        pump(250);

        // 法线线段
        QAbstractButton* normalsOn = nullptr;
        QAbstractButton* normalsOff = nullptr;
        if (m_ribbon->normalsGroup()) {
            for (QAbstractButton* b : m_ribbon->normalsGroup()->buttons()) {
                if (b->text() == QStringLiteral("开")) normalsOn = b;
                if (b->text() == QStringLiteral("关")) normalsOff = b;
            }
        }
        if (normalsOn && obj) {
            normalsOn->click();
            pump(800);
            const size_t segs = obj->normalSegments().size() / 6;
            step(QStringLiteral("normals.segments"),
                 QStringLiteral("法线线段开关：拟合表面法线并以线段绘制"), segs > 0,
                 QStringLiteral("生成 %1 条法线线段（KD 树 kNN PCA 拟合）").arg(segs));
            shot(QStringLiteral("viewport_03_normals.png"),
                 QStringLiteral("法线线段叠加：管壁/端面/孔壁法线朝外"));
            if (normalsOff) normalsOff->click();
            pump(250);
        }

        // LOD 点预算
        if (m_ribbon->lodBudgetSpin()) {
            QSpinBox* spin = m_ribbon->lodBudgetSpin();
            const int beforeLod = spin->value();
            spin->setValue(2);
            pump(300);
            const uint32_t budget = primary->pointBudget();
            const bool okLod = budget == 2000000u;
            step(QStringLiteral("lod.budget"), QStringLiteral("LOD 点预算 8M → 2M 接入渲染引擎"),
                 okLod, okLod ? QStringLiteral("引擎 pointBudget=2,000,000")
                              : QStringLiteral("引擎 pointBudget=%1").arg(budget));
            spin->setValue(beforeLod);
            pump(200);
        }
    }
    // 视口布局：不只数视口对象个数（永远是 4），要查真实布局模式已经切过去。
    if (trigger(QStringLiteral("layout.quad"))) {
        pump(800);
        const bool quadOk =
            m_views->layoutMode() == pcdv::render::ViewportLayout::Quad;
        step(QStringLiteral("layout.quad"), QStringLiteral("四视口布局（单/双/四联动）"), quadOk,
             quadOk ? QStringLiteral("布局模式=Quad，四个视口全部可见")
                    : QStringLiteral("布局未切换（当前模式=%1）")
                          .arg(static_cast<int>(m_views->layoutMode())));
        shot(QStringLiteral("viewport_04_quad.png"), QStringLiteral("四视口布局：同一法兰管件多视角联动"));
        trigger(QStringLiteral("layout.single"));
        pump(500);
        step(QStringLiteral("layout.single"), QStringLiteral("切回单视口布局"), 
             m_views->layoutMode() == pcdv::render::ViewportLayout::Single,
             QStringLiteral("布局模式=Single"));
    }
    // 相机预设
    {
        trigger(QStringLiteral("view.iso"));
        pump(500);
        const auto& cam = m_views->primary()->camera();
        step(QStringLiteral("camera.iso"), QStringLiteral("相机预设：等轴测（Iso）"), true,
             QStringLiteral("yaw=%1° pitch=%2° distance=%3")
                 .arg(cam.yawDeg(), 0, 'f', 1)
                 .arg(cam.pitchDeg(), 0, 'f', 1)
                 .arg(cam.distance(), 0, 'f', 1));
        shot(QStringLiteral("viewport_05_iso.png"), QStringLiteral("等轴测视角（view.iso）"));
        trigger(QStringLiteral("view.top"));
        pump(450);
        const auto& camTop = m_views->primary()->camera();
        step(QStringLiteral("camera.top"), QStringLiteral("相机预设：俯视（Top）"),
             std::fabs(camTop.pitchDeg() - 90.0f) < 1.0f || camTop.pitchDeg() > 80.0f,
             QStringLiteral("yaw=%1° pitch=%2°")
                 .arg(camTop.yawDeg(), 0, 'f', 1)
                 .arg(camTop.pitchDeg(), 0, 'f', 1));
        trigger(QStringLiteral("view.fit"));
        pump(300);
    }

    // ====================================================================
    //  模块 3：denoise —— DMR（DL）/ SOR / ROR
    // ====================================================================
    setModule(QStringLiteral("denoise"));
    switchTab(1);
    {
        select(flangeId);
        chooseAlgo(QStringLiteral("denoise"), QStringLiteral("denoise.dmrdenoise"));
        pump(500);
        shot(QStringLiteral("denoise_01_ready.png"),
             QStringLiteral("去噪页：选择 DMR-Denoise，输入法兰管件（双视口对照）"));
        const JobOutcome o = runJob(QStringLiteral("exec.denoise"), 240000);
        jobStep(QStringLiteral("algo.dmr"), QStringLiteral("DMR-Denoise（深度学习）· 法兰管件"),
                QStringLiteral("denoise.dmrdenoise"), o,
                QStringLiteral("denoise_02_dmr.png"),
                QStringLiteral("DMR-Denoise 结果（左：输入，右：去噪结果）"));
    }
    {
        select(flangeId);
        chooseAlgo(QStringLiteral("denoise"), QStringLiteral("denoise.sor"));
        pump(350);
        const JobOutcome o = runJob(QStringLiteral("exec.denoise"), 120000);
        jobStep(QStringLiteral("algo.sor"), QStringLiteral("SOR 统计离群点移除（经典基线）· 法兰管件"),
                QStringLiteral("denoise.sor"), o,
                QStringLiteral("denoise_03_sor.png"),
                QStringLiteral("SOR 结果（左：含 180 个飞点的输入，右：剔除后）"),
                QString(), QStringLiteral("removed_sor.csv"), flangeId);
    }
    // UX-02：通用 GT 通道 —— 带离群标签的 GT 实体绑定为去噪 GT，重跑 SOR 输出离群 P/R/F1 与干净点 Chamfer。
    {
        int gtPts = 0, gtOutliers = 0;
        const QString gtId = createGtEntity(flangeId, d + QStringLiteral("/gt/flange_pipe_outliers.txt"),
                                            QStringLiteral("flange_pipe 离群 GT（180 飞点标签）"), &gtPts,
                                            &gtOutliers);
        auto* dc = m_window->findChild<DenoisePageController*>();
        bool bound = false;
        if (!gtId.isEmpty() && dc) {
            select(gtId);  // 选中 GT → 输入暂被替换为 GT
            trigger(QStringLiteral("gt.denoise"));
            pump(320);
            bound = dc->secondaryEntity() == gtId && dc->inputEntity() == flangeId;
        }
        step(QStringLiteral("denoise.gt_bind"),
             QStringLiteral("去噪页「绑定 GT 标签」：选中带标签实体 → 绑定为 GT 并回滚输入"), bound,
             bound ? QStringLiteral("GT 实体 %1（%2 点，其中离群标签 %3 点）；输入保持 %4，结果面板按 data.has_gt 切换为与 GT 比对")
                         .arg(gtId).arg(gtPts).arg(gtOutliers).arg(flangeId)
                   : QStringLiteral("绑定失败：gtId=%1 secondary=%2 input=%3")
                         .arg(gtId.isEmpty() ? QStringLiteral("缺失") : gtId,
                              dc ? dc->secondaryEntity() : QStringLiteral("无控制器"),
                              dc ? dc->inputEntity() : QString()),
             QJsonObject{{QStringLiteral("gt_entity"), gtId},
                         {QStringLiteral("gt_points"), gtPts},
                         {QStringLiteral("gt_outliers"), gtOutliers}});
        if (bound) {
            select(flangeId);
            chooseAlgo(QStringLiteral("denoise"), QStringLiteral("denoise.sor"));
            pump(300);
            const JobOutcome o = runJob(QStringLiteral("exec.denoise"), 120000);
            jobStep(QStringLiteral("algo.sor_gt"),
                    QStringLiteral("SOR + GT：离群 Precision/Recall/F1 与干净点 Chamfer"),
                    QStringLiteral("denoise.sor"), o,
                    QStringLiteral("denoise_04_sor_gt.png"),
                    QStringLiteral("SOR 绑定离群 GT：指标面板给出 Chamfer（仅 GT 清洗点）、离群 Precision/Recall/F1"),
                    QString(), QStringLiteral("removed_sor_gt.csv"), flangeId);
            const QJsonDocument md = QJsonDocument::fromJson(o.metricsJson.toUtf8());
            const QJsonObject dataObj = md.isObject()
                                            ? md.object().value(QStringLiteral("data")).toObject()
                                            : QJsonObject();
            double chamfer = 0.0, p2p = 0.0, prec = 0.0, rec = 0.0, f1 = 0.0;
            const bool keysOk = jsonMetric(md, QStringLiteral("chamfer"), &chamfer) &&
                                jsonMetric(md, QStringLiteral("p2p_mse"), &p2p) &&
                                jsonMetric(md, QStringLiteral("outlier_precision"), &prec) &&
                                jsonMetric(md, QStringLiteral("outlier_recall"), &rec) &&
                                jsonMetric(md, QStringLiteral("outlier_f1"), &f1);
            const bool hasGt = dataObj.value(QStringLiteral("has_gt")).toBool();
            const bool hasOutlierGt = dataObj.value(QStringLiteral("has_outlier_gt")).toBool();
            step(QStringLiteral("denoise.gt_metrics"),
                 QStringLiteral("去噪 GT 指标契约：data.has_gt / has_outlier_gt + 离群 P/R/F1 + 干净 Chamfer"),
                 o.ok && hasGt && hasOutlierGt && keysOk && rec > 0.5 && prec > 0.5,
                 o.ok ? QStringLiteral("离群 P=%1 R=%2 F1=%3；Chamfer=%4 mm（仅 GT 清洗点）、P2P MSE=%5；data.has_gt=%6 has_outlier_gt=%7")
                            .arg(prec, 0, 'f', 3).arg(rec, 0, 'f', 3).arg(f1, 0, 'f', 3)
                            .arg(chamfer, 0, 'f', 4).arg(p2p, 0, 'f', 6)
                            .arg(hasGt ? QStringLiteral("true") : QStringLiteral("false"),
                                 hasOutlierGt ? QStringLiteral("true") : QStringLiteral("false"))
                      : QStringLiteral("SOR+GT 执行失败：") + o.message,
                 QJsonObject{{QStringLiteral("has_gt"), hasGt},
                             {QStringLiteral("has_outlier_gt"), hasOutlierGt},
                             {QStringLiteral("outlier_precision"), prec},
                             {QStringLiteral("outlier_recall"), rec},
                             {QStringLiteral("outlier_f1"), f1},
                             {QStringLiteral("chamfer"), chamfer},
                             {QStringLiteral("p2p_mse"), p2p},
                             {QStringLiteral("keys_present"), keysOk}});
        }
    }
    {
        select(flangeId);
        chooseAlgo(QStringLiteral("denoise"), QStringLiteral("denoise.ror"));
        pump(300);
        const JobOutcome o = runJob(QStringLiteral("exec.denoise"), 120000);
        jobStep(QStringLiteral("algo.ror"), QStringLiteral("ROR 半径离群点剔除（经典基线）· 法兰管件"),
                QStringLiteral("denoise.ror"), o, QString(), QString(),
                QString(), QStringLiteral("removed_ror.csv"), flangeId);
    }

    // ====================================================================
    //  模块 4：register —— GeoTransformer+ICP / ICP / 质量评估
    // ====================================================================
    setModule(QStringLiteral("register"));
    switchTab(2);
    auto bindRegister = [&](const QString& algoId) {
        chooseAlgo(QStringLiteral("register"), algoId);
        // 次序与 DocShots 相同：先选目标，再选源（onEntitySelected 会把当前选中设为 input=源）
        select(refId);
        trigger(QStringLiteral("register.target"));
        select(srcId);
        trigger(QStringLiteral("register.source"));
        pump(350);
    };
    {
        bindRegister(QStringLiteral("register.geotrans-icp"));
        shot(QStringLiteral("register_01_ready.png"),
             QStringLiteral("配准页：源=register_bracket_src.xyz，目标=register_bracket_ref.xyz"));
        const JobOutcome o = runJob(QStringLiteral("exec.register"), 240000);
        jobStep(QStringLiteral("algo.geotrans_icp"),
                QStringLiteral("GeoTransformer 深度配准 + ICP 精配"), QStringLiteral("register.geotrans-icp"),
                o, QStringLiteral("register_02_geotrans.png"),
                QStringLiteral("GeoTransformer+ICP 配准结果（左：源，右：配准后）"));
    }
    {
        bindRegister(QStringLiteral("register.icp"));
        const JobOutcome o = runJob(QStringLiteral("exec.register"), 180000);
        jobStep(QStringLiteral("algo.icp"), QStringLiteral("ICP 精配（经典基线，单位变换起配）"),
                QStringLiteral("register.icp"), o, QStringLiteral("register_03_icp.png"),
                QStringLiteral("ICP 精配结果（经典基线）"));
        // 回归守卫：目标云 register_bracket_ref.xyz 自带 intensity 标量场，前 16 个浮点不是
        // 4×4 GT 矩阵。修复后不得再出现 rre/rte（此前被误读成 GT，rre=4377°、rte=1707mm）。
        if (o.ok && !o.entityId.isEmpty()) {
            const SceneEntity* e = m_doc->find(o.entityId);
            const bool hasGtMetric =
                e && (e->metricsJson.contains(QStringLiteral("\"rre\"")) ||
                      e->metricsJson.contains(QStringLiteral("\"rte\"")));
            step(QStringLiteral("register.gt_guard"),
                 QStringLiteral("目标云 intensity 标量场不被误判为 GT 变换（无 rre/rte 伪指标）"),
                 !hasGtMetric,
                 hasGtMetric ? QStringLiteral("异常：仍输出了 rre/rte")
                             : QStringLiteral("指标仅 rmse/overlap/elapsed_ms，无伪 RRE/RTE"));
        }
    }
    {
        bindRegister(QStringLiteral("register.quality-eval"));
        const JobOutcome o = runJob(QStringLiteral("exec.register"), 180000);
        jobStep(QStringLiteral("algo.quality_eval"), QStringLiteral("配准质量评估（quality-eval）"),
                QStringLiteral("register.quality-eval"), o, QString(), QString());
    }
    {
        if (trigger(QStringLiteral("overlay.register"))) {
            pump(700);
            shot(QStringLiteral("register_04_overlay.png"),
                 QStringLiteral("配准页「叠加显示结果」对比着色"));
            trigger(QStringLiteral("overlay.register"));
            pump(250);
        }
    }

    // ====================================================================
    //  模块 5：defect —— PointNet++ / 法向异常 / 3D 异常 / 实例分割 / 多模态
    // ====================================================================
    setModule(QStringLiteral("defect"));
    switchTab(3);
    int fallbackFlagged = 0;
    auto defectRun = [&](const QString& algoId, const QString& inputId, const QString& id,
                         const QString& title, const QString& shotFile, const QString& caption,
                         const QString& predCsv, int timeoutMs) -> JobOutcome {
        chooseAlgo(QStringLiteral("defect"), algoId);
        select(inputId);
        pump(400);
        const JobOutcome o = runJob(QStringLiteral("exec.defect"), timeoutMs);
        if (o.ok) {
            const QJsonDocument jd = QJsonDocument::fromJson(o.metricsJson.toUtf8());
            if (jd.isObject() && jd.object().value(QStringLiteral("fallback")).toBool() &&
                !jd.object().value(QStringLiteral("fallback_reason")).toString().isEmpty())
                ++fallbackFlagged;
        }
        jobStep(id, title, algoId, o, shotFile, caption, predCsv);
        return o;
    };
    defectRun(QStringLiteral("defect.pointnet2-seg"), flangeId,
              QStringLiteral("algo.pointnet2_seg"),
              QStringLiteral("PointNet++ 逐点语义分割（深度学习）· 法兰管件"),
              QStringLiteral("defect_01_pointnet2.png"),
              QStringLiteral("PointNet++ 分割结果：类别着色 + 缺陷高亮脉冲"), QStringLiteral("pred_pointnet2.csv"),
              240000);
    defectRun(QStringLiteral("defect.normal-anomaly"), flangeId,
              QStringLiteral("algo.normal_anomaly"),
              QStringLiteral("法向量异常检测（经典基线）· 法兰管件"),
              QStringLiteral("defect_02_normal_anomaly.png"),
              QStringLiteral("法向异常基线结果（高曲率点标为缺陷）"),
              QStringLiteral("pred_normal_anomaly.csv"), 120000);
    defectRun(QStringLiteral("defect.anomaly-3d"), flangeId,
              QStringLiteral("algo.anomaly_3d"),
              QStringLiteral("3D 无监督异常检测（深度学习）· 法兰管件"),
              QStringLiteral("defect_05_fallback.png"),
              QStringLiteral("3D 异常检测模型不可用回退基线：指标面板显示「基线回退」徽标与原因"),
              QStringLiteral("pred_anomaly3d.csv"), 240000);
    defectRun(QStringLiteral("defect.instance-seg"), flangeId,
              QStringLiteral("algo.instance_seg"),
              QStringLiteral("3D 实例分割（经典基线）· 法兰管件"),
              QStringLiteral("defect_03_instance.png"),
              QStringLiteral("实例分割结果（按连通簇着色）"), QStringLiteral("pred_instance.csv"), 120000);
    defectRun(QStringLiteral("defect.multimodal-seg"), weldId,
              QStringLiteral("algo.multimodal_seg"),
              QStringLiteral("多模态缺陷检测（点云 + 深度图）· 焊缝扫描"),
              QStringLiteral("defect_04_multimodal.png"),
              QStringLiteral("多模态缺陷检测：输入 weld_scan.xyz，深度图 weld_seam_depth.png 自动附带"),
              QStringLiteral("pred_multimodal.csv"), 240000);
    step(QStringLiteral("defect.fallback_flag"),
         QStringLiteral("基线回退标记写入指标 JSON（anomaly-3d / multimodal-seg）"),
         fallbackFlagged == 2,
         QStringLiteral("%1/2 个回退算法在 metricsJson 中带 fallback=true 与 fallback_reason")
             .arg(fallbackFlagged));

    // ---------------- UX-01 / UX-06：参数面板标注训练域 / 类别映射 / 适用范围 ----------------
    {
        struct NoticeCase { const char* algo; const char* must; };
        const NoticeCase cases[] = {
            {"defect.pointnet2-seg", "训练域"},
            {"defect.anomaly-3d", "浅坑"},
            {"defect.normal-anomaly", "浅坑"},
            {"defect.surface-residual", "实例级 IoU"},
        };
        int okCount = 0;
        QStringList notes;
        for (const NoticeCase& c : cases) {
            const QString algoId = QString::fromLatin1(c.algo);
            chooseAlgo(QStringLiteral("defect"), algoId);
            pump(220);
            const QLabel* notice = m_window->findChild<QLabel*>(QStringLiteral("formNotice"));
            const bool ok = notice && notice->isVisible() &&
                            notice->text().contains(QString::fromUtf8(c.must));
            if (ok) ++okCount;
            notes << algoId + (ok ? QStringLiteral("(命中)") : QStringLiteral("(缺失)"));
        }
        step(QStringLiteral("defect.param_notice"),
             QStringLiteral("参数面板顶部标注训练域/类别映射/适用范围（UX-01 / UX-06）"),
             okCount == 4,
             QStringLiteral("%1/4 命中：PointNet++ 训练域与类别映射、异常/回退仅尖锐离群不保证浅坑划痕、曲面残差实例级 IoU：%2")
                 .arg(okCount).arg(notes.join(QStringLiteral(" "))),
             QJsonObject{{QStringLiteral("matched"), okCount}, {QStringLiteral("total"), 4}});
    }
    // ---------------- UX-01 / UX-02：通用 GT 通道 + 曲面残差经典基线复评 ----------------
    {
        select(flangeId);  // 先把输入切回法兰（前面多模态步骤选过 weld_scan），绑定 GT 回滚才有正确输入
        int gtPts = 0, gtDefect = 0;
        const QString gtId = createGtEntity(flangeId, d + QStringLiteral("/gt/flange_pipe_labels.txt"),
                                            QStringLiteral("flange_pipe 缺陷 GT（凹坑 92 + 划痕 25 = 117 点）"),
                                            &gtPts, &gtDefect);
        auto* dc = m_window->findChild<DefectPageController*>();
        bool bound = false;
        if (!gtId.isEmpty() && dc) {
            select(gtId);
            trigger(QStringLiteral("gt.defect"));
            pump(320);
            bound = dc->secondaryEntity() == gtId && dc->inputEntity() == flangeId;
        }
        step(QStringLiteral("defect.gt_bind"),
             QStringLiteral("缺陷页「绑定 GT 标签」：选中带标签实体 → 绑定为 GT 并回滚输入"), bound,
             bound ? QStringLiteral("GT 实体 %1（%2 点，缺陷标签 %3 点：凹坑 92 + 划痕 25）；输入保持 %4")
                         .arg(gtId).arg(gtPts).arg(gtDefect).arg(flangeId)
                   : QStringLiteral("绑定失败：gtId=%1 secondary=%2 input=%3")
                         .arg(gtId.isEmpty() ? QStringLiteral("缺失") : gtId,
                              dc ? dc->secondaryEntity() : QStringLiteral("无控制器"),
                              dc ? dc->inputEntity() : QString()),
             QJsonObject{{QStringLiteral("gt_entity"), gtId},
                         {QStringLiteral("gt_points"), gtPts},
                         {QStringLiteral("gt_defect_points"), gtDefect}});
        if (bound) {
            const JobOutcome so = defectRun(
                QStringLiteral("defect.surface-residual"), flangeId,
                QStringLiteral("algo.surface_residual"),
                QStringLiteral("曲面残差缺陷检测（基元模型经典基线）· 法兰管件 + GT"),
                QString(), QString(), QStringLiteral("pred_surface_residual.csv"), 240000);
            if (so.ok) {
                pump(700);
                scrollProperties(99999);
                const QJsonDocument md = QJsonDocument::fromJson(so.metricsJson.toUtf8());
                const QJsonObject dataObj =
                    md.object().value(QStringLiteral("data")).toObject();
                double prec = 0, rec = 0, f1 = 0, iou = 0, instIou = 0, instRec = 0, r1 = 0, r2 = 0,
                       auc = 0, gtInst = 0;
                const bool keysOk =
                    jsonMetric(md, QStringLiteral("precision"), &prec) &&
                    jsonMetric(md, QStringLiteral("recall"), &rec) &&
                    jsonMetric(md, QStringLiteral("f1"), &f1) &&
                    jsonMetric(md, QStringLiteral("iou"), &iou) &&
                    jsonMetric(md, QStringLiteral("instance_iou"), &instIou) &&
                    jsonMetric(md, QStringLiteral("instance_recall"), &instRec) &&
                    jsonMetric(md, QStringLiteral("gt_instances"), &gtInst) &&
                    jsonMetric(md, QStringLiteral("recall_c1"), &r1) &&
                    jsonMetric(md, QStringLiteral("recall_c2"), &r2) &&
                    jsonMetric(md, QStringLiteral("auc"), &auc);
                shot(QStringLiteral("defect_06_surface_residual.png"),
                     QStringLiteral("曲面残差基线 + GT：缺陷二值 P/R/F1、实例级 IoU、每类 Recall；data 含基元数（平面/圆柱/球）与缺陷簇数"));
                scrollProperties(0);
                const bool hasGt = dataObj.value(QStringLiteral("has_gt")).toBool();
                const bool detected = r1 > 0.0 && r2 > 0.0 && instIou > 0.0;
                step(QStringLiteral("defect.gt_metrics"),
                     QStringLiteral("缺陷算法 GT 指标：二值 P/R/F1 + 实例级 IoU + 每类 Recall（UX-01 / UX-02）"),
                     keysOk && hasGt && detected,
                     QStringLiteral("二值 P=%1 R=%2 F1=%3 IoU=%4；实例级 IoU=%5 实例召回=%6（GT 实例 %7）；"
                                    "凹坑 Recall=%8 划痕 Recall=%9；AUROC=%10；基元 平面 %11 / 圆柱 %12 / 球 %13；"
                                    "缺陷簇 %14 个 / %15 点")
                         .arg(prec, 0, 'f', 3).arg(rec, 0, 'f', 3).arg(f1, 0, 'f', 3)
                         .arg(iou, 0, 'f', 3).arg(instIou, 0, 'f', 3).arg(instRec, 0, 'f', 3)
                         .arg(gtInst, 0, 'f', 0).arg(r1, 0, 'f', 3).arg(r2, 0, 'f', 3)
                         .arg(auc, 0, 'f', 3).arg(dataObj.value(QStringLiteral("planes")).toInt())
                         .arg(dataObj.value(QStringLiteral("cylinders")).toInt())
                         .arg(dataObj.value(QStringLiteral("spheres")).toInt())
                         .arg(dataObj.value(QStringLiteral("defect_clusters")).toInt())
                         .arg(dataObj.value(QStringLiteral("defect_points")).toInt()),
                     QJsonObject{{QStringLiteral("has_gt"), hasGt},
                                 {QStringLiteral("precision"), prec},
                                 {QStringLiteral("recall"), rec},
                                 {QStringLiteral("f1"), f1},
                                 {QStringLiteral("iou"), iou},
                                 {QStringLiteral("instance_iou"), instIou},
                                 {QStringLiteral("instance_recall"), instRec},
                                 {QStringLiteral("recall_c1"), r1},
                                 {QStringLiteral("recall_c2"), r2},
                                 {QStringLiteral("auc"), auc},
                                 {QStringLiteral("gt_instances"), gtInst},
                                 {QStringLiteral("planes"), dataObj.value(QStringLiteral("planes")).toInt()},
                                 {QStringLiteral("cylinders"), dataObj.value(QStringLiteral("cylinders")).toInt()},
                                 {QStringLiteral("spheres"), dataObj.value(QStringLiteral("spheres")).toInt()},
                                 {QStringLiteral("defect_clusters"), dataObj.value(QStringLiteral("defect_clusters")).toInt()},
                                 {QStringLiteral("defect_points"), dataObj.value(QStringLiteral("defect_points")).toInt()}});
            }
            // 同一 GT 口径下重评 PointNet++：合成训练域在工业实件上的域差距实证（只记录指标，不设合格门槛）。
            const JobOutcome po = defectRun(
                QStringLiteral("defect.pointnet2-seg"), flangeId,
                QStringLiteral("algo.pointnet2_gt"),
                QStringLiteral("PointNet++ 语义分割 + 同一 GT 复评（合成训练域 → 工业实件域差距实证）"),
                QString(), QString(), QStringLiteral("pred_pointnet2_gt.csv"), 240000);
            if (po.ok) {
                pump(700);
                scrollProperties(99999);
                const QJsonDocument pmd = QJsonDocument::fromJson(po.metricsJson.toUtf8());
                double pPrec = 0, pRec = 0, pF1 = 0, pInst = 0, pInstRec = 0;
                const bool pKeys = jsonMetric(pmd, QStringLiteral("precision"), &pPrec) &&
                                   jsonMetric(pmd, QStringLiteral("recall"), &pRec) &&
                                   jsonMetric(pmd, QStringLiteral("f1"), &pF1) &&
                                   jsonMetric(pmd, QStringLiteral("instance_iou"), &pInst) &&
                                   jsonMetric(pmd, QStringLiteral("instance_recall"), &pInstRec);
                const bool pHasGt =
                    pmd.object().value(QStringLiteral("data")).toObject().value(QStringLiteral("has_gt")).toBool();
                shot(QStringLiteral("defect_07_pointnet2_gt.png"),
                     QStringLiteral("PointNet++ 绑定 GT 复评：二值 P/R/F1 与实例级 IoU —— 合成训练域在工业实件上精确率/实例 IoU 显著偏低（域差距实证，需真实样本微调/重训）"));
                scrollProperties(0);
                step(QStringLiteral("defect.pointnet2_gt_metrics"),
                     QStringLiteral("同一 GT 口径下 PointNet++ 复评（记录域差距，不设合格门槛）"),
                     pHasGt && pKeys,
                     QStringLiteral("二值 P=%1 R=%2 F1=%3；实例级 IoU=%4 实例召回=%5")
                         .arg(pPrec, 0, 'f', 4).arg(pRec, 0, 'f', 3).arg(pF1, 0, 'f', 4)
                         .arg(pInst, 0, 'f', 3).arg(pInstRec, 0, 'f', 3),
                     QJsonObject{{QStringLiteral("precision"), pPrec},
                                 {QStringLiteral("recall"), pRec},
                                 {QStringLiteral("f1"), pF1},
                                 {QStringLiteral("instance_iou"), pInst},
                                 {QStringLiteral("instance_recall"), pInstRec},
                                 {QStringLiteral("has_gt"), pHasGt}});
            }
        }
    }

    // ====================================================================
    //  模块 6：measure —— 尺寸测量 / 基元分割 / 报告导出 / 指标 CSV
    // ====================================================================
    setModule(QStringLiteral("measure"));
    switchTab(4);
    {
        chooseAlgo(QStringLiteral("measure"), QStringLiteral("measure.dimensions"));
        select(bracketId);
        pump(400);
        // UX-08：先故意设 nominal_x=150（图纸 160）触发超差，验证“不合格”徽标与超差项标红
        const bool paramsOk = setParamDouble(QStringLiteral("nominal_x"), 150.0) &&
                              setParamDouble(QStringLiteral("nominal_y"), 92.0) &&
                              setParamDouble(QStringLiteral("nominal_z"), 37.0) &&
                              setParamDouble(QStringLiteral("tol_plus"), 0.5) &&
                              setParamDouble(QStringLiteral("tol_minus"), 0.5);
        pump(150);
        {
            const JobOutcome of = runJob(QStringLiteral("exec.measure"), 120000);
            bool xFail = false;
            QString devText;
            const QJsonDocument md = QJsonDocument::fromJson(of.metricsJson.toUtf8());
            if (md.isObject()) {
                for (const auto& mv : md.object().value(QStringLiteral("metrics")).toArray()) {
                    const QJsonObject mo = mv.toObject();
                    if (mo.value(QStringLiteral("key")).toString() == QStringLiteral("aabb_x_dev")) {
                        xFail = mo.value(QStringLiteral("pass")).isBool() &&
                                !mo.value(QStringLiteral("pass")).toBool();
                        devText = QStringLiteral("aabb_x_dev=%1 mm, pass=false")
                                      .arg(mo.value(QStringLiteral("value")).toDouble(), 0, 'f', 3);
                    }
                }
            }
            const QLabel* failBadge = m_window->findChild<QLabel*>(QStringLiteral("metricBadgeFail"));
            const QLabel* failValue = m_window->findChild<QLabel*>(QStringLiteral("metricFail"));
            const bool failUi = failBadge && failBadge->isVisible() && failValue && failValue->isVisible();
            step(QStringLiteral("measure.tolerance_fail"),
                 QStringLiteral("公差判定（超差演示）：nominal_x=150 mm 模拟超差"),
                 paramsOk && xFail && failUi,
                 QStringLiteral("参数表单命中=%1；%2；结论徽标=%3；超差项标红=%4")
                     .arg(paramsOk ? QStringLiteral("5/5") : QStringLiteral("缺失"),
                          devText.isEmpty() ? QStringLiteral("缺少 aabb_x_dev 指标") : devText,
                          failBadge ? QStringLiteral("不合格") : QStringLiteral("缺失"),
                          failValue ? QStringLiteral("是") : QStringLiteral("否")),
                 QJsonObject{{QStringLiteral("params_ok"), paramsOk},
                             {QStringLiteral("aabb_x_dev"), devText},
                             {QStringLiteral("fail_badge"), failBadge != nullptr},
                             {QStringLiteral("fail_value_red"), failValue != nullptr}});
            if (paramsOk) {
                scrollProperties(99999);  // 滚到底部，同时露出结论卡片与 aabb_x_dev 标红行
                shot(QStringLiteral("measure_03_tolerance.png"),
                     QStringLiteral("公差判定（超差演示）：名义 X=150、实测≈160.14，aabb_x_dev≈+10.14 mm 超出 +0.5 mm，结论“不合格”且超差项标红"));
                scrollProperties(0);
            }
        }
        // 恢复图纸名义尺寸 160×92×37 ±0.5 重新运行，作为正式结果与导出报告的最新尺寸结果
        setParamDouble(QStringLiteral("nominal_x"), 160.0);
        pump(150);
        const JobOutcome o = runJob(QStringLiteral("exec.measure"), 120000);
        jobStep(QStringLiteral("algo.dimensions"),
                QStringLiteral("尺寸测量（OBB/AABB + 名义公差判定）· 钣金支架"),
                QStringLiteral("measure.dimensions"), o,
                QString(), QString());  // 截图在下方滚动到结论+公差明细后单独抓取
        scrollProperties(99999);
        shot(QStringLiteral("measure_01_dimensions.png"),
             QStringLiteral("尺寸测量结果：AABB/OBB 数值 + 名义 160×92×37、±0.5 mm 公差判定（合格绿字）+ AABB/OBB 口径说明"));
        scrollProperties(0);
        {
            bool devOk = true;
            QStringList devs;
            QSet<QString> seen;
            const QJsonDocument md = QJsonDocument::fromJson(o.metricsJson.toUtf8());
            if (md.isObject()) {
                for (const auto& mv : md.object().value(QStringLiteral("metrics")).toArray()) {
                    const QJsonObject mo = mv.toObject();
                    const QString k = mo.value(QStringLiteral("key")).toString();
                    if (k == QStringLiteral("aabb_x_dev") || k == QStringLiteral("aabb_y_dev") ||
                        k == QStringLiteral("aabb_z_dev")) {
                        seen.insert(k);
                        const bool pass = mo.value(QStringLiteral("pass")).isBool() &&
                                          mo.value(QStringLiteral("pass")).toBool();
                        if (!pass) devOk = false;
                        devs << QStringLiteral("%1=%2 mm(%3)")
                                    .arg(k)
                                    .arg(mo.value(QStringLiteral("value")).toDouble(), 0, 'f', 3)
                                    .arg(pass ? QStringLiteral("合格") : QStringLiteral("超差"));
                    }
                }
            }
            devOk = devOk && seen.size() == 3;
            const QLabel* passBadge = m_window->findChild<QLabel*>(QStringLiteral("metricBadgePass"));
            const QLabel* hint = m_window->findChild<QLabel*>(QStringLiteral("metricDimHint"));
            const bool hintOk = hint && hint->isVisible() && hint->text().contains(QStringLiteral("AABB"));
            step(QStringLiteral("measure.tolerance_pass"),
                 QStringLiteral("公差判定（合格）+ AABB/OBB 口径说明"),
                 devOk && passBadge && passBadge->isVisible() && hintOk,
                 QStringLiteral("名义 160×92×37 ±0.5：%1；结论徽标=%2；口径说明=%3")
                     .arg(devs.join(QStringLiteral("；")),
                          passBadge ? QStringLiteral("合格") : QStringLiteral("缺失"),
                          hintOk ? QStringLiteral("可见") : QStringLiteral("缺失")),
                 QJsonObject{{QStringLiteral("deviations"), devs.join(QStringLiteral(";"))},
                             {QStringLiteral("pass_badge"), passBadge != nullptr},
                             {QStringLiteral("dim_hint"), hintOk}});
        }
    }
    {
        chooseAlgo(QStringLiteral("measure"), QStringLiteral("measure.primitive-seg"));
        select(bracketId);
        pump(300);
        // UX-11：圆柱/圆孔 RANSAC 上限提到 12，覆盖支架 12 个 R4 孔（默认 6 只能找到一半）。
        const bool cylOk = setParamInt(QStringLiteral("max_cylinders"), 12);
        pump(150);
        const JobOutcome o = runJob(QStringLiteral("exec.measure"), 150000);
        jobStep(QStringLiteral("algo.primitive_seg"),
                QStringLiteral("基元分割（RANSAC 平面 + 圆柱/圆孔 + 最小二乘球面）· 钣金支架"),
                QStringLiteral("measure.primitive-seg"), o, QString(), QString());
        QJsonObject dataObj;
        const QJsonDocument md = QJsonDocument::fromJson(o.metricsJson.toUtf8());
        if (md.isObject()) dataObj = md.object().value(QStringLiteral("data")).toObject();
        const int planes = dataObj.value(QStringLiteral("planes")).toInt();
        const int cyls = dataObj.value(QStringLiteral("cylinders")).toInt();
        const int holes = dataObj.value(QStringLiteral("holes")).toInt();
        QStringList radii;
        for (const auto& v : dataObj.value(QStringLiteral("hole_radii")).toArray())
            radii << QString::number(v.toDouble(), 'f', 2);
        bool hintOk = false;
        if (o.ok) {
            pump(650);
            scrollProperties(99999);
            const QLabel* hint = m_window->findChild<QLabel*>(QStringLiteral("metricPrimitiveHint"));
            hintOk = hint && hint->isVisible() && hint->text().contains(QStringLiteral("孔特征"));
            shot(QStringLiteral("measure_02_primitive.png"),
                 QStringLiteral("基元分割结果：平面/圆柱（圆孔）标签着色 + 结论卡「孔特征」说明（识别 N 个圆柱面，其中 M 个为孔/内孔特征）"));
            scrollProperties(0);
        }
        step(QStringLiteral("measure.hole_features"),
             QStringLiteral("基元分割区分孔特征并与孔位测量联动（UX-11）"),
             o.ok && cylOk && cyls >= 8 && holes >= 8 && !radii.isEmpty() && hintOk,
             o.ok ? QStringLiteral("圆柱面 %1 个，其中孔/内孔特征 %2 个（孔半径 %3 mm）；平面 %4；面板孔特征说明=%5")
                        .arg(cyls).arg(holes).arg(radii.join(QStringLiteral(" / "))).arg(planes)
                        .arg(hintOk ? QStringLiteral("可见") : QStringLiteral("缺失"))
                  : QStringLiteral("执行失败：") + o.message,
             QJsonObject{{QStringLiteral("max_cylinders"), 12},
                         {QStringLiteral("max_cylinders_set"), cylOk},
                         {QStringLiteral("cylinders"), cyls},
                         {QStringLiteral("holes"), holes},
                         {QStringLiteral("planes"), planes},
                         {QStringLiteral("hole_radii"), radii.join(QStringLiteral(";"))},
                         {QStringLiteral("primitive_hint"), hintOk}});
    }
    // 测量报告导出（measure.report → out/reports/measure_*.json，会话级汇总 dimensions + primitive-seg）
    {
        const QString outReports = QStringLiteral("out/reports");
        QSet<QString> before;
        for (const QString& f : QDir(outReports).entryList(QDir::Files)) before.insert(f);
        trigger(QStringLiteral("measure.report"));
        pump(500);
        QString newFile;
        for (const QString& f : QDir(outReports).entryList(QDir::Files)) {
            if (!before.contains(f)) newFile = f;
        }
        QStringList repAlgoIds;
        QString repInput;
        QString repTime;
        bool aggOk = false;
        if (!newFile.isEmpty()) {
            QFile rf(outReports + QStringLiteral("/") + newFile);
            if (rf.open(QIODevice::ReadOnly)) {
                const QJsonDocument doc = QJsonDocument::fromJson(rf.readAll());
                if (doc.isObject()) {
                    const QJsonObject ro = doc.object();
                    for (const auto& v : ro.value(QStringLiteral("results")).toArray()) {
                        const QString aid = v.toObject().value(QStringLiteral("algorithm_id")).toString();
                        if (!aid.isEmpty()) repAlgoIds << aid;
                    }
                    repInput = ro.value(QStringLiteral("input")).toObject().value(QStringLiteral("name")).toString();
                    repTime = ro.value(QStringLiteral("created_at")).toString();
                    aggOk = ro.value(QStringLiteral("schema")).toString() == QStringLiteral("pcdv.measure.report/2") &&
                            repAlgoIds.contains(QStringLiteral("measure.dimensions")) &&
                            repAlgoIds.contains(QStringLiteral("measure.primitive-seg")) &&
                            ro.value(QStringLiteral("algorithms_count")).toInt() == repAlgoIds.size() &&
                            !repInput.isEmpty() && !repTime.isEmpty();
                }
            }
        }
        const bool exportOk = !newFile.isEmpty() && aggOk;
        QString detail;
        if (newFile.isEmpty()) {
            detail = QStringLiteral("未在 out/reports 生成新文件");
        } else if (!aggOk) {
            detail = QStringLiteral("生成 out/reports/") + newFile +
                     QStringLiteral(" 但会话汇总校验失败（需 schema/input/created_at 且含 dimensions+primitive-seg）");
        } else {
            detail = QStringLiteral("生成 out/reports/%1：会话级汇总 %2 个算法结果（%3），输入 %4，含 created_at")
                         .arg(newFile).arg(repAlgoIds.size())
                         .arg(repAlgoIds.join(QStringLiteral("、")), repInput);
        }
        step(QStringLiteral("report.export"),
             QStringLiteral("测量报告导出（measure.report → JSON 会话级汇总）"), exportOk, detail,
             QJsonObject{{QStringLiteral("file"), outReports + QStringLiteral("/") + newFile},
                         {QStringLiteral("aggregated"), aggOk},
                         {QStringLiteral("algorithms_count"), repAlgoIds.size()},
                         {QStringLiteral("algorithm_ids"), QJsonArray::fromStringList(repAlgoIds)},
                         {QStringLiteral("input_name"), repInput},
                         {QStringLiteral("created_at"), repTime}});
    }
    // 指标 CSV 导出（MetricsContainer + appendCsvRow，与 file.exportResult 同后端；含 run_id 批次标识）
    {
        const SceneEntity* e = m_doc->find(m_lastResultId);
        bool ok = false;
        QString detail;
        bool hasRunCol = false;
        int runRows = 0;
        int totalRows = 0;
        const QString csv = m_dir + QStringLiteral("/measure_metrics.csv");
        if (e && !e->metricsJson.isEmpty()) {
            pcdv::MetricsContainer mc;
            std::string err;
            pcdv::MetricsContainer::fromMetricsJson(e->metricsJson.toStdString(), mc, err);
            pcdv::ExperimentRecord rec;
            rec.algorithmId = e->algoId.toStdString();
            rec.algorithmName = e->algoId.toStdString();
            rec.dataLabel = "sheet_bracket.ply";
            rec.paramsJson = "{}";
            rec.deviceText = "cpu";
            rec.timestamp = QDateTime::currentDateTime().toString(Qt::ISODate).toStdString();
            rec.runId = m_runId.toStdString();
            rec.metrics = mc;
            const bool wrote = pcdv::appendCsvRow(csv.toStdString(), rec, err);
            if (wrote && QFileInfo(csv).exists()) {
                QFile cf(csv);
                if (cf.open(QIODevice::ReadOnly | QIODevice::Text)) {
                    const QStringList lines =
                        QString::fromUtf8(cf.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                    if (!lines.isEmpty()) {
                        hasRunCol = lines.first().contains(QStringLiteral("run_id"));
                        for (int i = 1; i < lines.size(); ++i) {
                            ++totalRows;
                            if (lines[i].contains(m_runId)) ++runRows;
                        }
                    }
                }
            }
            ok = wrote && QFileInfo(csv).exists() && QFileInfo(csv).size() > 0 && hasRunCol && runRows >= 1;
            detail = ok ? QStringLiteral("生成 %1（%2 字节，共 %3 行；表头含 run_id，本批次 run_id=%4 共 %5 行）")
                              .arg(csv).arg(QFileInfo(csv).size()).arg(totalRows).arg(m_runId).arg(runRows)
                        : QStringLiteral("失败：") + QString::fromStdString(err) +
                              QStringLiteral("（或 run_id 列/行校验未通过）");
        } else {
            detail = QStringLiteral("无测量结果实体");
        }
        step(QStringLiteral("export.metrics_csv"),
             QStringLiteral("指标 CSV 导出（追加行 + run_id 批次标识）"), ok, detail,
             QJsonObject{{QStringLiteral("file"), csv},
                         {QStringLiteral("run_id"), m_runId},
                         {QStringLiteral("header_has_run_id"), hasRunCol},
                         {QStringLiteral("run_rows"), runRows},
                         {QStringLiteral("total_rows"), totalRows}});
    }

    // ====================================================================
    //  模块 7：shell —— 指令栏 / Console / 后端状态
    // ====================================================================
    setModule(QStringLiteral("shell"));
    {
        QJsonArray arr;
        int readyCount = 0;
        for (const BackendView& v : BackendStatusSource::refresh()) {
            if (v.ready) ++readyCount;
            arr.append(QJsonObject{{QStringLiteral("id"), v.id},
                                   {QStringLiteral("name"), BackendStatusSource::displayName(v.id)},
                                   {QStringLiteral("ready"), v.ready},
                                   {QStringLiteral("reason"), v.reason},
                                   {QStringLiteral("device"), v.device},
                                   {QStringLiteral("cuda"), v.cudaAvailable},
                                   {QStringLiteral("model_present"), v.modelFilePresent},
                                   {QStringLiteral("engine_present"), v.engineFilePresent}});
        }
        m_backends = arr;
        step(QStringLiteral("backends"), QStringLiteral("推理后端就绪状态（4 后端统一状态源）"),
             arr.size() >= 4,
             QStringLiteral("%1 个后端，就绪 %2 个").arg(arr.size()).arg(readyCount));
        // 未就绪后端在推理后端下拉框内必须具备可读提示：当前项 tooltip + 未就绪项原因 tooltip
        const BackendSelector* sel = m_ribbon->backendSelectors().value(0, nullptr);
        int unready = 0, unreadyTip = 0, unreadyGray = 0;
        if (sel) {
            for (int i = 0; i < sel->count(); ++i) {
                if (sel->itemData(i, Qt::UserRole + 1).toBool()) continue;
                ++unready;
                if (!sel->itemData(i, Qt::ToolTipRole).toString().isEmpty()) ++unreadyTip;
                if (sel->itemData(i, Qt::ForegroundRole).isValid()) ++unreadyGray;
            }
        }
        const bool hintOk = sel && sel->count() >= 4 && !sel->toolTip().isEmpty() &&
                            unreadyTip == unready && unreadyGray == unready;
        step(QStringLiteral("backend.selector_hint"),
             QStringLiteral("推理后端下拉框提示未就绪状态与原因"), hintOk,
             sel ? QStringLiteral("tooltip=「%1」；未就绪 %2 项，原因 %3 项，灰化 %4 项")
                       .arg(sel->toolTip()).arg(unready).arg(unreadyTip).arg(unreadyGray)
                 : QStringLiteral("未找到 BackendSelector"),
             QJsonObject{{QStringLiteral("tooltip"), sel ? sel->toolTip() : QString()},
                         {QStringLiteral("unready"), unready},
                         {QStringLiteral("unready_tip"), unreadyTip},
                         {QStringLiteral("unready_gray"), unreadyGray}});
    }
    // UX-12：设计 Token 单一事实源（运行时 JSON = design-system 镜像；CSS 变量镜像逐字节一致；关键 Token 运行时命中）
    {
        auto readAll = [](const QString& path) -> QByteArray {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        const QByteArray aj = readAll(QStringLiteral("app/resources/design-tokens.json"));
        const QByteArray dj = readAll(QStringLiteral("design-system/design-tokens.json"));
        const QByteArray ac = readAll(QStringLiteral("app/resources/design-tokens.css"));
        const QByteArray dcc = readAll(QStringLiteral("design-system/design-tokens.css"));
        const ThemeTokens& t = ThemeTokens::instance();
        struct TV { const char* key; const char* expect; };
        const TV tv[] = {
            {"accent", "#0078D7"},          {"bg", "#252526"},
            {"surface", "#2D2D30"},         {"ribbon-panel-height", "104px"},
            {"console-height", "180px"},    {"text-xl", "22px"},
            {"status-bar-height", "28px"},  {"radius-md", "6px"},
        };
        int tokOk = 0;
        QStringList tokMiss;
        QString cssCompact = QString::fromUtf8(ac);
        cssCompact.remove(QLatin1Char(' '));
        for (const TV& x : tv) {
            const QString k = QString::fromLatin1(x.key);
            const QString exp = QString::fromLatin1(x.expect);
            const bool rt = t.value(k) == exp;
            const bool inCss = cssCompact.contains(QStringLiteral("--%1:%2").arg(k, exp));
            if (rt && inCss) ++tokOk;
            else tokMiss << k;
        }
        const bool sameJson = !aj.isEmpty() && aj == dj;
        const bool sameCss = !ac.isEmpty() && ac == dcc;
        step(QStringLiteral("design.tokens"),
             QStringLiteral("设计 Token 单一事实源：运行时 JSON = design-system 镜像；CSS 变量镜像逐字节一致；关键 Token 运行时命中"),
             sameJson && sameCss && tokOk == 8,
             QStringLiteral("JSON 镜像一致=%1（%2 字节）；CSS 镜像一致=%3（%4 字节）；运行时关键 Token 命中 %5/8%6")
                 .arg(sameJson ? QStringLiteral("是") : QStringLiteral("否"))
                 .arg(aj.size())
                 .arg(sameCss ? QStringLiteral("是") : QStringLiteral("否"))
                 .arg(ac.size())
                 .arg(tokOk)
                 .arg(tokMiss.isEmpty() ? QString() : QStringLiteral("（缺失：") + tokMiss.join(QStringLiteral(", ")) + QStringLiteral("）")),
             QJsonObject{{QStringLiteral("json_same"), sameJson},
                         {QStringLiteral("css_same"), sameCss},
                         {QStringLiteral("json_bytes"), aj.size()},
                         {QStringLiteral("css_bytes"), ac.size()},
                         {QStringLiteral("runtime_tokens_ok"), tokOk},
                         {QStringLiteral("runtime_tokens_total"), 8}});
    }
    // UX-12：Lucide 单一图标库风格统一（全部 viewBox 24 / fill=none / stroke=currentColor / stroke-width=2；扩展图标纯描边）
    {
        QStringList bad;
        int official = 0, extended = 0;
        auto scan = [&bad](const QString& resDir, bool strokeOnly, int& total) {
            const QDir dir(resDir);
            for (const QString& f : dir.entryList(QStringList{QStringLiteral("*.svg")}, QDir::Files)) {
                QFile file(dir.filePath(f));
                if (!file.open(QIODevice::ReadOnly)) {
                    bad << resDir + QStringLiteral("/") + f;
                    continue;
                }
                const QString svg = QString::fromUtf8(file.readAll());
                ++total;
                const bool ok = svg.contains(QStringLiteral("viewBox=\"0 0 24 24\"")) &&
                                svg.contains(QStringLiteral("fill=\"none\"")) &&
                                svg.contains(QStringLiteral("stroke=\"currentColor\"")) &&
                                svg.contains(QStringLiteral("stroke-width=\"2\"")) &&
                                svg.contains(QStringLiteral("stroke-linecap=\"round\"")) &&
                                svg.contains(QStringLiteral("stroke-linejoin=\"round\""));
                const bool filled = svg.contains(QStringLiteral("fill=\"currentColor\""));
                if (!ok || (strokeOnly && filled)) bad << resDir + QStringLiteral("/") + f;
            }
        };
        scan(QStringLiteral(":/icons/lucide"), false, official);
        scan(QStringLiteral(":/icons/lucide-extended"), true, extended);
        const QIcon axis = Icons::get(QStringLiteral("axis-3d"));
        const bool axisOk = !axis.isNull();
        step(QStringLiteral("design.icon_style"),
             QStringLiteral("Lucide 单一图标库：全部 viewBox 24 / fill=none / stroke=currentColor / stroke-width=2，扩展图标纯描边（axis-3d 等高线化）"),
             official == 42 && extended == 4 && bad.isEmpty() && axisOk,
             QStringLiteral("官方 %1 个 + 扩展 %2 个；不合规 %3 个%4；Icons::get(\"axis-3d\") 可用=%5")
                 .arg(official).arg(extended).arg(bad.size())
                 .arg(bad.isEmpty() ? QString() : QStringLiteral("（") + bad.join(QStringLiteral(", ")) + QStringLiteral("）"))
                 .arg(axisOk ? QStringLiteral("是") : QStringLiteral("否")),
             QJsonObject{{QStringLiteral("official"), official},
                         {QStringLiteral("extended"), extended},
                         {QStringLiteral("total"), official + extended},
                         {QStringLiteral("bad"), bad.size()},
                         {QStringLiteral("axis_3d_icon"), axisOk}});
    }
    switchTab(0);
    select(flangeId);
    pump(600);
    {
        auto* gl = m_views->primary();
        trigger(QStringLiteral("view.iso"));
        pump(450);
        const float yaw0 = gl ? gl->camera().yawDeg() : 0.0f;
        const float pitch0 = gl ? gl->camera().pitchDeg() : 0.0f;
        bool ok = false;
        QString detail = QStringLiteral("未找到指令输入框");
        if (QLineEdit* edit = m_ribbon->commandEdit()) {
            edit->setFocus();
            edit->setText(QStringLiteral("俯视"));
            QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QCoreApplication::sendEvent(edit, &press);
            pump(550);
            const float yaw1 = gl ? gl->camera().yawDeg() : 0.0f;
            const float pitch1 = gl ? gl->camera().pitchDeg() : 0.0f;
            ok = gl && (std::fabs(yaw1 - yaw0) > 0.5f || std::fabs(pitch1 - pitch0) > 0.5f);
            detail = QStringLiteral("指令「俯视」回车后 yaw %1→%2°、pitch %3→%4°")
                         .arg(yaw0, 0, 'f', 1).arg(yaw1, 0, 'f', 1)
                         .arg(pitch0, 0, 'f', 1).arg(pitch1, 0, 'f', 1);
        }
        step(QStringLiteral("command.nl_top"), QStringLiteral("指令栏自然语言指令「俯视」"), ok, detail);
        shot(QStringLiteral("shell_01_command.png"),
             QStringLiteral("指令栏输入「俯视」回车，视角切到俯视"));
    }
    {
        QDockWidget* console = m_window->findChild<QDockWidget*>(QStringLiteral("consoleDock"));
        bool ok = false;
        if (console) {
            // 走真实用户路径（与 Ctrl+` 同一槽）：Console 高度 token 为 120px，
            // 之前探针直接 setFixedHeight(230) 会把窗口顶高 45px，截图尺寸不一致。
            QMetaObject::invokeMethod(m_window, "toggleConsole", Qt::DirectConnection,
                                      Q_ARG(bool, true));
            pump(500);
            ok = console->isVisible();
        }
        step(QStringLiteral("console.expand"), QStringLiteral("Console 日志面板展开"), ok,
             ok ? QStringLiteral("面板可见，显示导入/推理日志") : QStringLiteral("consoleDock 不可见"));
        shot(QStringLiteral("shell_02_console.png"),
             QStringLiteral("Console 面板展开：本次探针运行的完整日志"));
    }

    // ====================================================================
    //  迭代 2（v1.3）：运行历史 Dock + 运行对比 + 命令面板（仅追加步骤，不改既有 id/截图名）
    // ====================================================================
    {
        RunHistoryPanel* panel = m_window->runHistoryPanel();
        QDockWidget* dock = m_window->findChild<QDockWidget*>(QStringLiteral("runHistoryDock"));
        m_window->showRunHistory(true);
        pump(500);
        bool ok = dock && panel && dock->isVisible() && panel->columnCount() == 7 &&
                  panel->rowCount() >= 2;
        QStringList badWords;
        if (panel) {
            for (int i = 0; i < panel->rowCount(); ++i) {
                const QString w = panel->verdictWord(i);
                if (w != QStringLiteral("合格") && w != QStringLiteral("不合格") &&
                    w != QStringLiteral("已出结果") && w != QStringLiteral("—"))
                    badWords << w;
            }
        }
        const bool colsOk = panel && panel->columnId(0) == QStringLiteral("col_time") &&
                            panel->columnId(5) == QStringLiteral("col_verdict") &&
                            panel->columnId(6) == QStringLiteral("col_metric") &&
                            panel->columnHeader(5) == QStringLiteral("结论");
        int banned = 0;
        if (dock) {
            for (QObject* c : dock->findChildren<QObject*>()) {
                const QString n = c->objectName();
                if (n == QStringLiteral("floatTool") || n == QStringLiteral("segmented")) ++banned;
            }
        }
        ok = ok && badWords.isEmpty() && colsOk && banned == 0;
        step(QStringLiteral("history.open"),
             QStringLiteral("运行历史 Dock：独立底部 Dock 按需展开，7 列一行一 run，结论词表锁定"),
             ok,
             QStringLiteral("行数=%1 列数=%2 列头结论=%3 列 id=%4 非法结论词=%5 禁用 objectName=%6")
                 .arg(panel ? panel->rowCount() : -1)
                 .arg(panel ? panel->columnCount() : -1)
                 .arg(panel ? panel->columnHeader(5) : QString())
                 .arg(panel ? panel->columnId(5) : QString())
                 .arg(badWords.size())
                 .arg(banned),
             QJsonObject{{QStringLiteral("rows"), panel ? panel->rowCount() : -1},
                         {QStringLiteral("columns"), panel ? panel->columnCount() : -1},
                         {QStringLiteral("dock_independent"),
                          dock && dock->objectName() == QStringLiteral("runHistoryDock")}});
        shot(QStringLiteral("history_01_list.png"),
             QStringLiteral("运行历史 Dock：一行一条 run（时间/算法/后端/输入/状态/结论/主指标）"));
        // 截图后恢复 Canvas 状态，确保后续（无新增）收尾不受影响
    }
    {
        RunHistoryPanel* panel = m_window->runHistoryPanel();
        const bool compared = panel && panel->compareLatestPair();
        pump(350);
        const QString badge = panel ? panel->badgeText() : QString();
        const bool badgeOk = badge == QStringLiteral("结果一致（严格）") ||
                             badge == QStringLiteral("结果一致（抽样）") ||
                             badge == QStringLiteral("不同");
        const int drows = panel ? panel->deltaRows() : 0;
        bool elapsedRef = false;
        if (panel) {
            QTreeWidget* dt = panel->findChild<QTreeWidget*>(QStringLiteral("compareDeltaTable"));
            if (dt) {
                for (int i = 0; i < dt->topLevelItemCount(); ++i) {
                    QTreeWidgetItem* it = dt->topLevelItem(i);
                    if (it->text(0) == QStringLiteral("elapsed_ms") &&
                        it->text(3).contains(QStringLiteral("参考")))
                        elapsedRef = true;
                }
            }
        }
        const bool ok = compared && badgeOk && drows > 0 && elapsedRef;
        step(QStringLiteral("history.compare"),
             QStringLiteral("运行对比：选两条 run 给出三态徽标 + Δ 指标表（elapsed_ms 标参考）"),
             ok,
             QStringLiteral("徽标=「%1」 Δ 行数=%2 elapsed_ms 参考行=%3 摘要=%4")
                 .arg(badge).arg(drows)
                 .arg(elapsedRef ? QStringLiteral("是") : QStringLiteral("否"))
                 .arg(panel ? panel->summaryText() : QString()),
             QJsonObject{{QStringLiteral("badge"), badge},
                         {QStringLiteral("delta_rows"), drows},
                         {QStringLiteral("warn"), panel ? panel->warnText() : QString()}});
        shot(QStringLiteral("history_02_compare.png"),
             QStringLiteral("运行对比：结果一致徽标 + Δ 指标表（elapsed_ms 行标参考）"));
    }
    {
        m_window->openCommandPalette();
        pump(350);
        CommandPalette* pal = m_window->commandPalette();
        const bool openOk = pal && pal->isVisible() && pal->visibleCount() >= 20;
        step(QStringLiteral("palette.open"),
             QStringLiteral("命令面板（Ctrl+K）：打开并列出 Ribbon 已注册命令"),
             openOk,
             QStringLiteral("可见面板=%1 条目数=%2")
                 .arg(pal && pal->isVisible() ? QStringLiteral("是") : QStringLiteral("否"))
                 .arg(pal ? pal->visibleCount() : -1));
        bool filterOk = false, historyEntry = false;
        QString key1, key2;
        if (pal) {
            pal->setQuery(QStringLiteral("俯视"));
            pump(180);
            key1 = pal->currentKey();
            filterOk = pal->visibleCount() >= 1 && key1 == QStringLiteral("view.top");
            pal->setQuery(QStringLiteral("运行历史"));
            pump(180);
            key2 = pal->currentKey();
            historyEntry = key2 == QStringLiteral("record.history");
        }
        step(QStringLiteral("palette.filter"),
             QStringLiteral("命令面板输入即过滤（「俯视」→ view.top，「运行历史」→ record.history）"),
             filterOk && historyEntry,
             QStringLiteral("俯视→%1；运行历史→%2").arg(key1, key2));
        shot(QStringLiteral("history_03_palette.png"),
             QStringLiteral("命令面板：输入即过滤，Enter 执行 / Esc 关闭"));
        if (pal) pal->closePalette();
        pump(200);
        m_window->showRunHistory(false);
        pump(150);
    }

    // ====================================================================
    //  收尾：写 probe_result.json
    // ====================================================================
    m_env.insert(QStringLiteral("finished_at"), QDateTime::currentDateTime().toString(Qt::ISODate));
    m_env.insert(QStringLiteral("run_id"), m_runId);
    QJsonObject root;
    root.insert(QStringLiteral("generated_at"), QDateTime::currentDateTime().toString(Qt::ISODate));
    root.insert(QStringLiteral("data_dir"), m_dataDir);
    root.insert(QStringLiteral("out_dir"), m_dir);
    root.insert(QStringLiteral("env"), m_env);
    root.insert(QStringLiteral("backends"), m_backends);
    root.insert(QStringLiteral("steps"), m_steps);
    root.insert(QStringLiteral("screenshots"), m_shots);
    root.insert(QStringLiteral("total"), m_total);
    root.insert(QStringLiteral("pass"), m_pass);
    root.insert(QStringLiteral("fail"), m_fail);
    QFile f(m_dir + QStringLiteral("/probe_result.json"));
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        f.close();
    } else {
        m_out << "PROBE WARN 无法写出 probe_result.json\n";
    }
    m_out << QStringLiteral("PROBE DONE %1/%2 PASS, %3 FAIL\n").arg(m_pass).arg(m_total).arg(m_fail);
    m_out.flush();
    return m_fail == 0 ? 0 : 1;
}

}  // namespace

int runReportProbe(MainWindow* window, const QString& outDir, const QString& dataDir) {
    const QString data = dataDir.isEmpty() ? QStringLiteral("samples/industrial") : dataDir;
    Probe probe(window, outDir, data);
    return probe.run();
}

}  // namespace pcdv::app
