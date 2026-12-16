#pragma once

/** AlgoMultimodalSeg.h — 多模态（点云 + 深度图）缺陷检测：DL 推理 + 深度融合/曲率回退基线。 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <string>

namespace pcdv::algo {

/** 多模态分割网络推理；无模型/后端返回 NO_MODEL/BACKEND_UNAVAILABLE。 */
PcdvStatus runMultimodalSegNet(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                               std::string* usedBackend = nullptr,
                               std::string* usedDevice = nullptr);

/**
 * 回退基线：局部 PCA 曲率分 + （若提供深度图）点云 XY→像素映射后的深度梯度异常。
 * note 回写实际使用的路径说明（是否融合深度图）。
 */
PcdvStatus runMultimodalSeg(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                            double threshold, uint64_t chunkPoints,
                            std::string* note = nullptr);

}  // namespace pcdv::algo
