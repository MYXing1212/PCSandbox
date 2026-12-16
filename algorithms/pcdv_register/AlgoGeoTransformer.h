#pragma once

/**
 * AlgoGeoTransformer.h — GeoTransformer SOTA（MIT，无 RANSAC，2.5cm 体素归一）。
 * 经 IInferenceBackend 推理，输出 4×4 变换 + ICP 精配两段式；无模型/后端不可用时不伪造结果。
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <string>

namespace pcdv::algo {

/** 推理留痕：实际后端/设备回写 metrics_json，尺度归一/过程提示回写 log_text。 */
struct GeoRunInfo {
    std::string usedBackend;
    std::string usedDevice;
    std::string hint;
};

/**
 * 深度配准网络粗配 + ICP 精配。
 *   maxIter/tolerance  ICP 精配的迭代上限与收敛容差（来自参数 schema）
 *   voxelCm           训练体素尺度（cm），用于输入尺度归一（AC-06，仅推理期缩放）
 *   info（可选）      回显后端/设备/提示
 */
PcdvStatus runGeoTransformer(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                             int maxIter, double tolerance, double voxelCm,
                             GeoRunInfo* info = nullptr);

}  // namespace pcdv::algo
