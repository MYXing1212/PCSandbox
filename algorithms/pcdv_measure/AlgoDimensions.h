#pragma once

/** AlgoDimensions.h — 尺寸测量：PCA 主轴定向包围盒 + AABB + 厚度/平面度（经典基线）。 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <cstdint>

namespace pcdv::algo {

struct DimensionInfo {
    double extent[3] = {0.0, 0.0, 0.0};  ///< PCA 主轴定向包围盒三边（降序）
    double aabb[3] = {0.0, 0.0, 0.0};    ///< 世界坐标轴对齐包围盒 X/Y/Z 尺寸
    double thickness = 0.0;              ///< 最小主轴方向厚度（降序 extent[2]）
    double flatness = 0.0;               ///< 协方差最小特征值占比 λmin/Σλ
};

/** 输出 out_xyz 拷贝输入 + out_scalar（点到主轴中面的距离）；info 回写尺寸。 */
PcdvStatus runDimensions(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                         uint64_t chunkPoints, DimensionInfo* info = nullptr);

}  // namespace pcdv::algo
