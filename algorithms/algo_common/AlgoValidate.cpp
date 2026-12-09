/** AlgoValidate.cpp — DLL 请求校验共享实现。 */

#include "AlgoValidate.h"

#include <cstring>

namespace pcdv::algo {

PcdvStatus validateRequest(const PcdvAlgoRequest* req, PcdvAlgoOutput* out) {
    if (!req || !out) return PCDV_ERR_INVALID_ARG;
    // ABI 握手第一优先：不符立即返回，不访问其余指针（AC-03）
    if (req->abi_version != PCDV_ALGO_ABI_VERSION) return PCDV_ERR_INVALID_ARG;
    if (!req->algorithm_id || !req->params_json) return PCDV_ERR_INVALID_ARG;
    if (!req->input.xyz || req->input.count == 0) return PCDV_ERR_INVALID_ARG;
    return PCDV_OK;
}

bool cancelled(const PcdvAlgoRequest* req) {
    return req && req->ctx.cancel_flag && *(req->ctx.cancel_flag) != 0;
}

void reportProgress(const PcdvAlgoRequest* req, double ratio, const char* stage) {
    if (req && req->ctx.progress) req->ctx.progress(req->ctx.progress_user, ratio, stage);
}

bool algoIdMatches(const char* algoId, const char* kind) {
    if (!algoId) return false;
    return std::strncmp(algoId, kind, std::strlen(kind)) == 0 && algoId[std::strlen(kind)] == '.';
}

}  // namespace pcdv::algo
