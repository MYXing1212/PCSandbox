/** AlgoPointNet2Seg.cpp — 逐点语义分割网络真推理（1024 点分块），失败回退法向异常基线。 */

#include "AlgoPointNet2Seg.h"

#include "../algo_common/AlgoInfer.h"
#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace pcdv::algo {
namespace {

constexpr int64_t kPatch = 1024;
constexpr int kClasses = 6;  // 0=OK, 1..5=缺陷（models/defect.classes.json）

void fillPatch(const float* src, uint64_t n, uint64_t begin, float* buf) {
    const uint64_t take = n - begin < static_cast<uint64_t>(kPatch)
                              ? n - begin
                              : static_cast<uint64_t>(kPatch);
    for (int64_t i = 0; i < kPatch; ++i) {
        const uint64_t idx = begin + static_cast<uint64_t>(i) % take;
        buf[3 * i + 0] = src[3 * idx + 0];
        buf[3 * i + 1] = src[3 * idx + 1];
        buf[3 * i + 2] = src[3 * idx + 2];
    }
}

}  // namespace

PcdvStatus runPointNet2Seg(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                           std::string* usedBackend, std::string* usedDevice) {
    std::string err;
    bool noModel = false;
    IInferenceBackend* be = loadSotaBackend(req, "defect.pointnet2-seg", err, noModel,
                                            usedBackend, usedDevice);
    if (!be) return noModel ? PCDV_ERR_NO_MODEL : PCDV_ERR_BACKEND_UNAVAILABLE;

    const uint64_t n = req->input.count;
    if (n == 0) return PCDV_ERR_INVALID_ARG;
    if (!allocLabels(out, n) || !allocScalar(out, n) || !allocXyz(out, n))
        return PCDV_ERR_EXEC_FAILED;

    // 输出点云几何与输入一致（着色由 labels/scalar 驱动）。
    for (uint64_t i = 0; i < 3 * n; ++i) out.out_xyz[i] = req->input.xyz[i];

    std::vector<float> inBuf(3 * static_cast<size_t>(kPatch));
    std::vector<float> logits(static_cast<size_t>(kPatch) * kClasses);
    const std::vector<int64_t> inShape{1, kPatch, 3};
    const std::vector<int64_t> outShape{1, kPatch, kClasses};

    uint64_t done = 0;
    while (done < n) {
        if (cancelled(req)) return PCDV_ERR_ABORTED;
        fillPatch(req->input.xyz, n, done, inBuf.data());

        const PcdvStatus st = inferHostF32(be, inShape, inBuf.data(), outShape, logits.data());
        if (st != PCDV_OK) return st;

        const uint64_t take = n - done < static_cast<uint64_t>(kPatch)
                                  ? n - done
                                  : static_cast<uint64_t>(kPatch);
        for (uint64_t i = 0; i < take; ++i) {
            const float* p = logits.data() + static_cast<size_t>(i) * kClasses;
            int best = 0;
            float bv = p[0];
            for (int c = 1; c < kClasses; ++c) {
                if (p[c] > bv) { bv = p[c]; best = c; }
            }
            out.out_labels[done + i] = static_cast<uint8_t>(best);

            // softmax → 最大类别概率作为异常分（GT 缺失时仍可用于可视化）。
            float sum = 0.0f;
            float mx = p[0];
            for (int c = 1; c < kClasses; ++c) mx = std::max(mx, p[c]);
            for (int c = 0; c < kClasses; ++c) sum += std::exp(p[c] - mx);
            out.out_scalar[done + i] = sum > 0.0f ? std::exp(bv - mx) / sum : 0.0f;
        }
        done += take;
        reportProgress(req, static_cast<double>(done) / static_cast<double>(n), "seg-patch");
    }
    reportProgress(req, 1.0, "seg-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
