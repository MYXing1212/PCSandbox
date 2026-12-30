#include "RunStore.h"

#include "../common/Telemetry.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QRandomGenerator>
#include <QSet>
#include <QTextStream>
#include <QUuid>

#include <cmath>

namespace pcdv {

namespace {

bool isStrippedKey(const QString& k) {
    return k.endsWith(QStringLiteral("_ms")) || k == QStringLiteral("timestamp") ||
           k == QStringLiteral("device") || k == QStringLiteral("device_text") ||
           k == QStringLiteral("run_id") || k == QStringLiteral("session_id");
}

constexpr int kMaxStripDepth = 64;

QJsonValue stripValue(const QJsonValue& v, int depth);

// NOLINTNEXTLINE(misc-no-recursion) —— 递归深度由 kMaxStripDepth 硬上限约束
QJsonObject stripObject(const QJsonObject& o, int depth) {
    if (depth > kMaxStripDepth) return o;  // 超深嵌套原样返回，避免栈溢出
    QJsonObject out;
    for (auto it = o.begin(); it != o.end(); ++it) {
        if (isStrippedKey(it.key())) continue;
        out.insert(it.key(), stripValue(it.value(), depth + 1));
    }
    return out;
}

// NOLINTNEXTLINE(misc-no-recursion) —— 递归深度由 kMaxStripDepth 硬上限约束
QJsonValue stripValue(const QJsonValue& v, int depth) {
    if (depth > kMaxStripDepth) return v;
    if (v.isObject()) return QJsonValue(stripObject(v.toObject(), depth));
    if (v.isArray()) {
        QJsonArray arr;
        for (const auto& e : v.toArray()) {
            // metrics 数组元素是 {key: <指标键>, value: ...}：按指标键剔除耗时/易变项
            if (e.isObject()) {
                const QJsonObject eo = e.toObject();
                const QString mk = eo.value(QStringLiteral("key")).toString();
                if (!mk.isEmpty() && isStrippedKey(mk)) continue;
                arr.append(stripObject(eo, depth + 1));
            } else {
                arr.append(stripValue(e, depth + 1));
            }
        }
        return QJsonValue(arr);
    }
    return v;
}

QJsonObject parseMetricsObject(const QString& metricsJson) {
    if (metricsJson.trimmed().isEmpty()) return {};
    const QJsonDocument d = QJsonDocument::fromJson(metricsJson.toUtf8());
    return d.isObject() ? d.object() : QJsonObject();
}

QString optString(const QJsonValue& v) {
    return v.isString() ? v.toString() : QString();
}

QJsonValue optStringOrNull(const QString& s) {
    return s.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(s);
}

void emitEvent(const QString& name, const QString& sessionId, const QJsonObject& props) {
    Telemetry::event(name.toStdString(), sessionId.toStdString(),
                     QJsonDocument(props).toJson(QJsonDocument::Compact).toStdString());
}

}  // namespace

QString RunStore::runsDir() {
    if (QCoreApplication::instance()) {
        return QDir::cleanPath(QCoreApplication::applicationDirPath() +
                               QStringLiteral("/../runs"));
    }
    return QStringLiteral("out/runs");
}

QString RunStore::makeRunId() {
    const QString ts = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const quint32 r = QRandomGenerator::global()->bounded(0x10000);
    return QStringLiteral("r-%1-%2").arg(ts, QStringLiteral("%1").arg(r, 4, 16, QLatin1Char('0')));
}

QString RunStore::makeSessionId(const QString& source) {
    const QString utc = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'"));
    QString s = source.trimmed();
    if (s.isEmpty()) s = QStringLiteral("batch");
    if (s == QStringLiteral("ui")) {
        const QString u = QUuid::createUuid().toString(QUuid::Id128).left(6);
        return QStringLiteral("ui-") + utc + QStringLiteral("-") + u;
    }
    return s + QStringLiteral("-") + utc;
}

QJsonObject RunStore::flattenMetrics(const QString& metricsJson) {
    QJsonObject flat;
    const QJsonObject obj = parseMetricsObject(metricsJson);
    if (obj.isEmpty()) return flat;
    for (const auto& v : obj.value(QStringLiteral("metrics")).toArray()) {
        const QJsonObject m = v.toObject();
        const QString key = m.value(QStringLiteral("key")).toString();
        if (key.isEmpty() || key == QStringLiteral("elapsed_ms")) continue;
        if (m.value(QStringLiteral("value")).isDouble())
            flat.insert(key, m.value(QStringLiteral("value")).toDouble());
    }
    return flat;
}

bool RunStore::append(const RunRecord& rec, QString* err) {
    auto fail = [&](const QString& msg) {
        if (err) *err = msg;
        return false;
    };
    if (rec.runId.isEmpty()) return fail(QStringLiteral("run_id 为空"));
    static const QStringList kSources{QStringLiteral("ui"), QStringLiteral("probe"),
                                      QStringLiteral("batch"), QStringLiteral("mcp")};
    if (!kSources.contains(rec.source))
        return fail(QStringLiteral("source 非法：") + rec.source +
                    QStringLiteral("（仅支持 ui/probe/batch/mcp）"));
    static const QStringList kStatus{QStringLiteral("succeeded"), QStringLiteral("failed"),
                                     QStringLiteral("aborted")};
    if (!kStatus.contains(rec.status))
        return fail(QStringLiteral("status 非法：") + rec.status);

    const QString base = runsDir();
    const QString runDir = base + QStringLiteral("/") + rec.runId;
    if (!QDir().mkpath(runDir)) return fail(QStringLiteral("无法创建运行目录：") + runDir);

    const QJsonObject metricsObj = parseMetricsObject(rec.metricsJson);
    const bool metricsInvalid = !rec.metricsJson.trimmed().isEmpty() && metricsObj.isEmpty();

    // PRD §10：metrics_json 非法（DLL 产出非有限数被截断等）→ status=failed + error=metrics_json_invalid，不静默丢。
    QString status = rec.status;
    QString error = rec.error;
    QJsonObject verdict = rec.verdict;
    bool verdictMissing = false;
    if (metricsInvalid) {
        status = QStringLiteral("failed");
        error = QStringLiteral("metrics_json_invalid");
        verdict = {};
    }
    // PRD §7.1：status != succeeded 时 verdict 一律 null（不得编造）；succeeded 缺 verdict 记 error_occurred。
    if (status != QStringLiteral("succeeded")) {
        verdict = {};
    } else if (verdict.isEmpty()) {
        verdictMissing = true;
        if (error.isEmpty()) error = QStringLiteral("verdict_missing");
    }

    // params {preset, expanded}
    QJsonObject params;
    params.insert(QStringLiteral("preset"), rec.paramsPreset);
    params.insert(QStringLiteral("expanded"), rec.paramsExpanded);

    // inputs[]
    QJsonArray inputs;
    for (const RunInput& in : rec.inputs) {
        QJsonObject o;
        o.insert(QStringLiteral("role"), in.role);
        o.insert(QStringLiteral("name"), in.name);
        o.insert(QStringLiteral("points"), in.points);
        o.insert(QStringLiteral("hash"), optStringOrNull(in.hash));
        o.insert(QStringLiteral("hash_mode"), in.hashMode);
        inputs.append(o);
    }

    // artifacts
    QJsonObject artifacts;
    artifacts.insert(QStringLiteral("instances"), optStringOrNull(rec.artifacts.instances));
    artifacts.insert(QStringLiteral("result_cloud"), optStringOrNull(rec.artifacts.resultCloud));
    QJsonArray shots;
    for (const QString& s : rec.artifacts.screenshots) shots.append(s);
    artifacts.insert(QStringLiteral("screenshots"), shots);
    artifacts.insert(QStringLiteral("report"), optStringOrNull(rec.artifacts.report));

    QJsonObject runJson;
    runJson.insert(QStringLiteral("schema"), QStringLiteral("pcdv.run/1"));
    runJson.insert(QStringLiteral("run_id"), rec.runId);
    runJson.insert(QStringLiteral("session_id"), rec.sessionId);
    runJson.insert(QStringLiteral("created_at"), rec.createdAt.isEmpty()
                   ? QDateTime::currentDateTime().toString(Qt::ISODate) : rec.createdAt);
    runJson.insert(QStringLiteral("source"), rec.source);
    runJson.insert(QStringLiteral("algo_id"), rec.algoId);
    runJson.insert(QStringLiteral("backend"), rec.backend);
    runJson.insert(QStringLiteral("status"), status);
    runJson.insert(QStringLiteral("duration_ms"), static_cast<double>(rec.durationMs));
    runJson.insert(QStringLiteral("params"), params);
    runJson.insert(QStringLiteral("inputs"), inputs);
    runJson.insert(QStringLiteral("metrics"), metricsObj.isEmpty()
                   ? QJsonValue(QJsonValue::Null) : QJsonValue(metricsObj));
    runJson.insert(QStringLiteral("verdict"), verdict.isEmpty()
                   ? QJsonValue(QJsonValue::Null) : QJsonValue(verdict));
    runJson.insert(QStringLiteral("artifacts"), artifacts);
    runJson.insert(QStringLiteral("error"), optStringOrNull(error));

    QFile f(runDir + QStringLiteral("/run.json"));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return fail(QStringLiteral("无法写入 run.json"));
    f.write(QJsonDocument(runJson).toJson(QJsonDocument::Indented));
    f.close();

    // 索引行 = 摘要（不含 metrics/params/inputs 全量），带 run_id + session_id。
    const QJsonObject flat = rec.metricsFlat.isEmpty() ? flattenMetrics(rec.metricsJson) : rec.metricsFlat;
    QJsonObject idx;
    idx.insert(QStringLiteral("run_id"), rec.runId);
    idx.insert(QStringLiteral("session_id"), rec.sessionId);
    idx.insert(QStringLiteral("created_at"), runJson.value(QStringLiteral("created_at")));
    idx.insert(QStringLiteral("source"), rec.source);
    idx.insert(QStringLiteral("algo_id"), rec.algoId);
    idx.insert(QStringLiteral("backend"), rec.backend);
    idx.insert(QStringLiteral("status"), status);
    idx.insert(QStringLiteral("duration_ms"), static_cast<double>(rec.durationMs));
    idx.insert(QStringLiteral("params_preset"), rec.paramsPreset);
    idx.insert(QStringLiteral("input"), rec.inputs.isEmpty() ? QString() : rec.inputs.first().name);
    idx.insert(QStringLiteral("verdict"), verdict.isEmpty()
               ? QJsonValue(QJsonValue::Null)
               : QJsonValue(verdict.value(QStringLiteral("result")).toString()));
    idx.insert(QStringLiteral("unknown_reason"), verdict.isEmpty()
               ? QString() : verdict.value(QStringLiteral("unknown_reason")).toString());
    idx.insert(QStringLiteral("metrics_flat"), flat);
    idx.insert(QStringLiteral("dir"), runDir);

    QLockFile lock(base + QStringLiteral("/.lock"));
    if (!lock.tryLock(5000)) return fail(QStringLiteral("获取 index.jsonl 锁超时"));
    QFile idxFile(base + QStringLiteral("/index.jsonl"));
    if (!idxFile.open(QIODevice::WriteOnly | QIODevice::Append)) {
        lock.unlock();
        return fail(QStringLiteral("无法追加 index.jsonl"));
    }
    idxFile.write(QJsonDocument(idx).toJson(QJsonDocument::Compact));
    idxFile.write("\n");
    idxFile.flush();
    idxFile.close();
    lock.unlock();

    // 埋点（PRD §11）：run_created / run_failed / verdict_unknown / error_occurred。
    const QJsonObject baseProps{
        {QStringLiteral("algo_id"), rec.algoId},
        {QStringLiteral("backend"), rec.backend},
        {QStringLiteral("source"), rec.source},
        {QStringLiteral("status"), status},
        {QStringLiteral("duration_ms"), static_cast<double>(rec.durationMs)},
    };
    const QString verdictResult = verdict.value(QStringLiteral("result")).toString();
    const QString unknownReason = verdict.value(QStringLiteral("unknown_reason")).toString();
    if (status == QStringLiteral("succeeded")) emitEvent(QStringLiteral("run_created"), rec.sessionId, baseProps);
    else emitEvent(QStringLiteral("run_failed"), rec.sessionId, baseProps);
    if (verdictResult == QStringLiteral("unknown")) {
        QJsonObject p = baseProps;
        p.insert(QStringLiteral("reason"), unknownReason);
        emitEvent(QStringLiteral("verdict_unknown"), rec.sessionId, p);
    }
    auto emitError = [&](const QString& kind) {
        QJsonObject p = baseProps;
        p.insert(QStringLiteral("kind"), kind);
        emitEvent(QStringLiteral("error_occurred"), rec.sessionId, p);
    };
    if (metricsInvalid) emitError(QStringLiteral("metrics_json_invalid"));
    if (verdictMissing) emitError(QStringLiteral("verdict_missing"));
    return true;
}

bool RunStore::parseRunJson(const QJsonObject& obj, RunRecord& out, QString* err) {
    auto fail = [&](const QString& msg) {
        if (err) *err = msg;
        return false;
    };
    const QString schema = obj.value(QStringLiteral("schema")).toString();
    if (schema != QStringLiteral("pcdv.run/1"))
        return fail(QStringLiteral("run.json schema 非法：") + schema);
    out = RunRecord{};
    out.runId = obj.value(QStringLiteral("run_id")).toString();
    if (out.runId.isEmpty()) return fail(QStringLiteral("run.json 缺 run_id"));
    out.sessionId = obj.value(QStringLiteral("session_id")).toString();
    out.createdAt = obj.value(QStringLiteral("created_at")).toString();
    out.source = obj.value(QStringLiteral("source")).toString();
    out.algoId = obj.value(QStringLiteral("algo_id")).toString();
    out.backend = obj.value(QStringLiteral("backend")).toString();
    out.status = obj.value(QStringLiteral("status")).toString();
    if (out.status != QStringLiteral("succeeded") && out.status != QStringLiteral("failed") &&
        out.status != QStringLiteral("aborted"))
        return fail(QStringLiteral("run.json status 非法：") + out.status);
    out.durationMs = static_cast<qint64>(obj.value(QStringLiteral("duration_ms")).toDouble());
    const QJsonObject params = obj.value(QStringLiteral("params")).toObject();
    out.paramsPreset = params.value(QStringLiteral("preset")).toString();
    out.paramsExpanded = params.value(QStringLiteral("expanded")).toObject();
    for (const auto& v : obj.value(QStringLiteral("inputs")).toArray()) {
        const QJsonObject o = v.toObject();
        RunInput in;
        in.role = o.value(QStringLiteral("role")).toString();
        in.name = o.value(QStringLiteral("name")).toString();
        in.points = o.value(QStringLiteral("points")).toInt();
        in.hash = optString(o.value(QStringLiteral("hash")));
        in.hashMode = o.value(QStringLiteral("hash_mode")).toString();
        out.inputs.append(in);
    }
    const QJsonValue m = obj.value(QStringLiteral("metrics"));
    if (m.isObject()) out.metricsJson = QString::fromUtf8(QJsonDocument(m.toObject()).toJson(QJsonDocument::Compact));
    const QJsonValue v = obj.value(QStringLiteral("verdict"));
    if (v.isObject()) {
        const QJsonObject vo = v.toObject();
        const QString result = vo.value(QStringLiteral("result")).toString();
        if (result != QStringLiteral("pass") && result != QStringLiteral("fail") &&
            result != QStringLiteral("unknown"))
            return fail(QStringLiteral("run.json verdict.result 非法：") + result);
        out.verdict = vo;
    } else if (!v.isNull() && !v.isUndefined()) {
        return fail(QStringLiteral("run.json verdict 必须是对象或 null"));
    }
    const QJsonObject a = obj.value(QStringLiteral("artifacts")).toObject();
    out.artifacts.instances = optString(a.value(QStringLiteral("instances")));
    out.artifacts.resultCloud = optString(a.value(QStringLiteral("result_cloud")));
    for (const auto& s : a.value(QStringLiteral("screenshots")).toArray())
        out.artifacts.screenshots.append(s.toString());
    out.artifacts.report = optString(a.value(QStringLiteral("report")));
    out.error = optString(obj.value(QStringLiteral("error")));
    out.metricsFlat = flattenMetrics(out.metricsJson);
    return true;
}

QList<RunRecord> RunStore::listRuns(int limit) {
    QList<RunRecord> out;
    QFile f(runsDir() + QStringLiteral("/index.jsonl"));
    if (!f.open(QIODevice::ReadOnly)) return out;
    QTextStream ts(&f);
    ts.setEncoding(QStringConverter::Utf8);
    while (!ts.atEnd()) {
        const QString line = ts.readLine().trimmed();
        if (line.isEmpty()) continue;
        const QJsonDocument jd = QJsonDocument::fromJson(line.toUtf8());
        if (!jd.isObject()) continue;
        const QJsonObject o = jd.object();
        RunRecord r;
        r.runId = o.value(QStringLiteral("run_id")).toString();
        if (r.runId.isEmpty()) continue;
        r.sessionId = o.value(QStringLiteral("session_id")).toString();
        r.createdAt = o.value(QStringLiteral("created_at")).toString();
        r.source = o.value(QStringLiteral("source")).toString();
        r.algoId = o.value(QStringLiteral("algo_id")).toString();
        r.backend = o.value(QStringLiteral("backend")).toString();
        r.status = o.value(QStringLiteral("status")).toString();
        r.durationMs = static_cast<qint64>(o.value(QStringLiteral("duration_ms")).toDouble());
        r.paramsPreset = o.value(QStringLiteral("params_preset")).toString();
        r.metricsFlat = o.value(QStringLiteral("metrics_flat")).toObject();
        const QString verdict = optString(o.value(QStringLiteral("verdict")));
        if (!verdict.isEmpty()) {
            r.verdict.insert(QStringLiteral("result"), verdict);
            r.verdict.insert(QStringLiteral("unknown_reason"),
                             o.value(QStringLiteral("unknown_reason")).toString());
        }
        RunInput in;
        in.role = QStringLiteral("primary");
        in.name = o.value(QStringLiteral("input")).toString();
        if (!in.name.isEmpty()) r.inputs.append(in);
        out.push_front(r);
    }
    if (limit > 0 && out.size() > limit) out = out.mid(0, limit);
    return out;
}

bool RunStore::readRun(const QString& runId, RunRecord& out, QString* err) {
    const QString path = runsDir() + QStringLiteral("/") + runId + QStringLiteral("/run.json");
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (err) *err = QStringLiteral("无法打开 ") + path;
        return false;
    }
    QJsonParseError pe{};
    const QJsonDocument jd = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !jd.isObject()) {
        if (err) *err = QStringLiteral("run.json 不是合法 JSON 对象：") + runId;
        return false;
    }
    return parseRunJson(jd.object(), out, err);
}

bool RunStore::canonicalDigest(const RunRecord& rec, RunDigest& out, QString* err) {
    const QJsonObject metrics = parseMetricsObject(rec.metricsJson);
    QJsonObject canon;
    canon.insert(QStringLiteral("algo_id"), rec.algoId);
    canon.insert(QStringLiteral("backend"), rec.backend);
    canon.insert(QStringLiteral("params_expanded"), rec.paramsExpanded);
    QJsonArray hashes;
    out.hashModes.clear();
    out.strict = !rec.inputs.isEmpty();
    for (const RunInput& in : rec.inputs) {
        hashes.append(in.hash);
        out.hashModes.append(in.hashMode);
        if (in.hashMode != QStringLiteral("full")) out.strict = false;
    }
    canon.insert(QStringLiteral("inputs"), hashes);
    canon.insert(QStringLiteral("metrics"), stripValue(metrics, 0));
    const QByteArray payload = QJsonDocument(canon).toJson(QJsonDocument::Compact);
    out.digest = QString::fromLatin1(QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex());
    if (out.digest.isEmpty()) {
        if (err) *err = QStringLiteral("digest 计算失败");
        return false;
    }
    return true;
}

QString RunStore::equivalence(const RunDigest& a, const RunDigest& b) {
    if (a.digest.isEmpty() || b.digest.isEmpty()) return QStringLiteral("different");
    if (a.digest != b.digest) return QStringLiteral("different");
    return (a.strict && b.strict) ? QStringLiteral("strict") : QStringLiteral("sampled");
}

bool RunStore::writeInstances(const QString& runId, const QList<InstanceRecord>& items,
                              QString* err) {
    auto fail = [&](const QString& msg) {
        if (err) *err = msg;
        return false;
    };
    if (runId.isEmpty()) return fail(QStringLiteral("run_id 为空"));
    static const QStringList kMatch{QStringLiteral("tp"), QStringLiteral("fp"), QStringLiteral("fn")};
    static const QStringList kSource{QStringLiteral("gt"), QStringLiteral("pred"),
                                     QStringLiteral("human")};
    QByteArray payload;
    for (const InstanceRecord& it : items) {
        if (it.instanceId.isEmpty()) return fail(QStringLiteral("实例缺少 instance_id"));
        if (!kMatch.contains(it.match))
            return fail(QStringLiteral("实例 %1 的 match 非法：%2").arg(it.instanceId, it.match));
        if (!kSource.contains(it.source))
            return fail(QStringLiteral("实例 %1 的 source 非法：%2").arg(it.instanceId, it.source));
        if (!std::isfinite(it.iou)) return fail(QStringLiteral("实例 %1 的 iou 非有限").arg(it.instanceId));
        QJsonObject o;
        o.insert(QStringLiteral("schema"), QStringLiteral("pcdv.instances/1"));
        o.insert(QStringLiteral("instance_id"), it.instanceId);
        o.insert(QStringLiteral("pred_id"), it.predId.isEmpty()
                 ? QJsonValue(QJsonValue::Null) : QJsonValue(it.predId));
        o.insert(QStringLiteral("iou"), it.iou);
        o.insert(QStringLiteral("match"), it.match);
        o.insert(QStringLiteral("label"), it.label);
        o.insert(QStringLiteral("source"), it.source);
        payload += QJsonDocument(o).toJson(QJsonDocument::Compact);
        payload += '\n';
    }
    const QString dir = runsDir() + QStringLiteral("/") + runId;
    if (!QDir().mkpath(dir)) return fail(QStringLiteral("无法创建目录：") + dir);
    QFile f(dir + QStringLiteral("/instances.jsonl"));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return fail(QStringLiteral("无法写入 instances.jsonl"));
    f.write(payload);
    f.close();
    return true;
}

bool RunStore::readInstances(const QString& runId, QList<InstanceRecord>& out, QString* err) {
    out.clear();
    const QString path = runsDir() + QStringLiteral("/") + runId + QStringLiteral("/instances.jsonl");
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (err) *err = QStringLiteral("无法打开 ") + path;
        return false;
    }
    static const QStringList kMatch{QStringLiteral("tp"), QStringLiteral("fp"), QStringLiteral("fn")};
    static const QStringList kSource{QStringLiteral("gt"), QStringLiteral("pred"),
                                     QStringLiteral("human")};
    int lineNo = 0;
    while (!f.atEnd()) {
        const QByteArray line = f.readLine().trimmed();
        ++lineNo;
        if (line.isEmpty()) continue;
        QJsonParseError pe{};
        const QJsonDocument jd = QJsonDocument::fromJson(line, &pe);
        if (pe.error != QJsonParseError::NoError || !jd.isObject()) {
            if (err) *err = QStringLiteral("instances.jsonl 第 %1 行不是合法 JSON 对象").arg(lineNo);
            return false;
        }
        const QJsonObject o = jd.object();
        if (o.value(QStringLiteral("schema")).toString() != QStringLiteral("pcdv.instances/1")) {
            if (err) *err = QStringLiteral("instances.jsonl 第 %1 行 schema 非法").arg(lineNo);
            return false;
        }
        InstanceRecord it;
        it.instanceId = o.value(QStringLiteral("instance_id")).toString();
        if (it.instanceId.isEmpty()) {
            if (err) *err = QStringLiteral("instances.jsonl 第 %1 行缺 instance_id").arg(lineNo);
            return false;
        }
        it.predId = o.value(QStringLiteral("pred_id")).isString()
                        ? o.value(QStringLiteral("pred_id")).toString() : QString();
        if (!o.value(QStringLiteral("iou")).isDouble()) {
            if (err) *err = QStringLiteral("instances.jsonl 第 %1 行 iou 不是数值").arg(lineNo);
            return false;
        }
        it.iou = o.value(QStringLiteral("iou")).toDouble();
        it.match = o.value(QStringLiteral("match")).toString();
        if (!kMatch.contains(it.match)) {
            if (err) *err = QStringLiteral("instances.jsonl 第 %1 行 match 非法：%2")
                                .arg(lineNo).arg(it.match);
            return false;
        }
        it.label = o.value(QStringLiteral("label")).toString();
        it.source = o.value(QStringLiteral("source")).toString();
        if (!kSource.contains(it.source)) {
            if (err) *err = QStringLiteral("instances.jsonl 第 %1 行 source 非法：%2")
                                .arg(lineNo).arg(it.source);
            return false;
        }
        out.append(it);
    }
    return true;
}

}  // namespace pcdv
