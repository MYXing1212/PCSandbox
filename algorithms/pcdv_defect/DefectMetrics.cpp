/** DefectMetrics.cpp — 每类 recall / false_positive 率 + AUROC（scores 二分类逐点分数）。 */

#include "DefectMetrics.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace pcdv::algo {

namespace {

/** AUROC：按 score 排序后梯形法求 ROC 曲线下面积（GT 二值 >=1 为正）。 */
double auroc(const float* scores, const uint8_t* gt, uint64_t n) {
    std::vector<std::pair<double, bool>> v;
    v.reserve(static_cast<size_t>(n));
    uint64_t pos = 0, neg = 0;
    for (uint64_t i = 0; i < n; ++i) {
        const bool p = gt[i] >= 1;
        v.emplace_back(scores[i], p);
        if (p) ++pos; else ++neg;
    }
    if (pos == 0 || neg == 0) return -1.0;  // 单一类别无法算 AUROC
    std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    double rankSum = 0.0;
    for (uint64_t i = 0; i < n; ++i) if (v[static_cast<size_t>(i)].second) rankSum += static_cast<double>(i + 1);
    // Mann-Whitney U 等价 AUROC
    return (rankSum - static_cast<double>(pos) * (static_cast<double>(pos) + 1) * 0.5) /
           (static_cast<double>(pos) * static_cast<double>(neg));
}

}  // namespace

DefectMetricSet computeDefectMetrics(const uint8_t* pred, const uint8_t* gt,
                                     const float* scores, uint64_t n, int numClasses) {
    DefectMetricSet set;
    set.hasGt = (pred && gt && n > 0);
    if (!set.hasGt) return set;

    for (int c = 1; c < numClasses; ++c) {  // 0 = OK，跳过
        uint64_t tp = 0, fp = 0, fn = 0;
        for (uint64_t i = 0; i < n; ++i) {
            const bool pg = gt[i] == c;
            const bool pp = pred[i] == c;
            if (pg && pp) ++tp;
            else if (!pg && pp) ++fp;
            else if (pg && !pp) ++fn;
        }
        MetricEntry recall;
        recall.key = "recall_c" + std::to_string(c);
        recall.value = (tp + fn) > 0 ? static_cast<double>(tp) / static_cast<double>(tp + fn) : 0.0;
        recall.unit = "ratio";
        recall.hasThreshold = true;
        recall.threshold = 0.85;  // PRD 默认，设置可改
        recall.higherIsBetter = true;
        recall.hasPass = true;
        recall.pass = recall.value >= recall.threshold;
        set.entries.push_back(recall);

        MetricEntry fpRate;
        fpRate.key = "false_positive_c" + std::to_string(c);
        fpRate.value = static_cast<double>(fp) / static_cast<double>(n);  // 误检率 = FP / 总点数
        fpRate.unit = "ratio";
        fpRate.hasThreshold = false;
        fpRate.higherIsBetter = false;
        set.entries.push_back(fpRate);
    }

    if (scores) {
        const double a = auroc(scores, gt, n);
        if (a >= 0.0) {
            MetricEntry auc;
            auc.key = "auc";
            auc.value = a;
            auc.unit = "ratio";
            auc.hasThreshold = false;  // GT 附 AUROC 为补充指标，报告值
            auc.higherIsBetter = true;
            set.entries.push_back(auc);
        }
    }
    return set;
}

}  // namespace pcdv::algo
