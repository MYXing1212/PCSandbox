/** AlgoAnomaly3D.cpp — 3D 无监督异常检测：DL 逐点分数 + 留一局部平面残差基线。 */

#include "AlgoAnomaly3D.h"

#include "DefectAlgoCommon.h"
#include "../algo_common/AlgoInfer.h"
#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace pcdv::algo {
namespace {
constexpr int64_t kPatch = 1024;
}

PcdvStatus runAnomaly3DNet(const PcdvAlgoRequest* req, PcdvAlgoOutput& out, double threshold,
                           std::string* usedBackend, std::string* usedDevice) {
    std::string err;
    bool noModel = false;
    IInferenceBackend* be = loadSotaBackend(req, "defect.anomaly-3d", err, noModel,
                                            usedBackend, usedDevice);
    if (!be) return noModel ? PCDV_ERR_NO_MODEL : PCDV_ERR_BACKEND_UNAVAILABLE;

    const uint64_t n = req->input.count;
    if (n == 0) return PCDV_ERR_INVALID_ARG;
    if (!allocLabels(out, n) || !allocScalar(out, n) || !allocXyz(out, n))
        return PCDV_ERR_EXEC_FAILED;
    copyXyz(req, out);

    std::vector<float> inBuf(3 * static_cast<size_t>(kPatch));
    std::vector<float> scores(static_cast<size_t>(kPatch));
    const std::vector<int64_t> inShape{1, kPatch, 3};
    const std::vector<int64_t> outShape{1, kPatch, 1};
    const double thr = threshold > 0.0 ? threshold : 0.5;

    uint64_t done = 0;
    while (done < n) {
        if (cancelled(req)) return PCDV_ERR_ABORTED;
        const uint64_t take = n - done < static_cast<uint64_t>(kPatch)
                                  ? n - done
                                  : static_cast<uint64_t>(kPatch);
        for (int64_t i = 0; i < kPatch; ++i) {
            const uint64_t idx = done + static_cast<uint64_t>(i) % take;
            inBuf[3 * i + 0] = req->input.xyz[3 * idx + 0];
            inBuf[3 * i + 1] = req->input.xyz[3 * idx + 1];
            inBuf[3 * i + 2] = req->input.xyz[3 * idx + 2];
        }
        const PcdvStatus st = inferHostF32(be, inShape, inBuf.data(), outShape, scores.data());
        if (st != PCDV_OK) return st;
        for (uint64_t i = 0; i < take; ++i) {
            const float s = 1.0f / (1.0f + std::exp(-scores[static_cast<size_t>(i)]));  // sigmoid
            out.out_scalar[done + i] = s;
            out.out_labels[done + i] = (static_cast<double>(s) >= thr) ? 1 : 0;
        }
        done += take;
        reportProgress(req, static_cast<double>(done) / static_cast<double>(n), "anomaly3d-patch");
    }
    reportProgress(req, 1.0, "anomaly3d-done");
    return PCDV_OK;
}

PcdvStatus runAnomaly3D(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                        double contamination, double threshold, uint64_t chunkPoints) {
    const uint64_t n = req->input.count;
    if (n == 0) return PCDV_ERR_INVALID_ARG;
    std::vector<float> resid;
    const PcdvStatus st = computePlaneResidual(req->input.xyz, n, 12, chunkPoints, req,
                                               "anomaly3d", resid);
    if (st != PCDV_OK) return st;
    if (!allocLabels(out, n) || !allocScalar(out, n) || !allocXyz(out, n))
        return PCDV_ERR_EXEC_FAILED;
    copyXyz(req, out);

    if (threshold > 0.0) {
        const float thr = static_cast<float>(threshold);
        for (uint64_t i = 0; i < n; ++i) {
            out.out_scalar[i] = resid[static_cast<size_t>(i)];
            out.out_labels[i] = resid[static_cast<size_t>(i)] > thr ? 1 : 0;
        }
    } else {
        const double frac = std::min(std::max(contamination, 1e-4), 0.5);
        std::vector<float> sorted = resid;
        std::sort(sorted.begin(), sorted.end());
        const size_t pos = static_cast<size_t>(std::min<double>(
            static_cast<double>(n - 1), std::floor(static_cast<double>(n) * (1.0 - frac))));
        const float thr = sorted[pos];
        bool any = false;
        for (uint64_t i = 0; i < n; ++i) {
            out.out_scalar[i] = resid[static_cast<size_t>(i)];
            const bool bad = resid[static_cast<size_t>(i)] > thr;
            out.out_labels[i] = bad ? 1 : 0;
            any = any || bad;
        }
        if (!any) {  // 全同分退化：取残差最大点
            uint64_t mi = 0;
            for (uint64_t i = 1; i < n; ++i)
                if (resid[static_cast<size_t>(i)] > resid[static_cast<size_t>(mi)]) mi = i;
            out.out_labels[mi] = 1;
        }
    }
    reportProgress(req, 1.0, "anomaly3d-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
