/** DefectMetrics.cpp — 每类 recall / false_positive + 缺陷二值 P/R/F1/IoU + 实例级 IoU + AUROC。 */

#include "DefectMetrics.h"

#include "../../common/KdTree.h"

#include <Eigen/Core>

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace pcdv::algo {

namespace {

/** AUROC：按 score 排序后梯形法求 ROC 曲线下面积（GT 二值 >=1 为正）。 */
double auroc(const float* scores, const uint8_t* gt, uint64_t n) {
    std::vector<std::pair<double, bool>> v;
    v.reserve(static_cast<size_t>(n));
    uint64_t pos = 0, neg = 0;
    for (uint64_t i = 0; i < n; ++i) {
        const bool p = gt[i] >= 1;
        v.emplace_back(scores[i], p);
        if (p) ++pos; else ++neg;
    }
    if (pos == 0 || neg == 0) return -1.0;  // 单一类别无法算 AUROC
    std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    double rankSum = 0.0;
    for (uint64_t i = 0; i < n; ++i) if (v[static_cast<size_t>(i)].second) rankSum += static_cast<double>(i + 1);
    // Mann-Whitney U 等价 AUROC
    return (rankSum - static_cast<double>(pos) * (static_cast<double>(pos) + 1) * 0.5) /
           (static_cast<double>(pos) * static_cast<double>(neg));
}

/** 子集点最近邻距离中位数（无近邻距离时返回 0）。 */
double medianNearestDistance(const std::vector<Eigen::Vector3f>& pts,
                             const std::vector<int>& subset) {
    if (subset.size() < 2) return 0.0;
    pcdv::KdTree tree;
    tree.build(&pts);
    std::vector<double> ds;
    ds.reserve(subset.size());
    std::vector<int> idx;
    std::vector<float> d2;
    for (int i : subset) {
        tree.knn(pts[static_cast<size_t>(i)], 2, idx, d2);
        double best = 0.0;
        for (size_t k = 0; k < idx.size(); ++k) {
            if (idx[k] != i) {
                best = std::sqrt(static_cast<double>(d2[k]));
                break;
            }
        }
        ds.push_back(best);
    }
    std::nth_element(ds.begin(), ds.begin() + static_cast<std::ptrdiff_t>(ds.size() / 2), ds.end());
    return ds[ds.size() / 2];
}

/** 半径邻域连通分量（返回每个分量内的原始点索引）。 */
std::vector<std::vector<int>> connectedComponents(const std::vector<Eigen::Vector3f>& pts,
                                                  const std::vector<int>& subset, float radius) {
    std::vector<std::vector<int>> comps;
    if (subset.empty()) return comps;
    std::vector<Eigen::Vector3f> sub;
    sub.reserve(subset.size());
    for (int i : subset) sub.push_back(pts[static_cast<size_t>(i)]);
    pcdv::KdTree tree;
    tree.build(&sub);
    std::vector<uint8_t> visited(sub.size(), 0);
    std::vector<int> nbr;
    std::vector<int> stack;
    for (size_t s = 0; s < sub.size(); ++s) {
        if (visited[s]) continue;
        std::vector<int> comp;
        comp.push_back(subset[s]);
        visited[s] = 1;
        stack.clear();
        stack.push_back(static_cast<int>(s));
        while (!stack.empty()) {
            const int cur = stack.back();
            stack.pop_back();
            nbr.clear();
            tree.radiusSearch(sub[static_cast<size_t>(cur)], radius, nbr);
            for (int nb : nbr) {
                if (nb < 0 || nb >= static_cast<int>(sub.size()) || visited[static_cast<size_t>(nb)])
                    continue;
                visited[static_cast<size_t>(nb)] = 1;
                comp.push_back(subset[static_cast<size_t>(nb)]);
                stack.push_back(nb);
            }
        }
        comps.push_back(std::move(comp));
    }
    return comps;
}

MetricEntry makeMetric(const std::string& key, double value, const char* unit, bool higherIsBetter,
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

DefectMetricSet computeDefectMetrics(const uint8_t* pred, const uint8_t* gt,
                                     const float* scores, uint64_t n, int numClasses,
                                     uint64_t gtCount, const float* predXyz,
                                     const float* gtXyz) {
    DefectMetricSet set;
    const uint64_t gn = gtCount == 0 ? n : gtCount;
    set.hasGt = (pred && gt && n > 0 && gn == n);
    if (!set.hasGt) return set;

    // 每类召回/误检：只对 GT 中实际出现的类别输出，避免"GT 无此类 → recall=0 误报红"。
    for (int c = 1; c < numClasses; ++c) {  // 0 = OK，跳过
        uint64_t tp = 0, fp = 0, fn = 0;
        for (uint64_t i = 0; i < n; ++i) {
            const bool pg = gt[i] == c;
            const bool pp = pred[i] == c;
            if (pg && pp) ++tp;
            else if (!pg && pp) ++fp;
            else if (pg && !pp) ++fn;
        }
        if (tp + fn == 0) continue;  // GT 中不存在该类
        set.entries.push_back(makeMetric(
            "recall_c" + std::to_string(c),
            static_cast<double>(tp) / static_cast<double>(tp + fn), "ratio", true, true, 0.85, true,
            static_cast<double>(tp) / static_cast<double>(tp + fn) >= 0.85));
        set.entries.push_back(makeMetric(
            "false_positive_c" + std::to_string(c),
            static_cast<double>(fp) / static_cast<double>(n), "ratio", false));
    }

    // 缺陷二值口径（与类别号映射无关，UX-01 统一评测口径）。
    uint64_t tp = 0, fp = 0, fn = 0;
    for (uint64_t i = 0; i < n; ++i) {
        const bool pg = gt[i] >= 1;
        const bool pp = pred[i] >= 1;
        if (pg && pp) ++tp;
        else if (!pg && pp) ++fp;
        else if (pg && !pp) ++fn;
    }
    const double precision =
        (tp + fp) > 0 ? static_cast<double>(tp) / static_cast<double>(tp + fp) : 0.0;
    const double recall =
        (tp + fn) > 0 ? static_cast<double>(tp) / static_cast<double>(tp + fn) : 0.0;
    const double f1 = (precision + recall) > 0.0 ? 2.0 * precision * recall / (precision + recall)
                                                  : 0.0;
    const double iou =
        (tp + fp + fn) > 0 ? static_cast<double>(tp) / static_cast<double>(tp + fp + fn) : 0.0;
    set.entries.push_back(makeMetric("precision", precision, "ratio", true, true, 0.80, true,
                                     precision >= 0.80));
    set.entries.push_back(makeMetric("recall", recall, "ratio", true, true, 0.85, true,
                                     recall >= 0.85));
    set.entries.push_back(makeMetric("f1", f1, "ratio", true, true, 0.80, true, f1 >= 0.80));
    set.entries.push_back(makeMetric("iou", iou, "ratio", true));

    // 实例级 IoU：GT 缺陷连通簇 vs 预测缺陷连通簇贪心取最优匹配。
    const float* gx = gtXyz ? gtXyz : predXyz;
    if (predXyz && gx) {
        std::vector<Eigen::Vector3f> pPts(static_cast<size_t>(n)), gPts(static_cast<size_t>(n));
        std::vector<int> predSub, gtSub;
        for (uint64_t i = 0; i < n; ++i) {
            pPts[static_cast<size_t>(i)] =
                Eigen::Vector3f(predXyz[3 * i], predXyz[3 * i + 1], predXyz[3 * i + 2]);
            gPts[static_cast<size_t>(i)] =
                Eigen::Vector3f(gx[3 * i], gx[3 * i + 1], gx[3 * i + 2]);
            if (pred[i] >= 1) predSub.push_back(static_cast<int>(i));
            if (gt[i] >= 1) gtSub.push_back(static_cast<int>(i));
        }
        if (!gtSub.empty()) {
            const double rGt = std::max(3.0 * medianNearestDistance(gPts, gtSub), 1e-3);
            const double rPred = predSub.size() >= 2
                                     ? std::max(3.0 * medianNearestDistance(pPts, predSub), 1e-3)
                                     : rGt;
            const auto gtComps = connectedComponents(gPts, gtSub, static_cast<float>(rGt));
            const auto predComps = connectedComponents(pPts, predSub, static_cast<float>(rPred));
            std::vector<int> mark(static_cast<size_t>(n), -1);
            double sumBest = 0.0;
            int matched = 0;
            for (size_t gi = 0; gi < gtComps.size(); ++gi) {
                for (int idx : gtComps[gi]) mark[static_cast<size_t>(idx)] = static_cast<int>(gi);
                double best = 0.0;
                for (const auto& pc : predComps) {
                    size_t inter = 0;
                    for (int idx : pc) {
                        if (mark[static_cast<size_t>(idx)] == static_cast<int>(gi)) ++inter;
                    }
                    if (inter == 0) continue;
                    const double uni = static_cast<double>(gtComps[gi].size() + pc.size() - inter);
                    best = std::max(best, static_cast<double>(inter) / uni);
                }
                sumBest += best;
                if (best >= 0.5) ++matched;
            }
            const double instIou = gtComps.empty() ? 0.0 : sumBest / static_cast<double>(gtComps.size());
            const double instRecall = gtComps.empty()
                                          ? 0.0
                                          : static_cast<double>(matched) / static_cast<double>(gtComps.size());
            set.entries.push_back(makeMetric("instance_iou", instIou, "ratio", true));
            set.entries.push_back(makeMetric("instance_recall", instRecall, "ratio", true, true, 0.5,
                                             true, instRecall >= 0.5));
            set.entries.push_back(makeMetric("gt_instances", static_cast<double>(gtComps.size()),
                                             "count", false));
        }
    }

    if (scores) {
        const double a = auroc(scores, gt, n);
        if (a >= 0.0) {
            set.entries.push_back(makeMetric("auc", a, "ratio", true));  // 补充指标，报告值
        }
    }
    return set;
}

}  // namespace pcdv::algo
