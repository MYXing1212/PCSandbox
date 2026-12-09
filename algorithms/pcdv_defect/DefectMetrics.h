#pragma once

/**
 * DefectMetrics.h — 缺陷指标（Spec §2 F7）：每类召回/误检 + GT 附 AUROC。
 * out_labels=预测类别（0=OK，1..K=缺陷类）；GT labels 在 secondary.labels。
 * 无 GT 时只报预测分布（pass:null）；有 GT 时算混淆矩阵派生指标 + AUROC（逐点分数 out_scalar）。
 */

#include "../algo_common/AlgoOutput.h"

#include <cstdint>

namespace pcdv::algo {

struct DefectMetricSet {
    std::vector<MetricEntry> entries;
    bool hasGt = false;
};

/** 计算缺陷指标。scores=out_scalar（AUROC 用，可空）；gt=secondary.labels（可空）。 */
DefectMetricSet computeDefectMetrics(const uint8_t* pred, const uint8_t* gt,
                                     const float* scores, uint64_t n, int numClasses);

}  // namespace pcdv::algo
