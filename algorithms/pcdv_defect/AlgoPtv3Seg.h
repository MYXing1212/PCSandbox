#pragma once

/** AlgoPtv3Seg.h — PointTransformer V3 风格逐点语义分割（DL 推理，回退法向异常基线）。 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <string>

namespace pcdv::algo {

/** 1024 点 patch 逐点 6 类语义分割推理；无模型/后端返回 NO_MODEL/BACKEND_UNAVAILABLE。 */
PcdvStatus runPtv3SegNet(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                         std::string* usedBackend = nullptr, std::string* usedDevice = nullptr);

}  // namespace pcdv::algo
