/** RegistrationMetrics.cpp — RMSE/RRE/RTE/overlap，最近点经 KdTree。 */

#include "RegistrationMetrics.h"

#include "../../common/KdTree.h"
#include "../../common/Se3.h"

#include <Eigen/Core>

#include <cmath>

namespace pcdv::algo {

namespace {

/** 4x4 行主序数组 → Eigen 矩阵（空指针按单位阵处理，调用方无需重复判空）。 */
Eigen::Matrix4f toMat(const float* m) {
    Eigen::Matrix4f T = Eigen::Matrix4f::Identity();
    if (!m) return T;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) T(r, c) = m[r * 4 + c];
    return T;
}

}  // namespace

bool isRigidTransform4x4(const float* m) {
    if (!m) return false;
    for (int i = 0; i < 16; ++i)
        if (!std::isfinite(m[i])) return false;
    // 末行必须是 [0,0,0,1]：强度/标量数值几乎不可能碰巧满足，是最强的排除条件。
    if (std::fabs(m[12]) > 1e-3f || std::fabs(m[13]) > 1e-3f || std::fabs(m[14]) > 1e-3f ||
        std::fabs(m[15] - 1.0f) > 1e-3f)
        return false;
    const Eigen::Matrix3f R = toMat(m).block<3, 3>(0, 0);
    const Eigen::Matrix3f RtR = R.transpose() * R;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            if (std::fabs(RtR(r, c) - (r == c ? 1.0f : 0.0f)) > 1e-2f) return false;
    if (!(std::fabs(R.determinant() - 1.0f) < 1e-2f)) return false;
    // 平移量不做数值上限假设（大坐标工件合法），只要求有限（上面已查）。
    return true;
}

RegisterMetricSet computeRegisterMetrics(const float* srcXyz, uint64_t srcN,
                                         const float* tgtXyz, uint64_t tgtN,
                                         const float* T, const float* Tgt,
                                         double overlapDist) {
    RegisterMetricSet set;
    if (!srcXyz || !tgtXyz || srcN == 0 || tgtN == 0) return set;

    std::vector<Eigen::Vector3f> tgtPts;
    tgtPts.reserve(static_cast<size_t>(tgtN));
    for (uint64_t i = 0; i < tgtN; ++i)
        tgtPts.emplace_back(tgtXyz[3 * i], tgtXyz[3 * i + 1], tgtXyz[3 * i + 2]);
    KdTree tree;
    tree.build(&tgtPts);

    const Eigen::Matrix4f M = T ? toMat(T) : Eigen::Matrix4f::Identity();
    double sum2 = 0.0;
    uint64_t inliers = 0;
    for (uint64_t i = 0; i < srcN; ++i) {
        Eigen::Vector4f p(srcXyz[3 * i], srcXyz[3 * i + 1], srcXyz[3 * i + 2], 1.0f);
        const Eigen::Vector3f q = (M * p).head<3>();
        const double d2 = static_cast<double>(tree.nearestDistance2(q));
        sum2 += d2;
        if (std::sqrt(d2) <= overlapDist) ++inliers;
    }

    MetricEntry rmse;
    rmse.key = "rmse";
    rmse.value = std::sqrt(sum2 / static_cast<double>(srcN));
    rmse.unit = "mm";
    rmse.hasThreshold = true;
    rmse.threshold = 5.0;
    rmse.higherIsBetter = false;
    rmse.hasPass = true;
    rmse.pass = rmse.value <= rmse.threshold;
    set.entries.push_back(rmse);

    MetricEntry overlap;
    overlap.key = "overlap";
    overlap.value = static_cast<double>(inliers) / static_cast<double>(srcN);
    overlap.unit = "ratio";
    overlap.hasThreshold = false;
    overlap.higherIsBetter = true;
    set.entries.push_back(overlap);

    // 估计位姿缺失时无法计算 RRE/RTE（估计=单位阵只是占位，不能当作真实估计参与误差评估）。
    if (Tgt && T) {
        const Eigen::Matrix4f est = toMat(T);
        const Eigen::Matrix4f gt = toMat(Tgt);
        MetricEntry rre;
        rre.key = "rre";
        rre.value = rotationErrorDeg(est, gt);
        rre.unit = "deg";
        rre.hasThreshold = false;
        rre.higherIsBetter = false;
        set.entries.push_back(rre);

        MetricEntry rte;
        rte.key = "rte";
        rte.value = translationErrorMm(est, gt);
        rte.unit = "mm";
        rte.hasThreshold = false;
        rte.higherIsBetter = false;
        set.entries.push_back(rte);
    }
    return set;
}

}  // namespace pcdv::algo
