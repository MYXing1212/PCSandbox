/** AlgoPrimitiveSeg.cpp — 复用 algo_common::fitPrimitives（RANSAC 平面 + 圆柱/圆孔 + Kasa 球面）。 */

#include "AlgoPrimitiveSeg.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../algo_common/PrimitiveFit.h"

#include <Eigen/Core>

#include <algorithm>
#include <cstring>
#include <vector>

namespace pcdv::algo {

PcdvStatus runPrimitiveSeg(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                           int maxPlanes, double distanceThreshold, int minInliers,
                           int iterations, uint64_t chunkPoints, PrimitiveInfo* info,
                           int maxCylinders) {
    const uint64_t n = req->input.count;
    if (n == 0) return PCDV_ERR_INVALID_ARG;
    (void)chunkPoints;

    std::vector<Eigen::Vector3f> pts;
    pts.reserve(static_cast<size_t>(n));
    for (uint64_t i = 0; i < n; ++i)
        pts.emplace_back(req->input.xyz[3 * i], req->input.xyz[3 * i + 1], req->input.xyz[3 * i + 2]);

    PrimitiveFitOptions opts;
    opts.maxPlanes = std::max(1, std::min(maxPlanes, 16));
    opts.maxCylinders = std::max(0, std::min(maxCylinders, 16));
    opts.maxSpheres = 1;
    opts.distanceThreshold = distanceThreshold > 1e-5 ? distanceThreshold : 1e-5;
    opts.minInliers = std::max(3, minInliers);
    opts.iterations = std::max(1, std::min(iterations, 5000));

    bool aborted = false;
    const PrimitiveFitResult fit = fitPrimitives(
        pts, opts,
        [&](double fraction, const char* stage) {
            reportProgress(req, fraction, stage ? stage : "primitive");
        },
        [&]() {
            if (cancelled(req)) {
                aborted = true;
                return true;
            }
            return false;
        });
    if (aborted || cancelled(req)) return PCDV_ERR_ABORTED;

    if (!allocXyz(out, n) || !allocLabels(out, n) || !allocScalar(out, n))
        return PCDV_ERR_EXEC_FAILED;
    std::memcpy(out.out_xyz, req->input.xyz, sizeof(float) * static_cast<size_t>(3 * n));
    uint64_t assigned = 0;
    for (uint64_t i = 0; i < n; ++i) {
        out.out_labels[i] = fit.labels[static_cast<size_t>(i)];
        out.out_scalar[i] = fit.residual[static_cast<size_t>(i)];
        if (out.out_labels[i] != 0) ++assigned;
    }
    if (info) {
        info->planes = static_cast<int>(fit.planes.size());
        info->spheres = fit.hasSphere ? 1 : 0;
        info->cylinders = static_cast<int>(fit.cylinders.size());
        info->holes = 0;
        info->cylinderRadii.clear();
        info->holeRadii.clear();
        info->cylinderInliers.clear();
        for (const auto& cm : fit.cylinders) {
            info->cylinderRadii.push_back(static_cast<double>(cm.radius));
            info->cylinderInliers.push_back(cm.inliers);
            if (cm.hole) {
                ++info->holes;
                info->holeRadii.push_back(static_cast<double>(cm.radius));
            }
        }
        info->inlierRatio = static_cast<double>(assigned) / static_cast<double>(n);
    }
    reportProgress(req, 1.0, "primitive-seg-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
