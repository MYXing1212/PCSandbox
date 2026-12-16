/** AlgoUpsample.cpp — 学习型上采样 patch 推理 + 几何细分上采样回退。 */

#include "AlgoUpsample.h"

#include "../algo_common/AlgoInfer.h"
#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../../common/KdTree.h"

#include <Eigen/Core>

#include <algorithm>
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

PcdvStatus runUpsampleNet(const PcdvAlgoRequest* req, PcdvAlgoOutput& out, int factor,
                          std::string* usedBackend, std::string* usedDevice) {
    std::string err;
    bool noModel = false;
    IInferenceBackend* be = loadSotaBackend(req, "denoise.upsample", err, noModel,
                                            usedBackend, usedDevice);
    if (!be) return noModel ? PCDV_ERR_NO_MODEL : PCDV_ERR_BACKEND_UNAVAILABLE;

    const uint64_t n = req->input.count;
    if (n < static_cast<uint64_t>(kPatch)) return PCDV_ERR_INVALID_ARG;
    if (factor < 2 || factor > 8) return PCDV_ERR_INVALID_ARG;
    if (!allocXyz(out, n * static_cast<uint64_t>(factor))) return PCDV_ERR_EXEC_FAILED;

    std::vector<float> inBuf(3 * static_cast<size_t>(kPatch));
    std::vector<float> outBuf(3 * static_cast<size_t>(kPatch) * static_cast<size_t>(factor));
    const std::vector<int64_t> inShape{1, kPatch, 3};
    const std::vector<int64_t> outShape{1, kPatch * factor, 3};
    uint64_t done = 0;
    while (done < n) {
        if (cancelled(req)) return PCDV_ERR_ABORTED;
        fillPatch(req->input.xyz, n, done, inBuf.data());
        const PcdvStatus st = inferHostF32(be, inShape, inBuf.data(), outShape, outBuf.data());
        if (st != PCDV_OK) return st;
        const uint64_t take = std::min<uint64_t>(static_cast<uint64_t>(kPatch), n - done);
        for (uint64_t i = 0; i < take; ++i) {
            const uint64_t base = (done + i) * static_cast<uint64_t>(factor);
            for (int f = 0; f < factor; ++f) {
                const size_t src = (static_cast<size_t>(i) * static_cast<size_t>(factor) +
                                    static_cast<size_t>(f)) * 3;
                out.out_xyz[3 * (base + static_cast<uint64_t>(f)) + 0] = outBuf[src + 0];
                out.out_xyz[3 * (base + static_cast<uint64_t>(f)) + 1] = outBuf[src + 1];
                out.out_xyz[3 * (base + static_cast<uint64_t>(f)) + 2] = outBuf[src + 2];
            }
        }
        done += take;
        reportProgress(req, static_cast<double>(done) / static_cast<double>(n), "upsample-patch");
    }
    reportProgress(req, 1.0, "upsample-done");
    return PCDV_OK;
}

PcdvStatus runUpsample(const PcdvAlgoRequest* req, PcdvAlgoOutput& out, int factor,
                       int knn, double smoothing, uint64_t chunkPoints) {
    const uint64_t n = req->input.count;
    if (n == 0) return PCDV_ERR_INVALID_ARG;
    factor = std::max(2, std::min(factor, 8));
    const int k = std::max(2, std::min(knn + 1, 32));
    const double smooth = std::max(0.0, std::min(smoothing, 1.0));

    std::vector<Eigen::Vector3f> pts;
    pts.reserve(static_cast<size_t>(n));
    for (uint64_t i = 0; i < n; ++i)
        pts.emplace_back(req->input.xyz[3 * i], req->input.xyz[3 * i + 1], req->input.xyz[3 * i + 2]);
    KdTree tree;
    tree.build(&pts);

    const uint64_t total = n * static_cast<uint64_t>(factor);
    if (total > 20000000ull) return PCDV_ERR_INVALID_ARG;  // 防呆上限 20M
    if (!allocXyz(out, total)) return PCDV_ERR_EXEC_FAILED;

    std::vector<int> idx;
    std::vector<float> d2;
    for (uint64_t i = 0; i < n; ++i) {
        if ((i % chunkPoints) == 0) {
            if (cancelled(req)) return PCDV_ERR_ABORTED;
            reportProgress(req, static_cast<double>(i) / static_cast<double>(n), "upsample");
        }
        tree.knn(pts[static_cast<size_t>(i)], k, idx, d2);

        // 邻域质心：用于把插值方向往局部切平面平滑，避免沿法向拉出毛刺。
        Eigen::Vector3f centroid = Eigen::Vector3f::Zero();
        int nbCount = 0;
        for (int j : idx) {
            if (j == static_cast<int>(i)) continue;
            centroid += pts[static_cast<size_t>(j)];
            ++nbCount;
        }
        if (nbCount > 0) centroid /= static_cast<float>(nbCount);
        else centroid = pts[static_cast<size_t>(i)];

        const Eigen::Vector3f p = pts[static_cast<size_t>(i)];
        const uint64_t base = i * static_cast<uint64_t>(factor);
        out.out_xyz[3 * base + 0] = p.x();
        out.out_xyz[3 * base + 1] = p.y();
        out.out_xyz[3 * base + 2] = p.z();

        // 按距离升序取非自身邻居，轮流作为插值目标
        int used = 0;
        for (int j : idx) {
            if (j == static_cast<int>(i)) continue;
            if (used >= factor - 1) break;
            const Eigen::Vector3f nb = pts[static_cast<size_t>(j)];
            const Eigen::Vector3f aim = nb * static_cast<float>(1.0 - smooth) +
                                        centroid * static_cast<float>(smooth);
            const float alpha = static_cast<float>(used + 1) / static_cast<float>(factor);
            const Eigen::Vector3f q = p * (1.0f - alpha) + aim * alpha;
            const uint64_t o = base + static_cast<uint64_t>(used + 1);
            out.out_xyz[3 * o + 0] = q.x();
            out.out_xyz[3 * o + 1] = q.y();
            out.out_xyz[3 * o + 2] = q.z();
            ++used;
        }
        for (; used < factor - 1; ++used) {
            const uint64_t o = base + static_cast<uint64_t>(used + 1);
            out.out_xyz[3 * o + 0] = p.x();
            out.out_xyz[3 * o + 1] = p.y();
            out.out_xyz[3 * o + 2] = p.z();
        }
    }
    reportProgress(req, 1.0, "upsample-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
