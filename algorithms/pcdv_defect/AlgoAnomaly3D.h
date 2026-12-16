#pragma once

/** AlgoAnomaly3D.h — 3D 无监督异常检测（DL 逐点异常分）+ 局部平面残差基线。 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <string>

namespace pcdv::algo {

/** 异常检测网络推理（1024 点 patch，输出逐点异常分）；无模型/后端返回 NO_MODEL/BACKEND_UNAVAILABLE。 */
PcdvStatus runAnomaly3DNet(const PcdvAlgoRequest* req, PcdvAlgoOutput& out, double threshold,
                           std::string* usedBackend = nullptr, std::string* usedDevice = nullptr);

/** 局部平面残差基线：threshold>0 用绝对阈值，否则按 contamination 分位数判异常。 */
PcdvStatus runAnomaly3D(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                        double contamination, double threshold, uint64_t chunkPoints);

}  // namespace pcdv::algo
