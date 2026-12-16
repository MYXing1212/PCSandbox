#pragma once

/** AlgoScoreDenoise.h — ScoreDenoise 学习型去噪 + ROR（半径离群剔除）回退基线。 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <string>

namespace pcdv::algo {

/** ScoreDenoise ONNX 推理（1024 点 patch）；无模型/后端返回 NO_MODEL/BACKEND_UNAVAILABLE。 */
PcdvStatus runScoreDenoise(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                           std::string* usedBackend = nullptr,
                           std::string* usedDevice = nullptr);

/** ROR 基线：剔除 k 近邻距离超过 μ + radiusMul·σ 的点。 */
PcdvStatus runRor(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                  int knn, double radiusMul, uint64_t chunkPoints);

}  // namespace pcdv::algo
