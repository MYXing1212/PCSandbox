#pragma once

/**
 * AlgoDmr.h — DMR-Denoise SOTA（MIT，EMD 自定义 CUDA 算子）。
 * 经 IInferenceBackend 四后端统一推理；无模型/无后端时不伪造结果，
 * 返回 NO_MODEL / BACKEND_UNAVAILABLE，由 Provider 层决定是否 SOR 兜底（Spec §11）。
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

namespace pcdv::algo {

/** DMR 推理；失败状态码由 Provider 走兜底链。 */
PcdvStatus runDmr(const PcdvAlgoRequest* req, PcdvAlgoOutput& out);

}  // namespace pcdv::algo
