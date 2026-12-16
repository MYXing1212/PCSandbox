/** AlgoDmr.cpp — DMR-Denoise 经 ORT 真推理（1024 点 patch 分块），失败由 SOR 兜底。 */

#include "AlgoDmr.h"

#include "../algo_common/AlgoInfer.h"
#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"

#include <cmath>
#include <string>
#include <vector>

namespace pcdv::algo {
namespace {

constexpr int64_t kPatchPoints = 1024;  // DMR 官方训练 patch 大小（ONNX 图固化下采样数）

/** 从 patch 内取 min(n,1024) 个索引；不足 1024 时重复采样补齐。 */
void fillPatch(const float* src, uint64_t n, uint64_t begin, float* buf) {
    const uint64_t take = n - begin < static_cast<uint64_t>(kPatchPoints)
                              ? n - begin
                              : static_cast<uint64_t>(kPatchPoints);
    for (int64_t i = 0; i < kPatchPoints; ++i) {
        const uint64_t idx = begin + static_cast<uint64_t>(i) % take;  // 不足则循环重复
        buf[3 * i + 0] = src[3 * idx + 0];
        buf[3 * i + 1] = src[3 * idx + 1];
        buf[3 * i + 2] = src[3 * idx + 2];
    }
}

}  // namespace

PcdvStatus runDmr(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                  std::string* usedBackend, std::string* usedDevice) {
    std::string err;
    bool noModel = false;
    IInferenceBackend* be = loadSotaBackend(req, "denoise.dmrdenoise", err, noModel,
                                            usedBackend, usedDevice);
    if (!be) return noModel ? PCDV_ERR_NO_MODEL : PCDV_ERR_BACKEND_UNAVAILABLE;

    const uint64_t n = req->input.count;
    if (n < static_cast<uint64_t>(kPatchPoints)) return PCDV_ERR_INVALID_ARG;
    if (!allocXyz(out, n)) return PCDV_ERR_EXEC_FAILED;

    std::vector<float> inBuf(3 * static_cast<size_t>(kPatchPoints));
    std::vector<float> outBuf(3 * static_cast<size_t>(kPatchPoints));
    const std::vector<int64_t> shape{1, kPatchPoints, 3};

    uint64_t done = 0;
    while (done < n) {
        if (cancelled(req)) return PCDV_ERR_ABORTED;
        fillPatch(req->input.xyz, n, done, inBuf.data());

        const PcdvStatus st = inferHostF32(be, shape, inBuf.data(), shape, outBuf.data());
        if (st != PCDV_OK) return st;

        const uint64_t take = n - done < static_cast<uint64_t>(kPatchPoints)
                                  ? n - done
                                  : static_cast<uint64_t>(kPatchPoints);
        for (uint64_t i = 0; i < take; ++i) {
            out.out_xyz[3 * (done + i) + 0] = outBuf[3 * i + 0];
            out.out_xyz[3 * (done + i) + 1] = outBuf[3 * i + 1];
            out.out_xyz[3 * (done + i) + 2] = outBuf[3 * i + 2];
        }
        done += take;
        reportProgress(req, static_cast<double>(done) / static_cast<double>(n), "dmr-patch");
    }
    reportProgress(req, 1.0, "dmr-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
