/**
 * test_eval_verdict.cpp — 判定规则（PRD v1.3 §7.3 / §8-C，架构回执 B1/B2 的 6 条必落用例）。
 *
 * 覆盖：
 *   ① pass_flag 型（measure.dimensions 三轴齐 → pass/source=pass_flag；只配单轴 → unknown/missing_metric）
 *   ② 越界 + 缺键并存 → fail（非 unknown），indeterminate_keys 含缺键，thresholds 缺键为 null
 *   ③ defect 无 GT → unknown + no_gt（不是 missing_metric）
 *   ④ denoise 有 GT 无离群标签（只有 chamfer）→ 按 chamfer 正常 pass
 *   ⑤ register 无 GT 默认 5.0 判 pass；preset 覆盖 0.5 → fail + source=override
 *   ⑥ 无 acceptance → no_acceptance 优先于其它原因
 *   ⑦ 非有限值（内存注入 NaN）→ unknown + non_finite
 *   ⑧ 无阈值且无 pass 布尔 → unknown + no_threshold，thresholds[key]=null
 */

#include <gtest/gtest.h>

#include "../pipeline/EvalVerdict.h"

#include <QJsonArray>
#include <QJsonObject>

#include <cmath>
#include <limits>
#include <string>

using pcdv::EvalVerdictInput;
using pcdv::EvalVerdictResult;
using pcdv::Metric;
using pcdv::MetricsContainer;
using pcdv::evalVerdict;

namespace {

QJsonObject acceptance(const QString& family, const QStringList& required,
                       const QStringList& passFlags = {}) {
    QJsonObject a;
    a.insert(QStringLiteral("family"), family);
    QJsonArray req;
    for (const QString& k : required) req.append(k);
    a.insert(QStringLiteral("required"), req);
    QJsonArray pf;
    for (const QString& k : passFlags) pf.append(k);
    a.insert(QStringLiteral("pass_flag_keys"), pf);
    a.insert(QStringLiteral("unknown_policy"), QStringLiteral("unknown"));
    return a;
}

Metric metric(const QString& key, double value, bool hasThreshold = false, double threshold = 0.0,
              bool higher = false, int passState = -1) {
    Metric m;
    m.key = key.toStdString();
    m.value = value;
    m.hasThreshold = hasThreshold;
    m.threshold = threshold;
    m.higherIsBetter = higher;
    m.passState = passState;
    return m;
}

MetricsContainer mc(std::initializer_list<Metric> items) {
    MetricsContainer c;
    for (const Metric& m : items) c.add(m);
    return c;
}

QStringList toList(const QJsonValue& v) {
    QStringList l;
    for (const auto& e : v.toArray()) l.append(e.toString());
    return l;
}

const QJsonObject& kDefect() {
    static const QJsonObject v = acceptance(
        QStringLiteral("defect"),
        {QStringLiteral("precision"), QStringLiteral("recall"), QStringLiteral("f1")});
    return v;
}
const QJsonObject& kDenoise() {
    static const QJsonObject v = acceptance(QStringLiteral("denoise"), {QStringLiteral("chamfer")});
    return v;
}
const QJsonObject& kRegister() {
    static const QJsonObject v = acceptance(QStringLiteral("register"), {QStringLiteral("rmse")});
    return v;
}
const QJsonObject& kMeasureDims() {
    static const QJsonObject v = acceptance(
        QStringLiteral("measure"),
        {QStringLiteral("aabb_x_dev"), QStringLiteral("aabb_y_dev"), QStringLiteral("aabb_z_dev")},
        {QStringLiteral("aabb_x_dev"), QStringLiteral("aabb_y_dev"), QStringLiteral("aabb_z_dev")});
    return v;
}
const QJsonObject& kMeasurePrim() {
    static const QJsonObject v = acceptance(QStringLiteral("measure"), {});
    return v;
}

}  // namespace

// ①a measure.dimensions 三轴齐 + pass:true 无 threshold → pass + source=pass_flag + thresholds 三键 null
TEST(EvalVerdict, MeasurePassFlagPass) {
    EvalVerdictInput in;
    in.acceptance = kMeasureDims();
    in.metrics = mc({metric(QStringLiteral("aabb_x_dev"), 0.02, false, 0.0, false, 1),
                     metric(QStringLiteral("aabb_y_dev"), 0.03, false, 0.0, false, 1),
                     metric(QStringLiteral("aabb_z_dev"), 0.04, false, 0.0, false, 1)});
    const EvalVerdictResult r = evalVerdict(in);
    EXPECT_EQ(r.result, QStringLiteral("pass"));
    EXPECT_TRUE(r.unknownReason.isEmpty());
    EXPECT_EQ(r.rule.value(QStringLiteral("source")).toString(), QStringLiteral("pass_flag"));
    EXPECT_EQ(toList(r.rule.value(QStringLiteral("pass_flag_keys"))),
              QStringList({QStringLiteral("aabb_x_dev"), QStringLiteral("aabb_y_dev"),
                           QStringLiteral("aabb_z_dev")}));
    const QJsonObject th = r.rule.value(QStringLiteral("thresholds")).toObject();
    EXPECT_TRUE(th.contains(QStringLiteral("aabb_x_dev")) && th.value(QStringLiteral("aabb_x_dev")).isNull());
    EXPECT_TRUE(th.value(QStringLiteral("aabb_y_dev")).isNull());
    EXPECT_TRUE(th.value(QStringLiteral("aabb_z_dev")).isNull());
    EXPECT_TRUE(r.missingRequired.isEmpty());
    EXPECT_TRUE(r.indeterminateKeys.isEmpty());
    EXPECT_DOUBLE_EQ(r.actual.value(QStringLiteral("aabb_x_dev")).toDouble(), 0.02);
}

// ①b 只给 aabb_x_dev → unknown + missing_metric + missing_required 列出其余两轴
TEST(EvalVerdict, MeasurePassFlagPartialMissing) {
    EvalVerdictInput in;
    in.acceptance = kMeasureDims();
    in.metrics = mc({metric(QStringLiteral("aabb_x_dev"), 0.02, false, 0.0, false, 1)});
    const EvalVerdictResult r = evalVerdict(in);
    EXPECT_EQ(r.result, QStringLiteral("unknown"));
    EXPECT_EQ(r.unknownReason, QStringLiteral("missing_metric"));
    EXPECT_EQ(r.missingRequired, QStringList({QStringLiteral("aabb_y_dev"), QStringLiteral("aabb_z_dev")}));
    const QJsonObject th = r.rule.value(QStringLiteral("thresholds")).toObject();
    EXPECT_TRUE(th.value(QStringLiteral("aabb_y_dev")).isNull());
    EXPECT_TRUE(th.value(QStringLiteral("aabb_z_dev")).isNull());
    // 已有键仍是 pass 布尔判定
    EXPECT_EQ(toList(r.rule.value(QStringLiteral("pass_flag_keys"))), QStringList({QStringLiteral("aabb_x_dev")}));
    EXPECT_EQ(r.rule.value(QStringLiteral("source")).toString(), QStringLiteral("pass_flag"));
}

// ② 越界 + 缺键并存：precision 达标、recall 越界、f1 缺失 → fail（非 unknown）
TEST(EvalVerdict, FailWinsOverIndeterminate) {
    EvalVerdictInput in;
    in.acceptance = kDefect();
    in.metrics = mc({metric(QStringLiteral("precision"), 0.9, true, 0.80, true, 1),
                     metric(QStringLiteral("recall"), 0.5, true, 0.85, true, 0),
                     metric(QStringLiteral("elapsed_ms"), 120.0, false, 0.0, false, -1)});
    in.hasGt = true;
    const EvalVerdictResult r = evalVerdict(in);
    EXPECT_EQ(r.result, QStringLiteral("fail"));
    EXPECT_TRUE(r.unknownReason.isEmpty());
    const QJsonObject th = r.rule.value(QStringLiteral("thresholds")).toObject();
    EXPECT_DOUBLE_EQ(th.value(QStringLiteral("precision")).toDouble(), 0.80);
    EXPECT_DOUBLE_EQ(th.value(QStringLiteral("recall")).toDouble(), 0.85);
    EXPECT_TRUE(th.contains(QStringLiteral("f1")) && th.value(QStringLiteral("f1")).isNull());
    EXPECT_EQ(r.indeterminateKeys, QStringList({QStringLiteral("f1")}));
    EXPECT_EQ(r.missingRequired, QStringList({QStringLiteral("f1")}));
    EXPECT_EQ(r.rule.value(QStringLiteral("source")).toString(), QStringLiteral("metrics_json"));
    EXPECT_TRUE(toList(r.rule.value(QStringLiteral("pass_flag_keys"))).isEmpty());
}

// ③ defect 无 GT（data.has_gt=false，只有 elapsed_ms）→ unknown + no_gt（不是 missing_metric）
TEST(EvalVerdict, DefectNoGtIsNoGtNotMissingMetric) {
    EvalVerdictInput in;
    in.acceptance = kDefect();
    in.metrics = mc({metric(QStringLiteral("elapsed_ms"), 88.0, false, 0.0, true, -1)});
    in.hasGt = false;
    const EvalVerdictResult r = evalVerdict(in);
    EXPECT_EQ(r.result, QStringLiteral("unknown"));
    EXPECT_EQ(r.unknownReason, QStringLiteral("no_gt"));
    EXPECT_EQ(r.missingRequired, QStringList({QStringLiteral("precision"), QStringLiteral("recall"),
                                              QStringLiteral("f1")}));
}

// ④ denoise 有 GT 无离群标签（只有 chamfer 12mm/50 → pass，无 outlier 键不被拖成 unknown）
TEST(EvalVerdict, DenoiseChamferOnlyPass) {
    EvalVerdictInput in;
    in.acceptance = kDenoise();
    in.metrics = mc({metric(QStringLiteral("chamfer"), 12.0, true, 50.0, false, 1),
                     metric(QStringLiteral("point_ratio"), 0.99, false, 0.0, true, -1)});
    in.hasGt = true;
    const EvalVerdictResult r = evalVerdict(in);
    EXPECT_EQ(r.result, QStringLiteral("pass"));
    EXPECT_TRUE(r.unknownReason.isEmpty());
    EXPECT_EQ(toList(r.rule.value(QStringLiteral("required"))), QStringList({QStringLiteral("chamfer")}));
}

// ⑤a register 无 GT 只有 rmse 1.2mm → 默认 5.0 判 pass
TEST(EvalVerdict, RegisterDefaultThresholdPass) {
    EvalVerdictInput in;
    in.acceptance = kRegister();
    in.metrics = mc({metric(QStringLiteral("rmse"), 1.2, true, 5.0, false, 1)});
    in.hasGt = false;
    const EvalVerdictResult r = evalVerdict(in);
    EXPECT_EQ(r.result, QStringLiteral("pass"));
    EXPECT_DOUBLE_EQ(r.rule.value(QStringLiteral("thresholds")).toObject()
                         .value(QStringLiteral("rmse")).toDouble(), 5.0);
    EXPECT_EQ(r.rule.value(QStringLiteral("source")).toString(), QStringLiteral("metrics_json"));
}

// ⑤b preset 覆盖 rmse=0.5 → fail + source=override + overridden_keys=["rmse"]
TEST(EvalVerdict, RegisterOverrideFails) {
    EvalVerdictInput in;
    in.acceptance = kRegister();
    in.metrics = mc({metric(QStringLiteral("rmse"), 1.2, true, 5.0, false, 1)});
    in.hasGt = false;
    in.overrides.insert(QStringLiteral("rmse"), 0.5);
    const EvalVerdictResult r = evalVerdict(in);
    EXPECT_EQ(r.result, QStringLiteral("fail"));
    EXPECT_EQ(r.rule.value(QStringLiteral("source")).toString(), QStringLiteral("override"));
    EXPECT_DOUBLE_EQ(r.rule.value(QStringLiteral("thresholds")).toObject()
                         .value(QStringLiteral("rmse")).toDouble(), 0.5);
    EXPECT_EQ(toList(r.rule.value(QStringLiteral("overridden_keys"))), QStringList({QStringLiteral("rmse")}));
}

// ⑥ 无 acceptance → no_acceptance 优先于其它原因（measure.primitive-seg 走这条）
TEST(EvalVerdict, NoAcceptanceWins) {
    EvalVerdictInput in;
    in.acceptance = kMeasurePrim();
    in.metrics = mc({metric(QStringLiteral("planes"), std::numeric_limits<double>::quiet_NaN()),
                     metric(QStringLiteral("inlier_ratio"), 0.3, true, 0.5, true, 0)});
    const EvalVerdictResult r = evalVerdict(in);
    EXPECT_EQ(r.result, QStringLiteral("unknown"));
    EXPECT_EQ(r.unknownReason, QStringLiteral("no_acceptance"));
    EXPECT_TRUE(r.missingRequired.isEmpty());
    EXPECT_TRUE(r.indeterminateKeys.isEmpty());
    EXPECT_TRUE(r.rule.value(QStringLiteral("thresholds")).toObject().isEmpty());
}

// ⑦ precision 值为 NaN → unknown + non_finite（内存夹具直接注入 MetricsContainer）
TEST(EvalVerdict, NonFiniteValueUnknown) {
    EvalVerdictInput in;
    in.acceptance = kDefect();
    in.metrics = mc({metric(QStringLiteral("precision"), std::numeric_limits<double>::quiet_NaN(),
                            true, 0.80, true, -1),
                     metric(QStringLiteral("recall"), 0.9, true, 0.85, true, 1),
                     metric(QStringLiteral("f1"), 0.9, true, 0.80, true, 1)});
    in.hasGt = true;
    const EvalVerdictResult r = evalVerdict(in);
    EXPECT_EQ(r.result, QStringLiteral("unknown"));
    EXPECT_EQ(r.unknownReason, QStringLiteral("non_finite"));
    EXPECT_EQ(r.indeterminateKeys, QStringList({QStringLiteral("precision")}));
    EXPECT_TRUE(r.actual.value(QStringLiteral("precision")).isNull());
}

// ⑧ required 键无阈值且 pass 为 null → unknown + no_threshold，thresholds[key]=null
TEST(EvalVerdict, NoThresholdUnknown) {
    EvalVerdictInput in;
    in.acceptance = kDefect();
    in.metrics = mc({metric(QStringLiteral("precision"), 0.9, true, 0.80, true, 1),
                     metric(QStringLiteral("recall"), 0.9, true, 0.85, true, 1),
                     metric(QStringLiteral("f1"), 0.9, false, 0.0, true, -1)});
    in.hasGt = true;
    const EvalVerdictResult r = evalVerdict(in);
    EXPECT_EQ(r.result, QStringLiteral("unknown"));
    EXPECT_EQ(r.unknownReason, QStringLiteral("no_threshold"));
    const QJsonObject th = r.rule.value(QStringLiteral("thresholds")).toObject();
    EXPECT_TRUE(th.contains(QStringLiteral("f1")) && th.value(QStringLiteral("f1")).isNull());
    EXPECT_EQ(r.indeterminateKeys, QStringList({QStringLiteral("f1")}));
}

// ⑨ no_gt 按固定顺序先于 no_threshold：GT 家族无 GT 即 no_gt（不与缺键耦合）
TEST(EvalVerdict, NoGtBeatsNoThreshold) {
    EvalVerdictInput in;
    in.acceptance = kDefect();
    in.metrics = mc({metric(QStringLiteral("precision"), 0.9, false, 0.0, true, -1),
                     metric(QStringLiteral("recall"), 0.9, false, 0.0, true, -1),
                     metric(QStringLiteral("f1"), 0.9, false, 0.0, true, -1)});
    in.hasGt = false;
    const EvalVerdictResult r = evalVerdict(in);
    EXPECT_EQ(r.result, QStringLiteral("unknown"));
    EXPECT_EQ(r.unknownReason, QStringLiteral("no_gt"));
}
