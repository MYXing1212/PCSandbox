#pragma once

/**
 * DenoiseMetrics.h — 去噪指标（Spec §2 F5）：Chamfer / P2P MSE / 点数变化。
 * 有 GT（secondary）时算 Chamfer 与 P2P MSE；无 GT 时只报点数变化（pass:null）。
 * 单位 mm（§11.4）。
 */

#include "../algo_common/AlgoOutput.h"

#include <cstdint>

namespace pcdv::algo {

struct DenoiseMetricSet {
    std::vector<MetricEntry> entries;
    bool hasGt = false;
};

/** 计算去噪指标。out_xyz/out_count=结果；gt=secondary（可空）。 */
DenoiseMetricSet computeDenoiseMetrics(const float* outXyz, uint64_t outCount,
                                       const float* gtXyz, uint64_t gtCount,
                                       uint64_t pointsIn);

}  // namespace pcdv::algo
