#pragma once

/**
 * AlgoSor.h — 统计离群点移除（经典基线 P0-D-03）。
 * 纯 CPU（Open3D 原生算子语义）：对每点 k 邻域平均距 μ，剔除 μ > mean + k·std 的点。
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <cstdint>

namespace pcdv::algo {

/** 执行 SOR。out 缓冲由本函数分配；返回 PCDV_OK / ABORTED / EXEC_FAILED。 */
PcdvStatus runSor(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                  int knn, double stdMul, uint64_t chunkPoints);

}  // namespace pcdv::algo
