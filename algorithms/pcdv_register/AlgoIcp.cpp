/** AlgoIcp.cpp — point-to-point ICP：最近点→SVD 刚体→迭代，cancel 在迭代边界轮询。 */

#include "AlgoIcp.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../../common/KdTree.h"
#include "../../common/Se3.h"

#include <Eigen/Core>
#include <Eigen/SVD>

#include <algorithm>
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

        // 当前位姿下找最近点：q_i = T·p_i，配对 (q_i, tgt_j)。
        // 必须用 q_i 而不是原始 p_i 参与 SVD，解出的 dT 才是“从当前位姿再走一步”的增量；
        // 左乘 T ← dT·T 才会收敛。旧实现拿 (p_i, tgt_j) 直接解整段变换再左乘，
        // 第 2 轮起每轮都把整段变换再平方一次（T←T²），几十轮后平移飞到上千 mm、
        // 旋转块失去正交性 —— 实测 10° 的配准对被配成 rmse 1580mm / rre 4377°。
        std::vector<Eigen::Vector3f> q, b;
        q.reserve(static_cast<size_t>(n));
        b.reserve(static_cast<size_t>(n));
        for (uint64_t i = 0; i < n; ++i) {
            const Eigen::Vector3f cur = (T * Eigen::Vector4f(
                src[static_cast<size_t>(i)].x(), src[static_cast<size_t>(i)].y(),
                src[static_cast<size_t>(i)].z(), 1.0f)).head<3>();
            const int j = tree.nearest(cur);
            if (j < 0) continue;
            q.push_back(cur);
            b.push_back(tgt[static_cast<size_t>(j)]);
        }
        const size_t cnt = q.size();
        if (cnt < 3) break;

        // 全部最近点对参与求解，不做距离截断：平板类工件沿面内滑移时，孔壁/边缘点距离
        // 偏大恰恰是唯一能锚住切向位移的信息；截断（3×中位数）实测会把 5mm 切向误差
        // 留在原地收敛不动。
        Eigen::Vector3f sc = Eigen::Vector3f::Zero(), tc = Eigen::Vector3f::Zero();
        for (size_t k = 0; k < cnt; ++k) {
            sc += q[k];
            tc += b[k];
        }
        sc /= static_cast<float>(cnt);
        tc /= static_cast<float>(cnt);
        Eigen::Matrix3f H = Eigen::Matrix3f::Zero();
        for (size_t k = 0; k < cnt; ++k) {
            const Eigen::Vector3f aa = q[k] - sc;
            const Eigen::Vector3f bb = b[k] - tc;
            H += aa * bb.transpose();
        }
        Eigen::JacobiSVD<Eigen::Matrix3f> svd(H, Eigen::ComputeFullU | Eigen::ComputeFullV);
        // Kabsch：H = Σ (q-sc)(b-tc)ᵀ = U S Vᵀ，最优旋转 R = V Uᵀ（不是 U Vᵀ！）。
        // U Vᵀ 是 R 的转置（逆旋转），会把点往反方向拧，配合左乘迭代越拧越远。
        Eigen::Matrix3f R = svd.matrixV() * svd.matrixU().transpose();
        if (R.determinant() < 0.0f) {
            Eigen::Matrix3f V = svd.matrixV();
            V.col(2) *= -1.0f;
            R = V * svd.matrixU().transpose();
        }
        Mat4f dT = Mat4f::Identity();
        dT.block<3, 3>(0, 0) = R;
        dT.block<3, 1>(0, 3) = tc - R * sc;
        T = dT * T;  // 左乘增量（dT 相对当前位姿 T，作用在 q = T·p 上）
        orthonormalize(T);  // 几十轮 float 累积后洗一次正交，避免旋转块漂移

        double err = 0.0;
        for (size_t k = 0; k < cnt; ++k) {
            err += (b[k] - (dT * Eigen::Vector4f(q[k].x(), q[k].y(), q[k].z(), 1.0f)).head<3>())
                       .squaredNorm();
        }
        err /= static_cast<double>(cnt);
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
