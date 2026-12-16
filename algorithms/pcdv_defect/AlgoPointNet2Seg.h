#pragma once

/**
 * AlgoPointNet2Seg.h — PointNet++ 语义分割 SOTA（自有实现，有监督逐点分类）。
 * 经 IInferenceBackend 推理；无模型/后端不可用时不伪造结果。
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <string>

namespace pcdv::algo {

/** 逐点语义分割；usedBackend/usedDevice 回显实际推理后端与设备。 */
PcdvStatus runPointNet2Seg(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                           std::string* usedBackend = nullptr, std::string* usedDevice = nullptr);

}  // namespace pcdv::algo
