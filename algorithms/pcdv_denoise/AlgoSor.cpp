/** AlgoSor.cpp — SOR：kNN 均值 + 全局 μ±kσ 阈值剔除，分块边界轮询 cancel。 */

#include "AlgoSor.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../../common/KdTree.h"

#include <Eigen/Core>

#include <algorithm>
#include <cmath>
#include <vector>

namespace pcdv::algo {

PcdvStatus runSor(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                  int knn, double stdMul, uint64_t chunkPoints) {
    const uint64_t n = req->input.count;
    std::vector<Eigen::Vector3f> pts;
    pts.reserve(static_cast<size_t>(n));
    for (uint64_t i = 0; i < n; ++i)
        pts.emplace_back(req->input.xyz[3 * i], req->input.xyz[3 * i + 1], req->input.xyz[3 * i + 2]);

    KdTree tree;
    tree.build(&pts);

    std::vector<float> avgDist(static_cast<size_t>(n), 0.0f);
    std::vector<int> idx, near;
    std::vector<float> d2;
    for (uint64_t i = 0; i < n; ++i) {
        if ((i % chunkPoints) == 0) {
            if (cancelled(req)) return PCDV_ERR_ABORTED;
            reportProgress(req, static_cast<double>(i) / static_cast<double>(n), "sor-knn");
        }
        tree.knn(pts[static_cast<size_t>(i)], knn + 1, idx, d2);
        double sum = 0.0;
        int cnt = 0;
        for (size_t k = 0; k < idx.size(); ++k) {
            if (idx[k] == static_cast<int>(i)) continue;  // 排除自身
            sum += std::sqrt(static_cast<double>(d2[k]));
            ++cnt;
        }
        avgDist[static_cast<size_t>(i)] = cnt > 0 ? static_cast<float>(sum / cnt) : 0.0f;
    }

    double mean = 0.0;
    for (float d : avgDist) mean += d;
    mean /= static_cast<double>(n);
    double var = 0.0;
    for (float d : avgDist) var += (d - mean) * (d - mean);
    var /= static_cast<double>(n);
    const double thresh = mean + stdMul * std::sqrt(var);

    uint64_t kept = 0;
    for (uint64_t i = 0; i < n; ++i) if (avgDist[static_cast<size_t>(i)] <= thresh) ++kept;
    if (!allocXyz(out, kept)) return PCDV_ERR_EXEC_FAILED;

    uint64_t w = 0;
    for (uint64_t i = 0; i < n; ++i) {
        if (avgDist[static_cast<size_t>(i)] > thresh) continue;
        out.out_xyz[3 * w + 0] = req->input.xyz[3 * i + 0];
        out.out_xyz[3 * w + 1] = req->input.xyz[3 * i + 1];
        out.out_xyz[3 * w + 2] = req->input.xyz[3 * i + 2];
        ++w;
    }
    reportProgress(req, 1.0, "sor-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
