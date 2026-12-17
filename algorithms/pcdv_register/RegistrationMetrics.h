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

/**
 * 判断 16 浮点（行主序）是否构成合法 SE(3) 齐次矩阵：
 * 有限、末行 ≈ [0,0,0,1]、旋转块 RᵀR ≈ I 且 det ≈ +1。
 * 用途：secondary.scalar 前 16 个浮点被约定为 GT 变换，但普通目标点云的
 * 激活标量场（intensity 等）也会落进 secondary.scalar —— 不做校验会把强度值
 * 当矩阵读，算出 rre=5497°/rte=533mm 这类荒谬指标。校验不通过就按"无 GT"处理。
 */
bool isRigidTransform4x4(const float* m);

/** 计算配准指标。T=result 4x4 行主序；Tgt=GT 变换（可空 16 浮点）；overlapDist 内点阈值 mm。 */
RegisterMetricSet computeRegisterMetrics(const float* srcXyz, uint64_t srcN,
                                         const float* tgtXyz, uint64_t tgtN,
                                         const float* T, const float* Tgt,
                                         double overlapDist);

}  // namespace pcdv::algo
