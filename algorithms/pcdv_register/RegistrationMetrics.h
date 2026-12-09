#pragma once

/**
 * RegistrationMetrics.h — 配准指标（Spec §2 F4）：RMSE / RRE / RTE / 重叠率。
 * 变换 4x4 行主序，语义 目标 = source × T（§11.4）。
 * RRE/RTE 仅在有 GT 变换（secondary 携带）时给出；否则 pass:null。
 */

#include "../algo_common/AlgoOutput.h"

#include <cstdint>

namespace pcdv::algo {

struct RegisterMetricSet {
    std::vector<MetricEntry> entries;
};

/** 计算配准指标。T=result 4x4 行主序；Tgt=GT 变换（可空 16 浮点）；overlapDist 内点阈值 mm。 */
RegisterMetricSet computeRegisterMetrics(const float* srcXyz, uint64_t srcN,
                                         const float* tgtXyz, uint64_t tgtN,
                                         const float* T, const float* Tgt,
                                         double overlapDist);

}  // namespace pcdv::algo
