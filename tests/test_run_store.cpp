/**
 * test_run_store.cpp — run 工单化（PRD v1.3 §7.1 / §7.2 / §7.4，§8-A）。
 *
 * 覆盖：run.json 必填字段 + index.jsonl、失败也留痕且 error 非空、metrics_json 非法兜底、
 * verdict 值域校验、canonicalDigest 剔除 _ms/device/run_id（elapsed 变 digest 等、f1 变 digest 不等）、
 * 三态一致（strict/sampled/different）、instances.jsonl 读写与非法值域报错、输入哈希临界与确定性。
 */

#include <gtest/gtest.h>

#include "../pipeline/CloudHash.h"
#include "../pipeline/RunStore.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <climits>

using namespace pcdv;

namespace {

class RunStoreTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(m_tmp.isValid());
        m_oldCwd = QDir::currentPath();
        ASSERT_TRUE(QDir::setCurrent(m_tmp.path()));
    }
    void TearDown() override { QDir::setCurrent(m_oldCwd); }

    QTemporaryDir m_tmp;
    QString m_oldCwd;
};

QString metricsJson(double elapsedMs, double f1, const QString& device = QStringLiteral("cpu")) {
    const QJsonObject obj{
        {QStringLiteral("algorithm_id"), QStringLiteral("defect.surface-residual")},
        {QStringLiteral("metrics"),
         QJsonArray{
             QJsonObject{{QStringLiteral("key"), QStringLiteral("precision")},
                         {QStringLiteral("value"), 0.9},
                         {QStringLiteral("threshold"), 0.80},
                         {QStringLiteral("higher_is_better"), true},
                         {QStringLiteral("pass"), true}},
             QJsonObject{{QStringLiteral("key"), QStringLiteral("recall")},
                         {QStringLiteral("value"), 0.9},
                         {QStringLiteral("threshold"), 0.85},
                         {QStringLiteral("higher_is_better"), true},
                         {QStringLiteral("pass"), true}},
             QJsonObject{{QStringLiteral("key"), QStringLiteral("f1")},
                         {QStringLiteral("value"), f1},
                         {QStringLiteral("threshold"), 0.80},
                         {QStringLiteral("higher_is_better"), true},
                         {QStringLiteral("pass"), f1 >= 0.80}},
             QJsonObject{{QStringLiteral("key"), QStringLiteral("elapsed_ms")},
                         {QStringLiteral("value"), elapsedMs},
                         {QStringLiteral("unit"), QStringLiteral("ms")}},
         }},
        {QStringLiteral("timestamp"), QStringLiteral("2026-12-23T12:00:00Z")},
        {QStringLiteral("device"), device},
        {QStringLiteral("run_id"), QStringLiteral("legacy-1")},
        {QStringLiteral("session_id"), QStringLiteral("legacy-session")},
    };
    return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

RunRecord makeRecord(const QString& runId, double elapsedMs = 100.0, double f1 = 0.9,
                     const QString& hashMode = QStringLiteral("full")) {
    RunRecord r;
    r.runId = runId;
    r.sessionId = QStringLiteral("ui-20261223T120000Z-abcdef");
    r.createdAt = QStringLiteral("2026-12-23T20:00:00");
    r.source = QStringLiteral("ui");
    r.algoId = QStringLiteral("defect.surface-residual");
    r.backend = QStringLiteral("ort");
    r.status = QStringLiteral("succeeded");
    r.durationMs = static_cast<qint64>(elapsedMs);
    r.paramsPreset = QStringLiteral("default");
    r.paramsExpanded = QJsonObject{{QStringLiteral("defect_depth"), 0.15},
                                   {QStringLiteral("min_cluster_points"), 4}};
    RunInput in;
    in.role = QStringLiteral("primary");
    in.name = QStringLiteral("sheet_bracket.ply");
    in.points = 1200;
    in.hash = QStringLiteral("a1b2c3d4e5f6");
    in.hashMode = hashMode;
    r.inputs.append(in);
    r.metricsJson = metricsJson(elapsedMs, f1);
    r.verdict = QJsonObject{{QStringLiteral("result"), QStringLiteral("pass")},
                            {QStringLiteral("unknown_reason"), QString()}};
    return r;
}

}  // namespace

TEST_F(RunStoreTest, AppendWritesRunJsonAndIndex) {
    const RunRecord rec = makeRecord(QStringLiteral("r-test-0001"));
    QString err;
    ASSERT_TRUE(RunStore::append(rec, &err)) << err.toStdString();

    const QString runPath = QStringLiteral("out/runs/r-test-0001/run.json");
    QFile f(runPath);
    ASSERT_TRUE(f.open(QIODevice::ReadOnly));
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    EXPECT_EQ(o.value(QStringLiteral("schema")).toString(), QStringLiteral("pcdv.run/1"));
    EXPECT_EQ(o.value(QStringLiteral("run_id")).toString(), QStringLiteral("r-test-0001"));
    EXPECT_EQ(o.value(QStringLiteral("session_id")).toString(), QStringLiteral("ui-20261223T120000Z-abcdef"));
    EXPECT_EQ(o.value(QStringLiteral("source")).toString(), QStringLiteral("ui"));
    EXPECT_EQ(o.value(QStringLiteral("status")).toString(), QStringLiteral("succeeded"));
    EXPECT_EQ(o.value(QStringLiteral("verdict")).toObject().value(QStringLiteral("result")).toString(),
              QStringLiteral("pass"));
    const QJsonObject params = o.value(QStringLiteral("params")).toObject();
    EXPECT_EQ(params.value(QStringLiteral("preset")).toString(), QStringLiteral("default"));
    EXPECT_DOUBLE_EQ(params.value(QStringLiteral("expanded")).toObject()
                         .value(QStringLiteral("defect_depth")).toDouble(), 0.15);
    const QJsonArray inputs = o.value(QStringLiteral("inputs")).toArray();
    ASSERT_EQ(inputs.size(), 1);
    EXPECT_EQ(inputs[0].toObject().value(QStringLiteral("role")).toString(), QStringLiteral("primary"));
    EXPECT_EQ(inputs[0].toObject().value(QStringLiteral("hash_mode")).toString(), QStringLiteral("full"));
    EXPECT_EQ(inputs[0].toObject().value(QStringLiteral("points")).toInt(), 1200);
    const QJsonObject artifacts = o.value(QStringLiteral("artifacts")).toObject();
    EXPECT_TRUE(artifacts.value(QStringLiteral("instances")).isNull());
    EXPECT_TRUE(artifacts.value(QStringLiteral("screenshots")).isArray());

    // index.jsonl 每行带 run_id + session_id
    QFile idx(QStringLiteral("out/runs/index.jsonl"));
    ASSERT_TRUE(idx.open(QIODevice::ReadOnly));
    const QByteArray line = idx.readLine().trimmed();
    const QJsonObject io = QJsonDocument::fromJson(line).object();
    EXPECT_EQ(io.value(QStringLiteral("run_id")).toString(), QStringLiteral("r-test-0001"));
    EXPECT_EQ(io.value(QStringLiteral("session_id")).toString(), QStringLiteral("ui-20261223T120000Z-abcdef"));

    RunRecord back;
    ASSERT_TRUE(RunStore::readRun(QStringLiteral("r-test-0001"), back, &err)) << err.toStdString();
    EXPECT_EQ(back.runId, rec.runId);
    EXPECT_EQ(back.verdict.value(QStringLiteral("result")).toString(), QStringLiteral("pass"));
    EXPECT_EQ(back.inputs.size(), 1);
    EXPECT_EQ(back.inputs[0].hashMode, QStringLiteral("full"));

    const QList<RunRecord> list = RunStore::listRuns(10);
    ASSERT_EQ(list.size(), 1);
    EXPECT_EQ(list[0].runId, QStringLiteral("r-test-0001"));
    EXPECT_EQ(list[0].verdict.value(QStringLiteral("result")).toString(), QStringLiteral("pass"));
}

TEST_F(RunStoreTest, FailedRunLeavesTraceWithError) {
    RunRecord rec = makeRecord(QStringLiteral("r-test-fail-1"));
    rec.status = QStringLiteral("failed");
    rec.error = QStringLiteral("参数越界：defect_depth");
    rec.metricsJson.clear();
    rec.verdict = {};
    QString err;
    ASSERT_TRUE(RunStore::append(rec, &err)) << err.toStdString();

    RunRecord back;
    ASSERT_TRUE(RunStore::readRun(rec.runId, back, &err)) << err.toStdString();
    EXPECT_EQ(back.status, QStringLiteral("failed"));
    EXPECT_EQ(back.error, QStringLiteral("参数越界：defect_depth"));
    EXPECT_TRUE(back.verdict.isEmpty());

    QFile f(QStringLiteral("out/runs/r-test-fail-1/run.json"));
    ASSERT_TRUE(f.open(QIODevice::ReadOnly));
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    EXPECT_TRUE(o.value(QStringLiteral("verdict")).isNull());
    EXPECT_EQ(o.value(QStringLiteral("error")).toString(), QStringLiteral("参数越界：defect_depth"));

    // 索引追加一行
    QFile idx(QStringLiteral("out/runs/index.jsonl"));
    ASSERT_TRUE(idx.open(QIODevice::ReadOnly));
    EXPECT_EQ(idx.readAll().count('\n'), 1);

    // 埋点 run_failed 写入 out/telemetry/events.jsonl
    QFile ev(QStringLiteral("out/telemetry/events.jsonl"));
    ASSERT_TRUE(ev.open(QIODevice::ReadOnly));
    const QByteArray events = ev.readAll();
    EXPECT_TRUE(events.contains("\"event\":\"run_failed\""));
}

TEST_F(RunStoreTest, InvalidMetricsJsonFallsBackToError) {
    RunRecord rec = makeRecord(QStringLiteral("r-test-badmetrics"));
    rec.metricsJson = QStringLiteral("{not-a-json");
    rec.verdict = {};
    QString err;
    ASSERT_TRUE(RunStore::append(rec, &err)) << err.toStdString();
    RunRecord back;
    ASSERT_TRUE(RunStore::readRun(rec.runId, back, &err)) << err.toStdString();
    EXPECT_EQ(back.status, QStringLiteral("failed"));
    EXPECT_EQ(back.error, QStringLiteral("metrics_json_invalid"));
    EXPECT_TRUE(back.verdict.isEmpty());
    QFile ev(QStringLiteral("out/telemetry/events.jsonl"));
    ASSERT_TRUE(ev.open(QIODevice::ReadOnly));
    EXPECT_TRUE(ev.readAll().contains("\"kind\":\"metrics_json_invalid\""));
}

TEST_F(RunStoreTest, RejectsInvalidSourceAndStatus) {
    RunRecord rec = makeRecord(QStringLiteral("r-test-badsrc"));
    rec.source = QStringLiteral("cli");
    QString err;
    EXPECT_FALSE(RunStore::append(rec, &err));
    EXPECT_TRUE(err.contains(QStringLiteral("source")));
    rec = makeRecord(QStringLiteral("r-test-badstatus"));
    rec.status = QStringLiteral("ok");
    EXPECT_FALSE(RunStore::append(rec, &err));
    EXPECT_TRUE(err.contains(QStringLiteral("status")));
}

TEST_F(RunStoreTest, ReadRejectsInvalidVerdictResult) {
    const QString dir = QStringLiteral("out/runs/r-test-badverdict");
    ASSERT_TRUE(QDir().mkpath(dir));
    const QJsonObject o{
        {QStringLiteral("schema"), QStringLiteral("pcdv.run/1")},
        {QStringLiteral("run_id"), QStringLiteral("r-test-badverdict")},
        {QStringLiteral("session_id"), QStringLiteral("batch-20261223T120000Z")},
        {QStringLiteral("status"), QStringLiteral("succeeded")},
        {QStringLiteral("verdict"), QJsonObject{{QStringLiteral("result"), QStringLiteral("ok")}}},
    };
    QFile f(dir + QStringLiteral("/run.json"));
    ASSERT_TRUE(f.open(QIODevice::WriteOnly));
    f.write(QJsonDocument(o).toJson());
    f.close();
    RunRecord back;
    QString err;
    EXPECT_FALSE(RunStore::readRun(QStringLiteral("r-test-badverdict"), back, &err));
    EXPECT_TRUE(err.contains(QStringLiteral("verdict.result"))) << err.toStdString();
}

TEST_F(RunStoreTest, DigestIgnoresRunIdElapsedAndDevice) {
    RunRecord a = makeRecord(QStringLiteral("r-test-d1"), 100.0, 0.9);
    RunRecord b = makeRecord(QStringLiteral("r-test-d2"), 999.0, 0.9);
    b.sessionId = QStringLiteral("ui-other");
    b.createdAt = QStringLiteral("2026-12-24T08:00:00");
    b.metricsJson = metricsJson(999.0, 0.9, QStringLiteral("cuda"));
    RunDigest da, db;
    QString err;
    ASSERT_TRUE(RunStore::canonicalDigest(a, da, &err)) << err.toStdString();
    ASSERT_TRUE(RunStore::canonicalDigest(b, db, &err)) << err.toStdString();
    EXPECT_EQ(da.digest, db.digest);
    EXPECT_TRUE(da.strict);
    EXPECT_EQ(RunStore::equivalence(da, db), QStringLiteral("strict"));

    // 仅 f1 不同 → digest 必须不等
    RunRecord c = b;
    c.metricsJson = metricsJson(999.0, 0.7, QStringLiteral("cuda"));
    RunDigest dc;
    ASSERT_TRUE(RunStore::canonicalDigest(c, dc, &err));
    EXPECT_NE(da.digest, dc.digest);
    EXPECT_EQ(RunStore::equivalence(da, dc), QStringLiteral("different"));
}

TEST_F(RunStoreTest, EquivalenceSampledWhenAnySampled) {
    RunRecord a = makeRecord(QStringLiteral("r-test-s1"), 10.0, 0.9, QStringLiteral("sampled"));
    RunRecord b = makeRecord(QStringLiteral("r-test-s2"), 20.0, 0.9, QStringLiteral("sampled"));
    RunDigest da, db;
    ASSERT_TRUE(RunStore::canonicalDigest(a, da));
    ASSERT_TRUE(RunStore::canonicalDigest(b, db));
    EXPECT_FALSE(da.strict);
    EXPECT_EQ(RunStore::equivalence(da, db), QStringLiteral("sampled"));

    // 同 digest 但任一侧为 sampled → 只能判「结果一致（抽样）」，不得判严格一致
    RunRecord c = makeRecord(QStringLiteral("r-test-s3"), 20.0, 0.9, QStringLiteral("full"));
    RunDigest dc;
    ASSERT_TRUE(RunStore::canonicalDigest(c, dc));
    EXPECT_TRUE(dc.strict);
    EXPECT_EQ(RunStore::equivalence(da, dc), QStringLiteral("sampled"));
}

TEST_F(RunStoreTest, InstancesWriteReadRoundTrip) {
    const QString runId = QStringLiteral("r-test-inst");
    QList<InstanceRecord> items;
    items.append({QStringLiteral("gt-1"), QStringLiteral("pred-7"), 0.82, QStringLiteral("tp"),
                  QStringLiteral("pit"), QStringLiteral("gt")});
    items.append({QStringLiteral("gt-2"), QString(), 0.10, QStringLiteral("fn"),
                  QStringLiteral("scratch"), QStringLiteral("gt")});
    items.append({QStringLiteral("gt-3"), QStringLiteral("pred-9"), 0.05, QStringLiteral("fp"),
                  QStringLiteral("pit"), QStringLiteral("pred")});
    QString err;
    ASSERT_TRUE(RunStore::writeInstances(runId, items, &err)) << err.toStdString();

    QFile f(QStringLiteral("out/runs/r-test-inst/instances.jsonl"));
    ASSERT_TRUE(f.open(QIODevice::ReadOnly));
    const QByteArray first = f.readLine();
    const QJsonObject fo = QJsonDocument::fromJson(first).object();
    EXPECT_EQ(fo.value(QStringLiteral("schema")).toString(), QStringLiteral("pcdv.instances/1"));
    EXPECT_EQ(fo.value(QStringLiteral("match")).toString(), QStringLiteral("tp"));
    EXPECT_TRUE(fo.contains(QStringLiteral("pred_id")));

    QList<InstanceRecord> back;
    ASSERT_TRUE(RunStore::readInstances(runId, back, &err)) << err.toStdString();
    ASSERT_EQ(back.size(), 3);
    EXPECT_EQ(back[0].instanceId, QStringLiteral("gt-1"));
    EXPECT_EQ(back[0].predId, QStringLiteral("pred-7"));
    EXPECT_DOUBLE_EQ(back[0].iou, 0.82);
    EXPECT_EQ(back[0].match, QStringLiteral("tp"));
    EXPECT_EQ(back[0].source, QStringLiteral("gt"));
    EXPECT_TRUE(back[1].predId.isEmpty());
    EXPECT_EQ(back[2].match, QStringLiteral("fp"));

    // 写路径拒绝非法 match/source
    QList<InstanceRecord> bad = items;
    bad[0].match = QStringLiteral("maybe");
    EXPECT_FALSE(RunStore::writeInstances(runId, bad, &err));
    EXPECT_TRUE(err.contains(QStringLiteral("match")));
    bad = items;
    bad[0].source = QStringLiteral("robot");
    EXPECT_FALSE(RunStore::writeInstances(runId, bad, &err));
    EXPECT_TRUE(err.contains(QStringLiteral("source")));

    // 空列表合法
    ASSERT_TRUE(RunStore::writeInstances(runId, {}, &err));
    ASSERT_TRUE(RunStore::readInstances(runId, back, &err));
    EXPECT_TRUE(back.isEmpty());

    // 读路径值域校验：手写非法行 → 明确报错（含行号与字段名），不静默吞
    ASSERT_TRUE(QDir().mkpath(QStringLiteral("out/runs/r-test-inst-bad")));
    QFile badFile(QStringLiteral("out/runs/r-test-inst-bad/instances.jsonl"));
    ASSERT_TRUE(badFile.open(QIODevice::WriteOnly));
    badFile.write("{\"schema\":\"pcdv.instances/1\",\"instance_id\":\"x\",\"pred_id\":null,"
                  "\"iou\":0.5,\"match\":\"banana\",\"label\":\"pit\",\"source\":\"gt\"}\n");
    badFile.close();
    EXPECT_FALSE(RunStore::readInstances(QStringLiteral("r-test-inst-bad"), back, &err));
    EXPECT_TRUE(err.contains(QStringLiteral("第 1 行")) && err.contains(QStringLiteral("match")))
        << err.toStdString();
}

TEST_F(RunStoreTest, CloudHashDeterministicAndBoundary) {
    PointCloud cloud;
    cloud.resize(3);
    cloud.xyz() = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f};

    // 恰好等于上限 → full；超过 → sampled；forceFull → full
    const CloudHashResult hFull = hashCloud(cloud, 3);
    EXPECT_EQ(hFull.mode, QStringLiteral("full"));
    EXPECT_EQ(hFull.points, 3);
    EXPECT_EQ(hFull.hash.size(), 64);
    const CloudHashResult hFull2 = hashCloud(cloud, 3);
    EXPECT_EQ(hFull.hash, hFull2.hash);

    const CloudHashResult hSampled = hashCloud(cloud, 2);
    EXPECT_EQ(hSampled.mode, QStringLiteral("sampled"));
    EXPECT_EQ(hSampled.hash, hashCloud(cloud, 2).hash);
    EXPECT_NE(hFull.hash, hSampled.hash);

    const CloudHashResult hForce = hashCloud(cloud, 2, true);
    EXPECT_EQ(hForce.mode, QStringLiteral("full"));
    EXPECT_EQ(hForce.hash, hFull.hash);

    cloud.xyz()[0] = 1.5f;
    EXPECT_NE(hFull.hash, hashCloud(cloud, 3).hash);
}
