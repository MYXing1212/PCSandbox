#pragma once

/** AlgoTextPromptSeg.h — 文本提示点云分割（DL 推理 + 关键词映射/曲率基线回退）。 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <string>

namespace pcdv::algo {

/** 文本提示分割网络推理后按提示类别过滤输出；无模型/后端返回 NO_MODEL/BACKEND_UNAVAILABLE。 */
PcdvStatus runTextPromptSegNet(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                               const std::string& prompt,
                               std::string* usedBackend = nullptr,
                               std::string* usedDevice = nullptr);

/** 关键词 → 缺陷类别 → 曲率阈值分割回退基线；空提示返回 INVALID_ARG。 */
PcdvStatus runTextPromptSeg(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                            const std::string& prompt, double threshold,
                            uint64_t chunkPoints, std::string* note = nullptr);

}  // namespace pcdv::algo
