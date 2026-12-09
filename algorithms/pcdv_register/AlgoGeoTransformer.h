#pragma once

/**
 * AlgoGeoTransformer.h — GeoTransformer SOTA（MIT，无 RANSAC，2.5cm 体素归一）。
 * 经 IInferenceBackend 推理，输出 4×4 变换 + ICP 精配两段式；无模型/后端不可用时不伪造结果。
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

namespace pcdv::algo {

PcdvStatus runGeoTransformer(const PcdvAlgoRequest* req, PcdvAlgoOutput& out);

}  // namespace pcdv::algo
