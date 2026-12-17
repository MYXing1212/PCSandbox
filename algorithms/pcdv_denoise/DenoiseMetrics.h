#pragma once

/**
 * DenoiseMetrics.h — 去噪指标（Spec §2 F5 + UX-02 GT 统一通道）：
 *   - 有 GT（secondary）时算 Chamfer 与 P2P MSE；
 *   - GT 实体若带标签（gtLabels[i]>0 表示输入第 i 点为离群/噪声，长度==输入点数）：
 *     GT 清洗点 = 标签为 0 的点子集，并对比输入/输出算离群点 Precision/Recall/F1；
 *   - 无 GT 时只报点数变化（pass:null）。单位 mm（§11.4）。
 */

#include "../algo_common/AlgoOutput.h"

#include <cstdint>

namespace pcdv::algo {

struct DenoiseMetricSet {
    std::vector<MetricEntry> entries;
    bool hasGt = false;
    bool hasOutlierGt = false;
};

/**
 * 计算去噪指标。out_xyz/out_count=结果；gt=secondary（可空）。
 * in_xyz/inCount = 输入点云（可空）；gtLabels = GT 实体逐点标签（可空，>0=离群/噪声）。
 * 当 gtLabels 非空、in_xyz 非空且 gtCount == inCount 时启用离群点 P/R/F1 评估。
 */
DenoiseMetricSet computeDenoiseMetrics(const float* outXyz, uint64_t outCount,
                                       const float* gtXyz, uint64_t gtCount,
                                       uint64_t pointsIn,
                                       const float* inXyz = nullptr, uint64_t inCount = 0,
                                       const uint8_t* gtLabels = nullptr);

}  // namespace pcdv::algo
