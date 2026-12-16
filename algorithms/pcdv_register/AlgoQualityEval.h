#pragma once

/** AlgoQualityEval.h — 配准质量评估：ICP 对齐后按重叠率/内点 RMSE 计算置信质量分。 */

#include "../../algo_sdk/PcdvAlgoApi.h"

namespace pcdv::algo {

struct QualityInfo {
    double overlap = 0.0;       ///< 变换后源点落在目标阈值内的比例
    double inlierRmse = 0.0;    ///< 内点 RMS 距离
    double qualityScore = 0.0;  ///< overlap · exp(-rmse/inlierDist)，[0,1]
};

/** 执行 ICP 对齐并评估；out 点云/transform 与 ICP 一致。 */
PcdvStatus runQualityEval(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                          int maxIter, double tolerance, double inlierDist,
                          QualityInfo* info = nullptr);

}  // namespace pcdv::algo
