/** AlgoQualityEval.cpp — 配准质量评估（重叠率 + 内点 RMSE → 置信质量分）。 */

#include "AlgoQualityEval.h"

#include "../algo_common/AlgoValidate.h"
#include "../../common/KdTree.h"
#include "AlgoIcp.h"

#include <Eigen/Core>

#include <cmath>
#include <vector>

namespace pcdv::algo {

PcdvStatus runQualityEval(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                          int maxIter, double tolerance, double inlierDist,
                          QualityInfo* info) {
    if (!req->secondary.xyz || req->secondary.count == 0) return PCDV_ERR_INVALID_ARG;
    const PcdvStatus st = runIcp(req, out, maxIter, tolerance);
    if (st != PCDV_OK) return st;

    const double thr = inlierDist > 1e-6 ? inlierDist : 1e-6;
    std::vector<Eigen::Vector3f> tgt;
    tgt.reserve(static_cast<size_t>(req->secondary.count));
    for (uint64_t i = 0; i < req->secondary.count; ++i)
        tgt.emplace_back(req->secondary.xyz[3 * i], req->secondary.xyz[3 * i + 1],
                         req->secondary.xyz[3 * i + 2]);
    KdTree tree;
    tree.build(&tgt);

    const uint64_t n = out.out_count;
    uint64_t inliers = 0;
    double sumSq = 0.0;
    for (uint64_t i = 0; i < n; ++i) {
        if ((i & 0x3FFFu) == 0 && cancelled(req)) return PCDV_ERR_ABORTED;
        const Eigen::Vector3f p(out.out_xyz[3 * i], out.out_xyz[3 * i + 1], out.out_xyz[3 * i + 2]);
        const int j = tree.nearest(p);
        if (j < 0) continue;
        const double d = std::sqrt(static_cast<double>(tree.nearestDistance2(p)));
        if (d <= thr) {
            ++inliers;
            sumSq += d * d;
        }
    }
    QualityInfo q;
    if (n > 0) q.overlap = static_cast<double>(inliers) / static_cast<double>(n);
    if (inliers > 0) {
        q.inlierRmse = std::sqrt(sumSq / static_cast<double>(inliers));
        q.qualityScore = q.overlap * std::exp(-q.inlierRmse / thr);
    }
    if (info) *info = q;
    reportProgress(req, 1.0, "quality-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
