#pragma once

/**
 * AlgoIcp.h — ICP 精配经典基线（point-to-point，P0-R-03）。
 * 纯 CPU：KdTree 最近点对应 → SVD 求刚体变换 → 迭代；输出 4x4 行主序 T。
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

namespace pcdv::algo {

/** 执行 ICP；写 out->transform（目标=source×T），out 点云为变换后 source。 */
PcdvStatus runIcp(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                  int maxIter, double tolerance);

/** 从给定初值 T0（4x4 行主序）开始 ICP 精配；用于深度配准网络粗配后的 refine。 */
PcdvStatus runIcpFrom(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                      int maxIter, double tolerance, const float* T0);

}  // namespace pcdv::algo
