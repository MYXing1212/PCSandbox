#pragma once

/**
 * DefectAlgoCommon.h — 缺陷 DLL 内部共享的逐点基线/分块推理辅助：
 *  - runPatchSegNet：1024 点 patch 语义分割网络推理（PointNet2/PTv3/多模态/文本提示共用）
 *  - computeCurvature：局部 PCA 曲率分（法向异常/文本提示/多模态回退）
 *  - computePlaneResidual：留一局部平面拟合残差（3D 异常/实例分割前景）
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <cstdint>
#include <string>
#include <vector>

namespace pcdv::algo {

/** 1024 点 patch 逐点分类推理：输出 out_xyz 拷贝输入 + out_labels + out_scalar(softmax 最大概率)。 */
PcdvStatus runPatchSegNet(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                          const char* algoId, int numClasses, const char* stageTag,
                          std::string* usedBackend = nullptr,
                          std::string* usedDevice = nullptr);

/** 逐点局部 PCA 曲率（λmin/Σλ）；分块轮询取消与进度。 */
PcdvStatus computeCurvature(const float* xyz, uint64_t n, int k, uint64_t chunkPoints,
                            const PcdvAlgoRequest* req, const char* stage,
                            std::vector<float>& curv);

/** 逐点留一局部平面残差（点到邻域拟合平面的距离）；分块轮询取消与进度。 */
PcdvStatus computePlaneResidual(const float* xyz, uint64_t n, int k, uint64_t chunkPoints,
                                const PcdvAlgoRequest* req, const char* stage,
                                std::vector<float>& resid);

/** 由参数串取字符串值（简单单层 JSON 解析；未找到返回 def）。 */
std::string paramString(const char* json, const char* key, const char* def);

/** 关键词 → 缺陷类别 id（0=OK，1=凹坑，2=划痕，3=气泡，4=异物，5=边缘缺损）。 */
int promptToClassId(const std::string& prompt);

/** 将点云 xyz 拷贝到 out（需已 allocXyz）。 */
void copyXyz(const PcdvAlgoRequest* req, PcdvAlgoOutput& out);

}  // namespace pcdv::algo
