/** DenoiseMetrics.cpp — Chamfer（双向最近距均值）/ P2P MSE / 离群点 P-R-F1 / 点数变化。 */

#include "DenoiseMetrics.h"

#include "../../common/KdTree.h"

#include <Eigen/Core>

#include <cmath>
#include <cstring>
#include <unordered_set>
#include <vector>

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

struct XyzKey {
    uint32_t x, y, z;
    bool operator==(const XyzKey& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct XyzKeyHash {
    size_t operator()(const XyzKey& k) const {
        return static_cast<size_t>(k.x) * 73856093u ^ static_cast<size_t>(k.y) * 19349663u ^
               static_cast<size_t>(k.z) * 83492791u;
    }
};
XyzKey xyzKey(const float* p) {
    XyzKey k;
    std::memcpy(&k.x, p, 4);
    std::memcpy(&k.y, p + 1, 4);
    std::memcpy(&k.z, p + 2, 4);
    return k;
}

MetricEntry makeEntry(const std::string& key, double value, const char* unit, bool higherIsBetter,
                      bool hasThreshold = false, double threshold = 0.0, bool hasPass = false,
                      bool pass = false) {
    MetricEntry e;
    e.key = key;
    e.value = value;
    e.unit = unit;
    e.hasThreshold = hasThreshold;
    e.threshold = threshold;
    e.higherIsBetter = higherIsBetter;
    e.hasPass = hasPass;
    e.pass = pass;
    return e;
}

}  // namespace

DenoiseMetricSet computeDenoiseMetrics(const float* outXyz, uint64_t outCount,
                                       const float* gtXyz, uint64_t gtCount,
                                       uint64_t pointsIn, const float* inXyz, uint64_t inCount,
                                       const uint8_t* gtLabels) {
    DenoiseMetricSet set;
    const bool labelledGt = gtLabels && gtXyz && inXyz && inCount > 0 && gtCount == inCount;
    set.hasGt = (gtXyz && gtCount > 0 && outXyz && outCount > 0);

    if (set.hasGt) {
        // GT 带离群标签时：Chamfer/P2P 只对 GT 清洗点（label==0）计算；否则整份 GT 视为清洗点。
        std::vector<float> clean;
        const float* cmpXyz = gtXyz;
        uint64_t cmpCount = gtCount;
        if (labelledGt) {
            clean.reserve(static_cast<size_t>(gtCount) * 3);
            for (uint64_t i = 0; i < gtCount; ++i) {
                if (gtLabels[i] != 0) continue;
                clean.insert(clean.end(), gtXyz + 3 * i, gtXyz + 3 * i + 3);
            }
            cmpXyz = clean.data();
            cmpCount = clean.size() / 3;
        }
        if (cmpCount > 0) {
            const double a = meanNearestDist2(outXyz, outCount, cmpXyz, cmpCount);
            const double b = meanNearestDist2(cmpXyz, cmpCount, outXyz, outCount);
            const double chamfer = std::sqrt(a) + std::sqrt(b);
            set.entries.push_back(makeEntry("chamfer", chamfer, "mm", false, true, 0.05 * 1000.0,
                                            true, chamfer <= 0.05 * 1000.0));
            set.entries.push_back(makeEntry("p2p_mse", (a + b) * 0.5, "mm", false));
        }

        if (labelledGt) {
            // 输出保留判定：按 float 位模式精确匹配（SOR/ROR/几何上采样均原样拷贝输入坐标）。
            std::unordered_set<XyzKey, XyzKeyHash> keptSet;
            keptSet.reserve(static_cast<size_t>(outCount) * 2 + 16);
            for (uint64_t j = 0; j < outCount; ++j) keptSet.insert(xyzKey(outXyz + 3 * j));
            uint64_t tp = 0, fp = 0, fn = 0;
            for (uint64_t i = 0; i < inCount; ++i) {
                const bool removed = keptSet.find(xyzKey(inXyz + 3 * i)) == keptSet.end();
                const bool outlierGt = gtLabels[i] != 0;
                if (removed && outlierGt) ++tp;
                else if (removed && !outlierGt) ++fp;
                else if (!removed && outlierGt) ++fn;
            }
            if (tp + fn > 0) {
                set.hasOutlierGt = true;
                const double precision =
                    (tp + fp) > 0 ? static_cast<double>(tp) / static_cast<double>(tp + fp) : 0.0;
                const double recall = static_cast<double>(tp) / static_cast<double>(tp + fn);
                const double f1 = (precision + recall) > 0.0
                                      ? 2.0 * precision * recall / (precision + recall)
                                      : 0.0;
                set.entries.push_back(makeEntry("outlier_precision", precision, "ratio", true, true,
                                                0.85, true, precision >= 0.85));
                set.entries.push_back(makeEntry("outlier_recall", recall, "ratio", true, true, 0.90,
                                                true, recall >= 0.90));
                set.entries.push_back(makeEntry("outlier_f1", f1, "ratio", true, true, 0.85, true,
                                                f1 >= 0.85));
            }
        }
    }

    const double ratioVal =
        pointsIn > 0 ? static_cast<double>(outCount) / static_cast<double>(pointsIn) : 0.0;
    set.entries.push_back(makeEntry("point_ratio", ratioVal, "ratio", false));
    return set;
}

}  // namespace pcdv::algo
