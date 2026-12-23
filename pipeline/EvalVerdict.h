#pragma once

/**
 * EvalVerdict.h — 运行判定（PRD v1.3 §7.3，与架构回执 B1/B2 逐条对应）。
 *
 * 输入：manifest 的 acceptance 规则（只放规则不放阈值）、DLL metrics_json 解析出的
 * MetricsContainer、preset 阈值覆盖（acceptance_overrides）、是否绑定 GT。
 * 判定消费 MetricsContainer::pass(key)（True/False/Unknown），同时识别只给 pass 布尔
 * 无 threshold 数值的判定位（measure.dimensions 的 aabb_*_dev）。
 *
 * 结果优先级：任一 required 键越界 → fail（不被其它 indeterminate 键盖成 unknown）；
 *             全部 required 通过 → pass；否则 unknown。
 * unknown_reason 首个命中，固定顺序：
 *   no_acceptance → no_gt → missing_metric → no_threshold → non_finite
 *
 * 快照字段：
 *   verdict = {result, rule{family, required[], thresholds{key:number|null},
 *                           pass_flag_keys[], overridden_keys[], source, unknown_policy},
 *              actual{}, unknown_reason, missing_required[], indeterminate_keys[]}
 */

#include "../common/MetricsContainer.h"

#include <QJsonObject>
#include <QMap>
#include <QString>
#include <QStringList>

namespace pcdv {

struct EvalVerdictInput {
    QJsonObject acceptance;              // {family, required[], pass_flag_keys[], unknown_policy}
    MetricsContainer metrics;            // 由 metrics_json 解析（或测试内存构造）
    QMap<QString, double> overrides;     // preset.acceptance_overrides：key → 覆盖阈值
    bool hasGt = true;                   // 是否绑定 GT（defect/denoise 决定 no_gt）
};

struct EvalVerdictResult {
    QString result;                      // pass | fail | unknown
    QJsonObject rule;
    QJsonObject actual;
    QString unknownReason;               // 空 = 非 unknown；否则枚举值
    QStringList missingRequired;
    QStringList indeterminateKeys;
    QStringList overriddenKeys;

    QJsonObject toJson() const;
};

/** 纯函数判定：不写盘、不埋点（埋点由 RunStore 落盘时统一发）。 */
EvalVerdictResult evalVerdict(const EvalVerdictInput& in);

}  // namespace pcdv
