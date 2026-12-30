/**
 * cli/main.cpp — pcdv_cli.exe：无界面的算法执行与运行记录命令行（借鉴 CloudCompare 命令行模式）。
 *
 * 与 GUI 共用同一算法执行实现（pipeline/AlgoInvoke）、判定（pipeline/EvalVerdict）与运行记录
 * （pipeline/RunStore），供批处理脚本、MCP 工具、Agent 编排与 CI 调用：
 *   pcdv_cli list-algos [--json]
 *   pcdv_cli param-schema <algoId>
 *   pcdv_cli run --algo <id> --input <path> [--secondary <path>] [--params <json|file>]
 *                [--preset <name>] [--overrides <json|file>] [--backend ort]
 *                [--source batch|mcp|probe|ui] [--session <id>]
 *                [--full-hash] [--out-ply <path>] [--json]
 *   pcdv_cli runs [--limit N] [--json]
 *
 * 退出码：0 成功 / 2 用法错误 / 3 算法执行失败 / 4 输入读取失败 / 5 参数校验失败（PARAM_INVALID）
 * 约定：--json 时 stdout 只输出一份 JSON；日志写文件（out/logs/pcdv.log）不污染 stdout。
 */

#include "../algo_sdk/ProviderRegistry.h"
#include "../common/JsonParam.h"
#include "../common/Log.h"
#include "../common/PointCloud.h"
#include "../common/Telemetry.h"
#include "../io/PointCloudIO.h"
#include "../io/PlyWriter.h"
#include "../pipeline/AlgoInvoke.h"
#include "../pipeline/CloudHash.h"
#include "../pipeline/EvalVerdict.h"
#include "../pipeline/Manifest.h"
#include "../pipeline/RunStore.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QTextStream>

#include <exception>
#include <memory>
#include <string>

namespace {

QTextStream& out() {
    static QTextStream s(stdout);
    return s;
}
QTextStream& err() {
    static QTextStream s(stderr);
    return s;
}

void printUsage() {
    err() << "用法:\n"
          << "  pcdv_cli list-algos [--json]\n"
          << "  pcdv_cli param-schema <algoId>\n"
          << "  pcdv_cli run --algo <id> --input <path> [--secondary <path>] [--params <json|file>]\n"
          << "              [--preset <name>] [--overrides <json|file>] [--backend ort]\n"
          << "              [--source batch|mcp|probe|ui] [--session <id>]\n"
          << "              [--full-hash] [--out-ply <path>] [--json]\n"
          << "  pcdv_cli runs [--limit N] [--json]\n"
          << "退出码：0 成功 / 2 用法错误 / 3 算法执行失败 / 4 输入读取失败 / 5 参数校验失败\n";
    err().flush();
}

bool readFileUtf8(const QString& path, QString& text) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    text = QString::fromUtf8(f.readAll());
    return true;
}

QString appRoot() {
    return QDir::cleanPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));
}

QJsonObject loadManifest(QString* err = nullptr) {
    const QString path = appRoot() + QStringLiteral("/models/algorithms.manifest.json");
    QJsonObject m;
    if (!pcdv::Manifest::load(path, m, err)) {
        // 运行时布局缺失时回退源码树相对路径（仓库根运行 out/bin/pcdv_cli.exe 时二者等价）
        const QString alt = QDir::currentPath() + QStringLiteral("/models/algorithms.manifest.json");
        if (!pcdv::Manifest::load(alt, m, err)) return {};
    }
    return m;
}

/**
 * 参数校验 + 归一化（唯一实现在 common/JsonParam，与 UI AlgorithmParamForm 同源）：
 * 未知参数 / 类型不符 / 越界都返回 false + 可读原因（含参数键与允许范围）。
 * 成功时 expanded 为按 schema 填默认值后的最终参数快照。
 */
bool normalizeParams(const QString& algoId, const QJsonObject& userParams, QJsonObject& expanded,
                     QString& err) {
    expanded = userParams;
    const QString schemaText = pcdv::ProviderRegistry::instance().paramSchema(algoId);
    pcdv::JsonParam jp;
    std::string jerr;
    if (!pcdv::JsonParam::parseSchema(schemaText.toStdString(), jp, jerr)) {
        err = QStringLiteral("参数 schema 不可用：") + QString::fromStdString(jerr);
        return false;
    }
    std::string normalized;
    const std::string userJson =
        QJsonDocument(userParams).toJson(QJsonDocument::Compact).toStdString();
    if (!jp.normalize(userJson, normalized, jerr)) {
        QString msg = QString::fromUtf8(jerr.c_str());
        // 补全允许范围（JsonParam 报错只带越界的那一侧边界）
        for (const pcdv::ParamSpec& sp : jp.specs()) {
            if (msg.startsWith(QString::fromStdString(sp.key)) && sp.hasMin && sp.hasMax) {
                msg += QStringLiteral("（允许范围 %1 ~ %2）")
                           .arg(sp.min).arg(sp.max);
                break;
            }
        }
        err = msg;
        return false;
    }
    const QJsonDocument nd = QJsonDocument::fromJson(QByteArray::fromStdString(normalized));
    if (nd.isObject()) expanded = nd.object();
    return true;
}

int cmdListAlgos(bool json) {
    const QList<pcdv::AlgoMeta>& algos = pcdv::ProviderRegistry::instance().allAlgorithms();
    const QJsonObject manifest = loadManifest();
    if (json) {
        QJsonArray arr;
        for (const pcdv::AlgoMeta& a : algos) {
            QJsonObject o;
            o.insert(QStringLiteral("id"), a.id);
            o.insert(QStringLiteral("name"), a.name);
            o.insert(QStringLiteral("kind"), a.kind);
            o.insert(QStringLiteral("type"), a.type);
            o.insert(QStringLiteral("needs_secondary"), a.needsSecondary);
            const QJsonObject m = pcdv::Manifest::findAlgorithm(manifest, a.id);
            if (!m.isEmpty()) {
                for (const QString& k : {QStringLiteral("risk"), QStringLiteral("cost"),
                                         QStringLiteral("backends"), QStringLiteral("inputs"),
                                         QStringLiteral("fallback"), QStringLiteral("acceptance")}) {
                    if (m.contains(k)) o.insert(k, m.value(k));
                }
            }
            arr.append(o);
        }
        QJsonObject root;
        root.insert(QStringLiteral("ok"), true);
        root.insert(QStringLiteral("count"), arr.size());
        root.insert(QStringLiteral("algorithms"), arr);
        out() << QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)) << "\n";
    } else {
        for (const pcdv::AlgoMeta& a : algos)
            out() << a.id << "\t" << a.kind << "\t" << a.name << "\n";
        out() << "共 " << algos.size() << " 个算法\n";
    }
    out().flush();
    return 0;
}

int cmdParamSchema(const QString& algoId) {
    const QString schema = pcdv::ProviderRegistry::instance().paramSchema(algoId);
    if (schema.trimmed().isEmpty()) {
        err() << "未找到算法或参数 schema 为空：" << algoId << "\n";
        err().flush();
        return 3;
    }
    out() << schema << "\n";
    out().flush();
    return 0;
}

int cmdRuns(int limit, bool json) {
    const QList<pcdv::RunRecord> runs = pcdv::RunStore::listRuns(limit);
    if (json) {
        QJsonArray arr;
        for (const pcdv::RunRecord& r : runs) {
            QJsonObject o;
            o.insert(QStringLiteral("run_id"), r.runId);
            o.insert(QStringLiteral("session_id"), r.sessionId);
            o.insert(QStringLiteral("created_at"), r.createdAt);
            o.insert(QStringLiteral("source"), r.source);
            o.insert(QStringLiteral("algo_id"), r.algoId);
            o.insert(QStringLiteral("backend"), r.backend);
            o.insert(QStringLiteral("status"), r.status);
            o.insert(QStringLiteral("duration_ms"), static_cast<double>(r.durationMs));
            o.insert(QStringLiteral("params_preset"), r.paramsPreset);
            o.insert(QStringLiteral("input"), r.inputs.isEmpty() ? QString() : r.inputs.first().name);
            const QString vr = r.verdict.value(QStringLiteral("result")).toString();
            o.insert(QStringLiteral("verdict"), vr.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(vr));
            o.insert(QStringLiteral("unknown_reason"), r.verdict.value(QStringLiteral("unknown_reason")).toString());
            o.insert(QStringLiteral("metrics"), r.metricsFlat);
            pcdv::RunDigest rd;
            pcdv::RunRecord full;
            if (pcdv::RunStore::readRun(r.runId, full) &&
                pcdv::RunStore::canonicalDigest(full, rd)) {
                o.insert(QStringLiteral("digest"), rd.digest);
                o.insert(QStringLiteral("strict"), rd.strict);
            }
            arr.append(o);
        }
        QJsonObject root;
        root.insert(QStringLiteral("ok"), true);
        root.insert(QStringLiteral("count"), arr.size());
        root.insert(QStringLiteral("runs"), arr);
        out() << QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)) << "\n";
    } else {
        for (const pcdv::RunRecord& r : runs) {
            const QString vr = r.verdict.value(QStringLiteral("result")).toString();
            out() << r.runId << "  " << r.createdAt << "  " << r.source << "  " << r.algoId
                  << "  " << r.status << "  " << (vr.isEmpty() ? QStringLiteral("-") : vr)
                  << "  " << r.durationMs << "ms  "
                  << (r.inputs.isEmpty() ? QString() : r.inputs.first().name) << "\n";
        }
        out() << "共 " << runs.size() << " 条运行记录（" << pcdv::RunStore::runsDir() << "）\n";
    }
    out().flush();
    return 0;
}

}  // namespace

namespace {

int runCli(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("CloudSentry CLI"));

    const QString root = appRoot();
    pcdv::Log::init((root + QStringLiteral("/logs")).toStdString());
    pcdv::Telemetry::init((root + QStringLiteral("/telemetry")).toStdString());
    pcdv::ProviderRegistry::instance().scanPlugins(QCoreApplication::applicationDirPath() +
                                                   QStringLiteral("/plugins"));

    QStringList args = QCoreApplication::arguments();
    if (args.size() < 2) {
        printUsage();
        return 2;
    }
    const QString cmd = args.at(1);
    if (cmd == QStringLiteral("--help") || cmd == QStringLiteral("-h") || cmd == QStringLiteral("help")) {
        printUsage();
        return 0;
    }

    if (cmd == QStringLiteral("list-algos")) return cmdListAlgos(args.contains(QStringLiteral("--json")));
    if (cmd == QStringLiteral("param-schema")) {
        if (args.size() < 3) {
            printUsage();
            return 2;
        }
        return cmdParamSchema(args.at(2));
    }
    if (cmd == QStringLiteral("runs")) {
        int limit = 50;
        for (int i = 2; i < args.size(); ++i) {
            if (args.at(i) == QStringLiteral("--limit") && i + 1 < args.size()) limit = args.at(++i).toInt();
        }
        return cmdRuns(limit, args.contains(QStringLiteral("--json")));
    }
    if (cmd == QStringLiteral("run")) {
        QString algoId, inputPath, secondaryPath, paramsArg = QStringLiteral("{}"),
                overridesArg, preset, backend = QStringLiteral("ort"), outPly,
                sourceName = QStringLiteral("batch"), sessionArg;
        bool forceFullHash = false;
        const bool json = args.contains(QStringLiteral("--json"));
        for (int i = 2; i < args.size(); ++i) {
            const QString a = args.at(i);
            auto next = [&](QString& dst) -> bool {
                if (i + 1 >= args.size()) return false;
                dst = args.at(++i);
                return true;
            };
            if (a == QStringLiteral("--algo")) { if (!next(algoId)) return 2; }
            else if (a == QStringLiteral("--input")) { if (!next(inputPath)) return 2; }
            else if (a == QStringLiteral("--secondary")) { if (!next(secondaryPath)) return 2; }
            else if (a == QStringLiteral("--params")) { if (!next(paramsArg)) return 2; }
            else if (a == QStringLiteral("--overrides")) { if (!next(overridesArg)) return 2; }
            else if (a == QStringLiteral("--preset")) { if (!next(preset)) return 2; }
            else if (a == QStringLiteral("--backend")) { if (!next(backend)) return 2; }
            else if (a == QStringLiteral("--out-ply")) { if (!next(outPly)) return 2; }
            else if (a == QStringLiteral("--source")) { if (!next(sourceName)) return 2; }
            else if (a == QStringLiteral("--session")) { if (!next(sessionArg)) return 2; }
            else if (a == QStringLiteral("--full-hash")) { forceFullHash = true; }
            else if (a == QStringLiteral("--json")) { /* flag */ }
            else {
                err() << "未知参数：" << a << "\n";
                printUsage();
                return 2;
            }
        }
        if (algoId.isEmpty() || inputPath.isEmpty()) {
            printUsage();
            return 2;
        }
        if (sourceName != QStringLiteral("ui") && sourceName != QStringLiteral("probe") &&
            sourceName != QStringLiteral("batch") && sourceName != QStringLiteral("mcp")) {
            err() << "非法 --source：" << sourceName << "（允许 ui / probe / batch / mcp）\n";
            err().flush();
            return 2;
        }
        if (sessionArg.isEmpty())
            sessionArg = pcdv::RunStore::makeSessionId(sourceName);
        auto parseJsonArg = [&](const QString& arg, bool& ok) -> QJsonObject {
            ok = true;
            QString text = arg.trimmed();
            if (text.isEmpty()) return {};
            if (!text.startsWith(QLatin1Char('{'))) {
                if (!readFileUtf8(text, text)) {
                    ok = false;
                    return {};
                }
                text = text.trimmed();
            }
            const QJsonDocument d = QJsonDocument::fromJson(text.toUtf8());
            if (!d.isObject()) {
                ok = false;
                return {};
            }
            return d.object();
        };
        bool okParams = true, okOverrides = true;
        const QJsonObject userParams = parseJsonArg(paramsArg, okParams);
        if (!okParams) {
            err() << "参数不是合法 JSON 对象\n";
            err().flush();
            return 2;
        }
        const QJsonObject overridesObj = parseJsonArg(overridesArg, okOverrides);
        if (!okOverrides) {
            err() << "阈值覆盖 --overrides 不是合法 JSON 对象\n";
            err().flush();
            return 2;
        }
        QMap<QString, double> overrides;
        for (auto it = overridesObj.begin(); it != overridesObj.end(); ++it) {
            if (it.value().isDouble()) overrides.insert(it.key(), it.value().toDouble());
        }
        QJsonObject expanded;
        QString paramErr;
        bool paramsOk = normalizeParams(algoId, userParams, expanded, paramErr);
        const QByteArray paramsJson = QJsonDocument(expanded).toJson(QJsonDocument::Compact);

        auto input = std::make_shared<pcdv::PointCloud>();
        std::string readErr;
        if (!pcdv::readPointCloud(inputPath.toStdString(), *input, readErr)) {
            err() << "读取输入点云失败：" << QString::fromStdString(readErr) << "\n";
            err().flush();
            return 4;
        }
        std::shared_ptr<pcdv::PointCloud> secondary;
        if (!secondaryPath.isEmpty()) {
            secondary = std::make_shared<pcdv::PointCloud>();
            std::string serr;
            if (!pcdv::readPointCloud(secondaryPath.toStdString(), *secondary, serr)) {
                err() << "读取 secondary 点云失败：" << QString::fromStdString(serr) << "\n";
                err().flush();
                return 4;
            }
        }

        const QJsonObject manifest = loadManifest();
        const int fullLimit = pcdv::Manifest::fullPointLimit(manifest);

        // 参数校验失败：确定性退出码 5 + 结构化 error_code，同时落一条 failed run（失败也留痕）。
        if (!paramsOk) {
            const QString fullErr = QStringLiteral("参数校验失败：") + paramErr;
            pcdv::RunRecord rec;
            rec.runId = pcdv::RunStore::makeRunId();
            rec.sessionId = sessionArg;
            rec.createdAt = QDateTime::currentDateTime().toString(Qt::ISODate);
            rec.source = sourceName;
            rec.algoId = algoId;
            rec.backend = backend;
            rec.status = QStringLiteral("failed");
            rec.error = fullErr;
            rec.paramsPreset = preset;
            rec.paramsExpanded = userParams;
            const pcdv::CloudHashResult h1 = pcdv::hashCloud(*input, fullLimit, forceFullHash);
            pcdv::RunInput in1;
            in1.role = QStringLiteral("primary");
            in1.name = QFileInfo(inputPath).fileName();
            in1.points = h1.points;
            in1.hash = h1.hash;
            in1.hashMode = h1.mode;
            rec.inputs.append(in1);
            QString runErr;
            const bool stored = pcdv::RunStore::append(rec, &runErr);
            if (json) {
                QJsonObject o;
                o.insert(QStringLiteral("ok"), false);
                o.insert(QStringLiteral("error_code"), QStringLiteral("PARAM_INVALID"));
                o.insert(QStringLiteral("error"), fullErr);
                o.insert(QStringLiteral("run_id"), rec.runId);
                o.insert(QStringLiteral("session_id"), rec.sessionId);
                o.insert(QStringLiteral("algo_id"), algoId);
                o.insert(QStringLiteral("stored"), stored);
                out() << QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)) << "\n";
                out().flush();
            } else {
                err() << "PARAM_INVALID " << fullErr << "\n";
                err() << "run_id=" << rec.runId << "\n";
                err().flush();
            }
            return 5;
        }

        pcdv::AlgoInvokeInput inv;
        inv.algoId = algoId.toStdString();
        inv.backend = backend.toStdString();
        inv.input = input;
        inv.secondary = secondary;
        inv.paramsJson = paramsJson.toStdString();
        inv.jobDir = (root + QStringLiteral("/jobs")).toStdString();
        inv.modelDir = (root + QStringLiteral("/models")).toStdString();

        QElapsedTimer timer;
        timer.start();
        pcdv::AlgorithmResult result;
        std::string message;
        const bool ok = pcdv::invokeAlgorithm(inv, result, message);
        const qint64 elapsed = timer.elapsed();

        pcdv::RunRecord rec;
        rec.runId = pcdv::RunStore::makeRunId();
        rec.sessionId = sessionArg;
        rec.createdAt = QDateTime::currentDateTime().toString(Qt::ISODate);
        rec.source = sourceName;
        rec.algoId = algoId;
        rec.backend = backend;
        rec.status = ok ? QStringLiteral("succeeded")
                        : (QString::fromStdString(message).contains(QStringLiteral("中止"))
                               ? QStringLiteral("aborted") : QStringLiteral("failed"));
        rec.durationMs = elapsed;
        rec.paramsPreset = preset;
        rec.paramsExpanded = expanded;

        {
            const pcdv::CloudHashResult h1 = pcdv::hashCloud(*input, fullLimit, forceFullHash);
            pcdv::RunInput in1;
            in1.role = QStringLiteral("primary");
            in1.name = QFileInfo(inputPath).fileName();
            in1.points = h1.points;
            in1.hash = h1.hash;
            in1.hashMode = h1.mode;
            rec.inputs.append(in1);
            if (secondary) {
                const pcdv::CloudHashResult h2 = pcdv::hashCloud(*secondary, fullLimit, forceFullHash);
                pcdv::RunInput in2;
                in2.role = QStringLiteral("secondary");
                in2.name = QFileInfo(secondaryPath).fileName();
                in2.points = h2.points;
                in2.hash = h2.hash;
                in2.hashMode = h2.mode;
                rec.inputs.append(in2);
            }
        }

        QString outPlyPath;
        if (ok) {
            rec.metricsJson = QString::fromStdString(result.metricsJson());
            // 判定：消费 MetricsContainer::pass 三态（含 pass_flag / preset 覆盖）。
            pcdv::EvalVerdictInput ev;
            ev.acceptance = pcdv::Manifest::acceptanceFor(manifest, algoId);
            ev.metrics = result.metrics();
            ev.overrides = overrides;
            // has_gt：绑定了 secondary（GT 标签云）或 DLL metrics.data.has_gt == true
            bool dataHasGt = false;
            {
                const QJsonDocument md = QJsonDocument::fromJson(QByteArray::fromStdString(result.metricsJson()));
                if (md.isObject())
                    dataHasGt = md.object().value(QStringLiteral("data")).toObject()
                                    .value(QStringLiteral("has_gt")).toBool(false);
            }
            ev.hasGt = (secondary != nullptr) || dataHasGt;
            rec.verdict = pcdv::evalVerdict(ev).toJson();

            if (!outPly.isEmpty()) {
                std::string werr;
                if (pcdv::writePly(outPly.toStdString(), result.outCloud(), werr)) {
                    outPlyPath = outPly;
                    rec.artifacts.resultCloud = outPly;
                } else {
                    err() << "写出 PLY 失败：" << QString::fromStdString(werr) << "\n";
                }
            }
        } else {
            rec.error = QString::fromStdString(message);
        }

        QString runErr;
        const bool stored = pcdv::RunStore::append(rec, &runErr);

        if (json) {
            QJsonObject o;
            o.insert(QStringLiteral("ok"), ok);
            o.insert(QStringLiteral("run_id"), rec.runId);
            o.insert(QStringLiteral("session_id"), rec.sessionId);
            o.insert(QStringLiteral("algo_id"), algoId);
            o.insert(QStringLiteral("backend"), backend);
            o.insert(QStringLiteral("elapsed_ms"), static_cast<double>(elapsed));
            o.insert(QStringLiteral("input"), rec.inputs.isEmpty() ? QString() : rec.inputs.first().name);
            o.insert(QStringLiteral("output_points"),
                     ok ? static_cast<int>(result.outCloud().count()) : 0);
            if (!ok) o.insert(QStringLiteral("error"), QString::fromStdString(message));
            if (ok) {
                o.insert(QStringLiteral("verdict"), rec.verdict);
                const QJsonDocument md = QJsonDocument::fromJson(QByteArray::fromStdString(result.metricsJson()));
                if (md.isObject()) o.insert(QStringLiteral("metrics"), md.object());
            }
            o.insert(QStringLiteral("stored"), stored);
            if (!stored) o.insert(QStringLiteral("store_error"), runErr);
            if (!outPlyPath.isEmpty()) o.insert(QStringLiteral("output_ply"), outPlyPath);
            out() << QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)) << "\n";
            out().flush();
        } else if (ok) {
            const QString vr = rec.verdict.value(QStringLiteral("result")).toString();
            out() << "OK " << rec.runId << " " << algoId << " " << elapsed << "ms  判定 "
                  << vr << "  输出 " << result.outCloud().count() << " 点\n";
            out() << QString::fromStdString(result.metricsJson()) << "\n";
            out().flush();
        } else {
            err() << "FAILED " << algoId << "：" << QString::fromStdString(message) << "\n";
            err() << "run_id=" << rec.runId << "\n";
            err().flush();
        }
        return ok ? 0 : 3;
    }

    err() << "未知子命令：" << cmd << "\n";
    printUsage();
    return 2;
}

}  // namespace

int main(int argc, char* argv[]) {
    // 审计 P1：CLI 入口统一兜底异常（插件扫描/JSON 解析/std::stoi 等），
    // 避免未捕获异常导致进程异常终止且没有可读错误信息。
    try {
        return runCli(argc, argv);
    } catch (const std::exception& e) {
        err() << "错误：" << e.what() << "\n";
        err().flush();
        return 1;
    } catch (...) {
        err() << "错误：未知异常\n";
        err().flush();
        return 1;
    }
}
