/** AlgoScoreDenoise.cpp — ScoreDenoise patch 推理 + ROR 半径离群回退。 */

#include "AlgoScoreDenoise.h"

#include "../algo_common/AlgoInfer.h"
#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../../common/KdTree.h"

#include <Eigen/Core>

#include <cmath>
#include <string>
#include <vector>

namespace pcdv::algo {
namespace {

constexpr int64_t kPatch = 1024;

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

PcdvStatus runScoreDenoise(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                           std::string* usedBackend, std::string* usedDevice) {
    std::string err;
    bool noModel = false;
    IInferenceBackend* be = loadSotaBackend(req, "denoise.score-denoise", err, noModel,
                                            usedBackend, usedDevice);
    if (!be) return noModel ? PCDV_ERR_NO_MODEL : PCDV_ERR_BACKEND_UNAVAILABLE;

    const uint64_t n = req->input.count;
    if (n < static_cast<uint64_t>(kPatch)) return PCDV_ERR_INVALID_ARG;
    if (!allocXyz(out, n)) return PCDV_ERR_EXEC_FAILED;

    std::vector<float> inBuf(3 * static_cast<size_t>(kPatch));
    std::vector<float> outBuf(3 * static_cast<size_t>(kPatch));
    const std::vector<int64_t> shape{1, kPatch, 3};
    uint64_t done = 0;
    while (done < n) {
        if (cancelled(req)) return PCDV_ERR_ABORTED;
        fillPatch(req->input.xyz, n, done, inBuf.data());
        const PcdvStatus st = inferHostF32(be, shape, inBuf.data(), shape, outBuf.data());
        if (st != PCDV_OK) return st;
        const uint64_t take = n - done < static_cast<uint64_t>(kPatch)
                                  ? n - done
                                  : static_cast<uint64_t>(kPatch);
        for (uint64_t i = 0; i < take; ++i) {
            out.out_xyz[3 * (done + i) + 0] = outBuf[3 * i + 0];
            out.out_xyz[3 * (done + i) + 1] = outBuf[3 * i + 1];
            out.out_xyz[3 * (done + i) + 2] = outBuf[3 * i + 2];
        }
        done += take;
        reportProgress(req, static_cast<double>(done) / static_cast<double>(n), "score-patch");
    }
    reportProgress(req, 1.0, "score-done");
    return PCDV_OK;
}

PcdvStatus runRor(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                  int knn, double radiusMul, uint64_t chunkPoints) {
    const uint64_t n = req->input.count;
    if (n == 0) return PCDV_ERR_INVALID_ARG;
    const int k = knn < 2 ? 2 : knn;
    std::vector<Eigen::Vector3f> pts;
    pts.reserve(static_cast<size_t>(n));
    for (uint64_t i = 0; i < n; ++i)
        pts.emplace_back(req->input.xyz[3 * i], req->input.xyz[3 * i + 1], req->input.xyz[3 * i + 2]);
    KdTree tree;
    tree.build(&pts);

    std::vector<float> kthDist(static_cast<size_t>(n), 0.0f);
    std::vector<int> idx;
    std::vector<float> d2;
    for (uint64_t i = 0; i < n; ++i) {
        if ((i % chunkPoints) == 0) {
            if (cancelled(req)) return PCDV_ERR_ABORTED;
            reportProgress(req, static_cast<double>(i) / static_cast<double>(n), "ror-knn");
        }
        tree.knn(pts[static_cast<size_t>(i)], k, idx, d2);
        // 第 k 个邻居（含自身时取最后一个非自身距离）作为局部密度半径
        float d = 0.0f;
        for (size_t j = 0; j < idx.size(); ++j) {
            if (idx[j] == static_cast<int>(i)) continue;
            d = std::sqrt(d2[j]);
        }
        kthDist[static_cast<size_t>(i)] = d;
    }
    double mean = 0.0;
    for (float d : kthDist) mean += d;
    mean /= static_cast<double>(n);
    double var = 0.0;
    for (float d : kthDist) var += (d - mean) * (d - mean);
    var /= static_cast<double>(n);
    const double thresh = mean + radiusMul * std::sqrt(var);

    uint64_t kept = 0;
    for (uint64_t i = 0; i < n; ++i) if (kthDist[static_cast<size_t>(i)] <= thresh + 1e-9) ++kept;
    if (kept == 0) kept = n;  // 退化保护：极端分布下不返回空
    if (!allocXyz(out, kept)) return PCDV_ERR_EXEC_FAILED;
    uint64_t w = 0;
    for (uint64_t i = 0; i < n && w < kept; ++i) {
        if (kept < n && kthDist[static_cast<size_t>(i)] > thresh + 1e-9) continue;
        out.out_xyz[3 * w + 0] = req->input.xyz[3 * i + 0];
        out.out_xyz[3 * w + 1] = req->input.xyz[3 * i + 1];
        out.out_xyz[3 * w + 2] = req->input.xyz[3 * i + 2];
        ++w;
    }
    reportProgress(req, 1.0, "ror-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
