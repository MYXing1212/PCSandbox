/** AlgoPrimitiveSeg.cpp — RANSAC 平面最多 maxPlanes 个 + 剩余点 Kasa 最小二乘球拟合。 */

#include "AlgoPrimitiveSeg.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"

#include <Eigen/Core>
#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace pcdv::algo {
namespace {

struct Rng {
    uint32_t s = 0x1234567u;
    uint32_t next() {
        s = s * 1664525u + 1013904223u;
        return s >> 8;
    }
};

}  // namespace

PcdvStatus runPrimitiveSeg(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                           int maxPlanes, double distanceThreshold, int minInliers,
                           int iterations, uint64_t chunkPoints, PrimitiveInfo* info) {
    const uint64_t n = req->input.count;
    if (n == 0) return PCDV_ERR_INVALID_ARG;
    const uint64_t cp = chunkPoints > 0 ? chunkPoints : 250000;
    const int maxP = std::max(1, std::min(maxPlanes, 8));
    const float dThr = static_cast<float>(distanceThreshold > 1e-5 ? distanceThreshold : 1e-5);
    const int minIn = std::max(3, minInliers);
    const int iters = std::max(1, std::min(iterations, 5000));

    std::vector<Eigen::Vector3f> pts;
    pts.reserve(static_cast<size_t>(n));
    for (uint64_t i = 0; i < n; ++i)
        pts.emplace_back(req->input.xyz[3 * i], req->input.xyz[3 * i + 1], req->input.xyz[3 * i + 2]);

    std::vector<uint8_t> label(static_cast<size_t>(n), 0);
    std::vector<float> residual(static_cast<size_t>(n), 0.0f);
    std::vector<int> remain(static_cast<size_t>(n));
    for (uint64_t i = 0; i < n; ++i) remain[static_cast<size_t>(i)] = static_cast<int>(i);

    Rng rng;
    int planes = 0;
    for (int p = 0; p < maxP && remain.size() >= static_cast<size_t>(minIn); ++p) {
        if (cancelled(req)) return PCDV_ERR_ABORTED;
        const size_t m = remain.size();
        Eigen::Vector3f bestN = Eigen::Vector3f::Zero();
        Eigen::Vector3f bestA = Eigen::Vector3f::Zero();
        int bestCnt = 0;
        for (int it = 0; it < std::max(1, iters); ++it) {
            if ((it & 127) == 0 && cancelled(req)) return PCDV_ERR_ABORTED;
            const size_t i0 = rng.next() % m;
            const size_t i1 = rng.next() % m;
            const size_t i2 = rng.next() % m;
            if (i0 == i1 || i0 == i2 || i1 == i2) continue;
            const Eigen::Vector3f& a = pts[static_cast<size_t>(remain[i0])];
            const Eigen::Vector3f& b = pts[static_cast<size_t>(remain[i1])];
            const Eigen::Vector3f& c = pts[static_cast<size_t>(remain[i2])];
            Eigen::Vector3f nrm = (b - a).cross(c - a);
            const float len = nrm.norm();
            if (len < 1e-9f) continue;
            nrm /= len;
            int cnt = 0;
            for (size_t k = 0; k < m; ++k) {
                const Eigen::Vector3f& q = pts[static_cast<size_t>(remain[k])];
                if (std::fabs((q - a).dot(nrm)) <= dThr) ++cnt;
            }
            if (cnt > bestCnt) {
                bestCnt = cnt;
                bestN = nrm;
                bestA = a;
            }
        }
        if (bestCnt < minIn || bestN.squaredNorm() < 0.5f) break;

        ++planes;
        const float d0 = bestA.dot(bestN);
        std::vector<int> nextRemain;
        nextRemain.reserve(remain.size());
        for (int idx : remain) {
            const float dist = std::fabs(pts[static_cast<size_t>(idx)].dot(bestN) - d0);
            if (dist <= dThr) {
                label[static_cast<size_t>(idx)] = static_cast<uint8_t>(planes);
                residual[static_cast<size_t>(idx)] = dist;
            } else {
                nextRemain.push_back(idx);
            }
        }
        remain.swap(nextRemain);
        reportProgress(req, static_cast<double>(p + 1) / static_cast<double>(maxP + 1) * 0.9, "primitive-plane");
    }

    // 球面：剩余点 Kasa 最小二乘拟合（|x|² + a·x + d = 0）。
    int spheres = 0;
    if (remain.size() >= static_cast<size_t>(minIn) && remain.size() >= 4) {
        if (cancelled(req)) return PCDV_ERR_ABORTED;
        Eigen::Matrix4d AtA = Eigen::Matrix4d::Zero();
        Eigen::Vector4d Atb = Eigen::Vector4d::Zero();
        for (int idx : remain) {
            const Eigen::Vector3d q = pts[static_cast<size_t>(idx)].cast<double>();
            Eigen::Vector4d row;
            row << 2.0 * q.x(), 2.0 * q.y(), 2.0 * q.z(), 1.0;
            AtA += row * row.transpose();
            Atb += row * q.squaredNorm();
        }
        Eigen::FullPivLU<Eigen::Matrix4d> lu(AtA);
        if (lu.isInvertible()) {
            const Eigen::Vector4d sol = lu.solve(Atb);
            const Eigen::Vector3d c(sol.x(), sol.y(), sol.z());
            const double r = std::sqrt(std::max(0.0, c.squaredNorm() + sol.w()));
            if (r > 1e-6 && r < 1e9) {
                std::vector<int> inliers;
                for (int idx : remain) {
                    const double d = std::fabs((pts[static_cast<size_t>(idx)].cast<double>() - c).norm() - r);
                    if (d <= dThr) inliers.push_back(idx);
                }
                if (inliers.size() >= static_cast<size_t>(minIn)) {
                    spheres = 1;
                    const uint8_t sl = static_cast<uint8_t>(std::min(planes + 1, 255));
                    for (int idx : inliers) {
                        const double d = std::fabs((pts[static_cast<size_t>(idx)].cast<double>() - c).norm() - r);
                        label[static_cast<size_t>(idx)] = sl;
                        residual[static_cast<size_t>(idx)] = static_cast<float>(d);
                    }
                }
            }
        }
    }

    if (!allocXyz(out, n) || !allocLabels(out, n) || !allocScalar(out, n))
        return PCDV_ERR_EXEC_FAILED;
    std::memcpy(out.out_xyz, req->input.xyz, sizeof(float) * static_cast<size_t>(3 * n));
    uint64_t assigned = 0;
    for (uint64_t i = 0; i < n; ++i) {
        out.out_labels[i] = label[static_cast<size_t>(i)];
        out.out_scalar[i] = residual[static_cast<size_t>(i)];
        if (label[static_cast<size_t>(i)] != 0) ++assigned;
    }
    if (info) {
        info->planes = planes;
        info->spheres = spheres;
        info->inlierRatio = static_cast<double>(assigned) / static_cast<double>(n);
    }
    reportProgress(req, 1.0, "primitive-seg-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
