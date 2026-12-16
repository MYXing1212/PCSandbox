/** AlgoDimensions.cpp — PCA 主轴定向包围盒尺寸、AABB、厚度与平面度。 */

#include "AlgoDimensions.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"

#include <Eigen/Core>
#include <Eigen/Eigenvalues>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace pcdv::algo {

PcdvStatus runDimensions(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                         uint64_t chunkPoints, DimensionInfo* info) {
    const uint64_t n = req->input.count;
    if (n == 0) return PCDV_ERR_INVALID_ARG;
    const uint64_t cp = chunkPoints > 0 ? chunkPoints : 250000;

    Eigen::Vector3d mean = Eigen::Vector3d::Zero();
    Eigen::Vector3d lo = Eigen::Vector3d::Constant(1e30);
    Eigen::Vector3d hi = Eigen::Vector3d::Constant(-1e30);
    for (uint64_t i = 0; i < n; ++i) {
        if ((i % cp) == 0) {
            if (cancelled(req)) return PCDV_ERR_ABORTED;
            reportProgress(req, static_cast<double>(i) / static_cast<double>(n) * 0.4, "dimensions");
        }
        const Eigen::Vector3d p(req->input.xyz[3 * i], req->input.xyz[3 * i + 1], req->input.xyz[3 * i + 2]);
        mean += p;
        lo = lo.cwiseMin(p);
        hi = hi.cwiseMax(p);
    }
    mean /= static_cast<double>(n);
    Eigen::Matrix3d cov = Eigen::Matrix3d::Zero();
    for (uint64_t i = 0; i < n; ++i) {
        const Eigen::Vector3d d = Eigen::Vector3d(req->input.xyz[3 * i], req->input.xyz[3 * i + 1],
                                                  req->input.xyz[3 * i + 2]) - mean;
        cov += d * d.transpose();
    }
    cov /= static_cast<double>(n);
    Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> es(cov);
    // 特征值升序：col(2)=主轴(最大方差)，col(0)=最小方差(法向/厚度方向)
    const Eigen::Vector3d axes[3] = {es.eigenvectors().col(2), es.eigenvectors().col(1),
                                     es.eigenvectors().col(0)};
    double ext[3] = {0.0, 0.0, 0.0};
    for (int a = 0; a < 3; ++a) {
        double mn = 1e30, mx = -1e30;
        for (uint64_t i = 0; i < n; ++i) {
            const Eigen::Vector3d d = Eigen::Vector3d(req->input.xyz[3 * i], req->input.xyz[3 * i + 1],
                                                      req->input.xyz[3 * i + 2]) - mean;
            const double proj = d.dot(axes[a]);
            mn = std::min(mn, proj);
            mx = std::max(mx, proj);
        }
        ext[a] = mx - mn;
    }
    DimensionInfo di;
    di.extent[0] = ext[0];
    di.extent[1] = ext[1];
    di.extent[2] = ext[2];
    di.aabb[0] = hi.x() - lo.x();
    di.aabb[1] = hi.y() - lo.y();
    di.aabb[2] = hi.z() - lo.z();
    di.thickness = ext[2];
    const double trace = es.eigenvalues().sum();
    di.flatness = trace > 1e-12 ? es.eigenvalues()(0) / trace : 0.0;
    if (info) *info = di;

    if (!allocXyz(out, n) || !allocScalar(out, n)) return PCDV_ERR_EXEC_FAILED;
    std::memcpy(out.out_xyz, req->input.xyz, sizeof(float) * static_cast<size_t>(3 * n));
    const Eigen::Vector3d minorAxis = axes[2];
    for (uint64_t i = 0; i < n; ++i) {
        if ((i % cp) == 0 && cancelled(req)) return PCDV_ERR_ABORTED;
        const Eigen::Vector3d d = Eigen::Vector3d(req->input.xyz[3 * i], req->input.xyz[3 * i + 1],
                                                  req->input.xyz[3 * i + 2]) - mean;
        out.out_scalar[i] = static_cast<float>(std::fabs(d.dot(minorAxis)));
    }
    reportProgress(req, 1.0, "dimensions-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
