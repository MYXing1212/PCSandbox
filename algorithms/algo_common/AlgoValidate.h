#pragma once

/**
 * AlgoValidate.h — 三 DLL 共享的请求校验（ABI 握手 / 指针 / cancel_flag）。
 * 集中校验避免三处漂移；ABI 不符返回 INVALID_ARG 且不访问其余指针（ALGO_SDK §4）。
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

namespace pcdv::algo {

/** ABI 版本 + 必要指针校验；失败返回非 OK，out 保持全 NULL。 */
PcdvStatus validateRequest(const PcdvAlgoRequest* req, PcdvAlgoOutput* out);

/** cancel_flag 轮询（分块/层边界调用）；置 1 返回 true。 */
bool cancelled(const PcdvAlgoRequest* req);

/** 进度回调（分块边界）；ratio ∈ [0,1]。 */
void reportProgress(const PcdvAlgoRequest* req, double ratio, const char* stage);

/** 算法 id 是否属于给定 provider（denoise/register/defect）。 */
bool algoIdMatches(const char* algoId, const char* kind);

}  // namespace pcdv::algo
