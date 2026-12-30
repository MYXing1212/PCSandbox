#include "EvalVerdict.h"

#include <QJsonArray>

#include <cmath>
#include <cstdint>

namespace pcdv {

namespace {

enum class KeyState : std::uint8_t { Missing, Pass, Fail, NoThreshold, NonFinite };

// 需要 GT 才有判定位的家族（PRD §7.3 表）；新增家族须同步改三处：
// 本表 + Manifest::allowedRequiredKeys/knownMetricKeys + PRD §7.3 家族表。
bool isGtFamily(const QString& family) {
    return family == QStringLiteral("defect") || family == QStringLiteral("denoise");
}

}  // namespace

QJsonObject EvalVerdictResult::toJson() const {
    QJsonObject o;
    o.insert(QStringLiteral("result"), result);
    o.insert(QStringLiteral("rule"), rule);
    o.insert(QStringLiteral("actual"), actual);
    o.insert(QStringLiteral("unknown_reason"), unknownReason);
    QJsonArray mr;
    for (const QString& k : missingRequired) mr.append(k);
    o.insert(QStringLiteral("missing_required"), mr);
    QJsonArray ik;
    for (const QString& k : indeterminateKeys) ik.append(k);
    o.insert(QStringLiteral("indeterminate_keys"), ik);
    return o;
}

EvalVerdictResult evalVerdict(const EvalVerdictInput& in) {
    EvalVerdictResult out;
    const QJsonObject acc = in.acceptance;
    const QString family = acc.value(QStringLiteral("family")).toString();
    const QString unknownPolicy =
        acc.value(QStringLiteral("unknown_policy")).toString(QStringLiteral("unknown"));
    QStringList required;
    for (const auto& v : acc.value(QStringLiteral("required")).toArray()) {
        const QString k = v.toString();
        if (!k.isEmpty()) required.append(k);
    }

    QJsonArray requiredArr;
    for (const QString& k : required) requiredArr.append(k);

    QJsonObject thresholds;
    QJsonArray passFlagArr;
    QJsonArray overriddenArr;
    QJsonObject actual;

    // 无验收规则：恒 no_acceptance（优先于其它原因），rule 仍完整落盘。
    if (required.isEmpty()) {
        out.result = QStringLiteral("unknown");
        out.unknownReason = QStringLiteral("no_acceptance");
        out.rule.insert(QStringLiteral("family"), family);
        out.rule.insert(QStringLiteral("required"), requiredArr);
        out.rule.insert(QStringLiteral("thresholds"), thresholds);
        out.rule.insert(QStringLiteral("pass_flag_keys"), passFlagArr);
        out.rule.insert(QStringLiteral("overridden_keys"), overriddenArr);
        out.rule.insert(QStringLiteral("source"), QStringLiteral("metrics_json"));
        out.rule.insert(QStringLiteral("unknown_policy"), unknownPolicy);
        out.actual = actual;
        return out;
    }

    QMap<QString, KeyState> states;
    bool anyMissing = false, anyNoThreshold = false, anyNonFinite = false, anyFail = false,
         anyPass = false;
    bool gtFamily = isGtFamily(family);

    for (const QString& key : required) {
        const std::string sk = key.toStdString();
        const Metric* m = in.metrics.find(sk);
        if (!m) {
            states.insert(key, KeyState::Missing);
            thresholds.insert(key, QJsonValue::Null);
            anyMissing = true;
            continue;
        }
        const bool finite = std::isfinite(m->value);
        if (finite) actual.insert(key, m->value);
        else actual.insert(key, QJsonValue::Null);

        const bool hasOverride = in.overrides.contains(key);
        const bool metricHasThreshold = m->hasThreshold && std::isfinite(m->threshold);
        double thr = 0.0;
        bool usedThreshold = false;
        if (hasOverride) {
            thr = in.overrides.value(key);
            usedThreshold = true;
            out.overriddenKeys.append(key);
            thresholds.insert(key, thr);
        } else if (metricHasThreshold) {
            thr = m->threshold;
            usedThreshold = true;
            thresholds.insert(key, thr);
        } else {
            thresholds.insert(key, QJsonValue::Null);
        }

        KeyState st = KeyState::NoThreshold;
        if (!finite) {
            st = KeyState::NonFinite;
        } else {
            const bool higher = m->higherIsBetter;
            if (hasOverride) {
                const bool ok = higher ? (m->value >= thr) : (m->value <= thr);
                st = ok ? KeyState::Pass : KeyState::Fail;
            } else if (m->passState >= 0) {
                st = m->passState == 1 ? KeyState::Pass : KeyState::Fail;
                if (!metricHasThreshold) passFlagArr.append(key);  // DLL 只给 pass 布尔、无阈值数值
            } else if (usedThreshold) {
                const bool ok = higher ? (m->value >= thr) : (m->value <= thr);
                st = ok ? KeyState::Pass : KeyState::Fail;
            } else {
                st = KeyState::NoThreshold;
            }
        }
        states.insert(key, st);
        switch (st) {
            case KeyState::Fail: anyFail = true; break;
            case KeyState::Pass: anyPass = true; break;
            case KeyState::NoThreshold: anyNoThreshold = true; break;
            case KeyState::NonFinite: anyNonFinite = true; break;
            case KeyState::Missing: break;
        }
    }

    for (const QString& k : out.overriddenKeys) overriddenArr.append(k);

    QString source = QStringLiteral("metrics_json");
    if (!out.overriddenKeys.isEmpty()) source = QStringLiteral("override");
    else if (!passFlagArr.isEmpty()) source = QStringLiteral("pass_flag");

    out.rule.insert(QStringLiteral("family"), family);
    out.rule.insert(QStringLiteral("required"), requiredArr);
    out.rule.insert(QStringLiteral("thresholds"), thresholds);
    out.rule.insert(QStringLiteral("pass_flag_keys"), passFlagArr);
    out.rule.insert(QStringLiteral("overridden_keys"), overriddenArr);
    out.rule.insert(QStringLiteral("source"), source);
    out.rule.insert(QStringLiteral("unknown_policy"), unknownPolicy);
    out.actual = actual;

    // missing_required / indeterminate_keys：默认空数组，有内容时填充。
    for (const QString& key : required) {
        const KeyState st = states.value(key, KeyState::Missing);
        if (st == KeyState::Missing) out.missingRequired.append(key);
        if (st == KeyState::Missing || st == KeyState::NoThreshold || st == KeyState::NonFinite)
            out.indeterminateKeys.append(key);
    }

    if (anyFail) {
        // 越界优先：即使另有键 indeterminate 也判 fail，unknown_reason 为空。
        out.result = QStringLiteral("fail");
        out.unknownReason.clear();
        return out;
    }
    if (!anyMissing && !anyNoThreshold && !anyNonFinite && anyPass) {
        out.result = QStringLiteral("pass");
        out.unknownReason.clear();
        out.missingRequired.clear();
        out.indeterminateKeys.clear();
        return out;
    }

    out.result = QStringLiteral("unknown");
    // 固定顺序：no_gt → missing_metric → no_threshold → non_finite（no_acceptance 已在前面返回）。
    // GT 家族无 GT 即 no_gt（按 PRD「首个命中」严格口径，不与 anyMissing 耦合）。
    // 兜底先置 missing_metric（进入 unknown 必有不定键），各分支按优先级覆盖，避免重复分支体。
    out.unknownReason = QStringLiteral("missing_metric");
    if (!in.hasGt && gtFamily) out.unknownReason = QStringLiteral("no_gt");
    else if (!anyMissing && anyNoThreshold) out.unknownReason = QStringLiteral("no_threshold");
    else if (!anyMissing && !anyNoThreshold && anyNonFinite)
        out.unknownReason = QStringLiteral("non_finite");
    return out;
}

}  // namespace pcdv
