#pragma once

/**
 * DefectMetrics.h — 缺陷指标（Spec §2 F7 + UX-01/UX-02 GT 统一口径）：
 *   - 每类召回/误检（仅对 GT 中实际存在的类别输出）；
 *   - 缺陷二值口径（pred>0 / gt>0）：precision / recall / f1 / iou —— 与类别号映射无关；
 *   - 实例级 IoU（GT 缺陷连通簇 vs 预测缺陷连通簇贪心匹配）与实例召回；
 *   - AUROC（GT 附，逐点分数 out_scalar）。
 * out_labels=预测类别（0=OK，1..K=缺陷类）；GT labels 在 secondary.labels（长度须等于点数）。
 * 无 GT 时只返回空指标（pass:null 由调用方补 elapsed 等）。
 */

#include "../algo_common/AlgoOutput.h"

#include <cstdint>

namespace pcdv::algo {

struct DefectMetricSet {
    std::vector<MetricEntry> entries;
    bool hasGt = false;
};

/**
 * 计算缺陷指标。scores=out_scalar（AUROC 用，可空）；gt=secondary.labels（可空）。
 * gtCount = GT 点数：0 表示调用方未提供长度（按 n 处理）；非 0 且 != n 时视为无 GT。
 * predXyz / gtXyz = 预测 / GT 点坐标（3n float，可空）：提供时输出实例级 IoU 指标。
 */
DefectMetricSet computeDefectMetrics(const uint8_t* pred, const uint8_t* gt,
                                     const float* scores, uint64_t n, int numClasses,
                                     uint64_t gtCount = 0,
                                     const float* predXyz = nullptr,
                                     const float* gtXyz = nullptr);

}  // namespace pcdv::algo
