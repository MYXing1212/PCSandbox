#pragma once

/**
 * AlgoSurfaceResidual.h — 曲面残差缺陷检测（经典基线，UX-06）：
 * 以 RANSAC 平面/圆柱/球为基元模型，用一致定向的局部法向确定基元外法向，
 * 取"外法向负残差（凹陷）"作为浅表缺陷判据，经法向一致性 + 连通簇生长区分凹坑/划痕。
 * 适用于有明确基元几何的机加工/钣金件；不依赖训练数据。
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <cstdint>

namespace pcdv::algo {

struct SurfaceResidualParams {
    double defectDepth = 0.15;         ///< 种子最小凹陷深度（mm）
    double captureRadius = 2.5;        ///< 点到基元的最大归属距离（mm）
    double normalAngleDeg = 50.0;      ///< 局部法线与基元外法向最大夹角（°）
    double distanceThreshold = 0.05;   ///< 基元 RANSAC 内点阈值（mm）
    int maxPlanes = 4;
    int maxCylinders = 4;
    int maxSpheres = 1;
    int minInliers = 60;
    int iterations = 120;
    int minClusterPoints = 4;
    uint64_t chunkPoints = 250000;
};

struct SurfaceResidualInfo {
    int planes = 0;
    int cylinders = 0;
    int spheres = 0;
    int clusters = 0;       ///< 保留的缺陷簇数
    int defectPoints = 0;   ///< 标为缺陷（label 1/2）的点数
};

/**
 * 输出：out_labels（0=OK，1=凹坑，2=划痕）、out_scalar=凹陷深度 mm（非缺陷=0）、out_xyz=输入拷贝。
 */
PcdvStatus runSurfaceResidual(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                              const SurfaceResidualParams& p,
                              SurfaceResidualInfo* info = nullptr);

}  // namespace pcdv::algo
