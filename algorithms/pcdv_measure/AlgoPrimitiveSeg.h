#pragma once

/** AlgoPrimitiveSeg.h — 几何基元分割（RANSAC 平面 + 法向引导圆柱/圆孔 + 最小二乘球拟合，经典基线）。 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <cstdint>
#include <vector>

namespace pcdv::algo {

struct PrimitiveInfo {
    int planes = 0;            ///< 识别出的平面数（label 1..planes）
    int spheres = 0;           ///< 识别出的球面数（0/1，label = planes+1，若有）
    int cylinders = 0;         ///< 识别出的圆柱面数（label 依次位于球面之后）
    int holes = 0;             ///< 其中判为孔/内孔特征的圆柱数（法向朝轴、周向包围）
    std::vector<double> cylinderRadii;  ///< 各圆柱半径 mm
    std::vector<double> holeRadii;      ///< 各孔特征半径 mm
    std::vector<int> cylinderInliers;   ///< 各圆柱内点数
    double inlierRatio = 0.0;  ///< 归属基元的点占全部点的比例
};

/**
 * 逐点基元标签（0=未归属，1..P=平面，P+1=球面，其后=圆柱面）；out_scalar 为点到所属基元的距离残差。
 * maxPlanes 夹紧 1..16；maxCylinders 夹紧 0..16（0=不做圆柱/圆孔）；distanceThreshold>0 绝对阈值。
 */
PcdvStatus runPrimitiveSeg(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                           int maxPlanes, double distanceThreshold, int minInliers,
                           int iterations, uint64_t chunkPoints,
                           PrimitiveInfo* info = nullptr, int maxCylinders = 0);

}  // namespace pcdv::algo
