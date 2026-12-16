#pragma once

/** AlgoInstanceSeg.h — 3D 实例分割（前景 + 半径邻域连通分量聚类，经典基线）。 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <cstdint>

namespace pcdv::algo {

/**
 * 逐点实例编号（1..K，0=背景）：前景取输入 labels>0（无 labels 时取局部平面残差高分位点），
 * 再按 KdTree 半径邻域做并查集连通分量，过滤小于 minPoints 的分量。radius<=0 时自动估计。
 */
PcdvStatus runInstanceSeg(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                          double radius, int minPoints, uint64_t chunkPoints,
                          int* instanceCount = nullptr);

}  // namespace pcdv::algo
