#pragma once

/** AlgoUpsample.h — PU-Net 风格点云上采样/补全（DL 推理）+ 几何细分上采样回退。 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <string>

namespace pcdv::algo {

/** 上采样网络推理；无模型/后端返回 NO_MODEL/BACKEND_UNAVAILABLE。 */
PcdvStatus runUpsampleNet(const PcdvAlgoRequest* req, PcdvAlgoOutput& out, int factor,
                          std::string* usedBackend = nullptr,
                          std::string* usedDevice = nullptr);

/** 几何细分上采样：沿局部邻域方向插值生成 (factor-1)·N 个补充点（保留原始点）。 */
PcdvStatus runUpsample(const PcdvAlgoRequest* req, PcdvAlgoOutput& out, int factor,
                       int knn, double smoothing, uint64_t chunkPoints);

}  // namespace pcdv::algo
