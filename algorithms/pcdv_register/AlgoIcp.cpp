/** AlgoIcp.cpp — point-to-point ICP：最近点→SVD 刚体→迭代，cancel 在迭代边界轮询。 */

#include "AlgoIcp.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../../common/KdTree.h"
#include "../../common/Se3.h"

#include <Eigen/Core>
#include <Eigen/SVD>

#include <cmath>
#include <vector>

namespace pcdv::algo {

PcdvStatus runIcpFrom(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                      int maxIter, double tolerance, const float* T0);

PcdvStatus runIcp(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                  int maxIter, double tolerance) {
    return runIcpFrom(req, out, maxIter, tolerance, nullptr);
}

PcdvStatus runIcpFrom(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                      int maxIter, double tolerance, const float* T0) {
    if (!req->secondary.xyz || req->secondary.count == 0) return PCDV_ERR_INVALID_ARG;
    const uint64_t n = req->input.count;
    std::vector<Eigen::Vector3f> src, tgt;
    src.reserve(static_cast<size_t>(n));
    tgt.reserve(static_cast<size_t>(req->secondary.count));
    for (uint64_t i = 0; i < n; ++i)
        src.emplace_back(req->input.xyz[3 * i], req->input.xyz[3 * i + 1], req->input.xyz[3 * i + 2]);
    for (uint64_t i = 0; i < req->secondary.count; ++i)
        tgt.emplace_back(req->secondary.xyz[3 * i], req->secondary.xyz[3 * i + 1],
                         req->secondary.xyz[3 * i + 2]);
    KdTree tree;
    tree.build(&tgt);

    Mat4f T = Mat4f::Identity();  // 目标 = source × T
    if (T0) {
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) T(r, c) = T0[r * 4 + c];  // 深度粗配准初值
    }
    double prevErr = 1e30;
    for (int it = 0; it < maxIter; ++it) {
        if (cancelled(req)) return PCDV_ERR_ABORTED;
        reportProgress(req, static_cast<double>(it) / static_cast<double>(maxIter), "icp-iter");

        Eigen::Vector3f sc = Eigen::Vector3f::Zero(), tc = Eigen::Vector3f::Zero();
        int cnt = 0;
        std::vector<Eigen::Vector3f> a, b;
        a.reserve(n); b.reserve(n);
        for (uint64_t i = 0; i < n; ++i) {
            const Eigen::Vector3f q = (T * Eigen::Vector4f(src[static_cast<size_t>(i)].x(),
                src[static_cast<size_t>(i)].y(), src[static_cast<size_t>(i)].z(), 1.0f)).head<3>();
            const int j = tree.nearest(q);
            if (j < 0) continue;
            a.push_back(src[static_cast<size_t>(i)]);
            b.push_back(tgt[static_cast<size_t>(j)]);
            sc += a.back(); tc += b.back(); ++cnt;
        }
        if (cnt < 3) break;
        sc /= cnt; tc /= cnt;
        Eigen::Matrix3f H = Eigen::Matrix3f::Zero();
        for (int k = 0; k < cnt; ++k) {
            const Eigen::Vector3f aa = a[static_cast<size_t>(k)] - sc;
            const Eigen::Vector3f bb = b[static_cast<size_t>(k)] - tc;
            H += aa * bb.transpose();
        }
        Eigen::JacobiSVD<Eigen::Matrix3f> svd(H, Eigen::ComputeFullU | Eigen::ComputeFullV);
        Eigen::Matrix3f R = svd.matrixU() * svd.matrixV().transpose();
        if (R.determinant() < 0.0f) {
            Eigen::Matrix3f V = svd.matrixV();
            V.col(2) *= -1.0f;
            R = svd.matrixU() * V.transpose();
        }
        Mat4f dT = Mat4f::Identity();
        dT.block<3, 3>(0, 0) = R;
        dT.block<3, 1>(0, 3) = tc - R * sc;
        T = dT * T;  // 左乘增量

        double err = 0.0;
        for (int k = 0; k < cnt; ++k) err += (b[static_cast<size_t>(k)] -
            (dT * Eigen::Vector4f(a[static_cast<size_t>(k)].x(), a[static_cast<size_t>(k)].y(),
             a[static_cast<size_t>(k)].z(), 1.0f)).head<3>()).squaredNorm();
        err /= cnt;
        if (std::abs(prevErr - err) < tolerance) { prevErr = err; break; }
        prevErr = err;
    }

    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) out.transform[r * 4 + c] = T(r, c);
    if (!allocXyz(out, n)) return PCDV_ERR_EXEC_FAILED;
    for (uint64_t i = 0; i < n; ++i) {
        const Eigen::Vector3f q = (T * Eigen::Vector4f(src[static_cast<size_t>(i)].x(),
            src[static_cast<size_t>(i)].y(), src[static_cast<size_t>(i)].z(), 1.0f)).head<3>();
        out.out_xyz[3 * i + 0] = q.x();
        out.out_xyz[3 * i + 1] = q.y();
        out.out_xyz[3 * i + 2] = q.z();
    }
    reportProgress(req, 1.0, "icp-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
