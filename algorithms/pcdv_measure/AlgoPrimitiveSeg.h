#pragma once

/** AlgoPrimitiveSeg.h — 几何基元分割（RANSAC 平面 + 最小二乘球拟合，经典基线）。 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <cstdint>

namespace pcdv::algo {

struct PrimitiveInfo {
    int planes = 0;          ///< 识别出的平面数（label 1..planes）
    int spheres = 0;         ///< 识别出的球面数（0/1，label = planes+1）
    double inlierRatio = 0.0;///< 归属基元的点占全部点的比例
};

/**
 * 逐点基元标签（0=未归属，1..P=平面，P+1=球面）；out_scalar 为点到所属基元的距离残差。
 * maxPlanes 夹紧 1..8；distanceThreshold>0 绝对阈值。
 */
PcdvStatus runPrimitiveSeg(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                           int maxPlanes, double distanceThreshold, int minInliers,
                           int iterations, uint64_t chunkPoints,
                           PrimitiveInfo* info = nullptr);

}  // namespace pcdv::algo
