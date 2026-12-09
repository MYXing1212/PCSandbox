#pragma once

/**
 * AlgoNormalAnomaly.h — 法向量异常检测基线（P0-B-03）。
 * 纯 CPU：局部平面法向估计，逐点法向与邻域一致性的偏差为异常分，阈值判缺陷。
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

namespace pcdv::algo {

/** 执行法向异常检测；写 out_labels（0=OK，1=缺陷）+ out_scalar（异常分）。 */
PcdvStatus runNormalAnomaly(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                            double threshold, uint64_t chunkPoints);

}  // namespace pcdv::algo
