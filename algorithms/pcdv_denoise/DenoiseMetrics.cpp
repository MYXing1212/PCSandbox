/** DenoiseMetrics.cpp — Chamfer（双向最近距均值）/ P2P MSE / 点数变化。 */

#include "DenoiseMetrics.h"

#include "../../common/KdTree.h"

#include <Eigen/Core>

#include <cmath>

namespace pcdv::algo {

namespace {

/** 单向最近距平方均值：src 每点找 dst 最近点。 */
double meanNearestDist2(const float* src, uint64_t n, const float* dst, uint64_t m) {
    if (!src || !dst || n == 0 || m == 0) return 0.0;
    std::vector<Eigen::Vector3f> dstPts;
    dstPts.reserve(static_cast<size_t>(m));
    for (uint64_t i = 0; i < m; ++i)
        dstPts.emplace_back(dst[3 * i], dst[3 * i + 1], dst[3 * i + 2]);
    pcdv::KdTree tree;
    tree.build(&dstPts);
    double sum = 0.0;
    for (uint64_t i = 0; i < n; ++i) {
        const Eigen::Vector3f q(src[3 * i], src[3 * i + 1], src[3 * i + 2]);
        const double d2 = static_cast<double>(tree.nearestDistance2(q));
        sum += d2;
    }
    return sum / static_cast<double>(n);
}

}  // namespace

DenoiseMetricSet computeDenoiseMetrics(const float* outXyz, uint64_t outCount,
                                       const float* gtXyz, uint64_t gtCount,
                                       uint64_t pointsIn) {
    DenoiseMetricSet set;
    set.hasGt = (gtXyz && gtCount > 0 && outXyz && outCount > 0);

    if (set.hasGt) {
        const double a = meanNearestDist2(outXyz, outCount, gtXyz, gtCount);
        const double b = meanNearestDist2(gtXyz, gtCount, outXyz, outCount);
        MetricEntry chamfer;
        chamfer.key = "chamfer";
        chamfer.value = std::sqrt(a) + std::sqrt(b);  // mm
        chamfer.unit = "mm";
        chamfer.hasThreshold = true;
        chamfer.threshold = 0.05 * 1000.0;  // PRD 默认阈值 0.05（单位换算 mm，设置可改）
        chamfer.higherIsBetter = false;
        chamfer.hasPass = true;
        chamfer.pass = chamfer.value <= chamfer.threshold;
        set.entries.push_back(chamfer);

        MetricEntry p2p;  // P2P MSE = 双向最近距平方均值
        p2p.key = "p2p_mse";
        p2p.value = (a + b) * 0.5;
        p2p.unit = "mm";
        p2p.hasThreshold = false;
        p2p.higherIsBetter = false;
        set.entries.push_back(p2p);
    }

    MetricEntry ratio;
    ratio.key = "point_ratio";
    ratio.value = pointsIn > 0 ? static_cast<double>(outCount) / static_cast<double>(pointsIn) : 0.0;
    ratio.unit = "ratio";
    ratio.hasThreshold = false;
    ratio.higherIsBetter = false;
    set.entries.push_back(ratio);
    return set;
}

}  // namespace pcdv::algo
