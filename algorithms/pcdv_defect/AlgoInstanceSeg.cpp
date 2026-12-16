/** AlgoInstanceSeg.cpp — 前景提取 + 局部平面残差 + KdTree 半径并查集聚类。 */

#include "AlgoInstanceSeg.h"

#include "DefectAlgoCommon.h"
#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../../common/KdTree.h"

#include <Eigen/Core>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace pcdv::algo {
namespace {

int findRoot(std::vector<int>& parent, int x) {
    while (parent[static_cast<size_t>(x)] != x) {
        parent[static_cast<size_t>(x)] = parent[static_cast<size_t>(parent[static_cast<size_t>(x)])];
        x = parent[static_cast<size_t>(x)];
    }
    return x;
}

}  // namespace

PcdvStatus runInstanceSeg(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                          double radius, int minPoints, uint64_t chunkPoints,
                          int* instanceCount) {
    const uint64_t n = req->input.count;
    if (n == 0) return PCDV_ERR_INVALID_ARG;
    const uint64_t cp = chunkPoints > 0 ? chunkPoints : 250000;

    std::vector<Eigen::Vector3f> pts;
    pts.reserve(static_cast<size_t>(n));
    for (uint64_t i = 0; i < n; ++i)
        pts.emplace_back(req->input.xyz[3 * i], req->input.xyz[3 * i + 1], req->input.xyz[3 * i + 2]);
    KdTree tree;
    tree.build(&pts);

    // 前景：优先使用输入 labels 的缺陷点（>0）；否则用局部平面残差的高分位点。
    std::vector<uint8_t> fg(static_cast<size_t>(n), 0);
    std::vector<float> score(static_cast<size_t>(n), 0.0f);
    if (req->input.labels) {
        for (uint64_t i = 0; i < n; ++i) {
            fg[static_cast<size_t>(i)] = req->input.labels[i] > 0 ? 1 : 0;
            score[static_cast<size_t>(i)] = fg[static_cast<size_t>(i)] ? 1.0f : 0.0f;
        }
    } else {
        std::vector<float> resid;
        const PcdvStatus st = computePlaneResidual(req->input.xyz, n, 12, cp, req,
                                                   "instance-seg", resid);
        if (st != PCDV_OK) return st;
        double mean = 0.0;
        for (uint64_t i = 0; i < n; ++i) mean += resid[static_cast<size_t>(i)];
        mean /= static_cast<double>(n);
        double var = 0.0;
        for (uint64_t i = 0; i < n; ++i) {
            const double d = resid[static_cast<size_t>(i)] - mean;
            var += d * d;
        }
        var /= static_cast<double>(n);
        const float thr = static_cast<float>(mean + 2.0 * std::sqrt(var));
        bool any = false;
        for (uint64_t i = 0; i < n; ++i) {
            score[static_cast<size_t>(i)] = resid[static_cast<size_t>(i)];
            const bool bad = resid[static_cast<size_t>(i)] > thr;
            fg[static_cast<size_t>(i)] = bad ? 1 : 0;
            any = any || bad;
        }
        if (!any) {
            uint64_t mi = 0;
            for (uint64_t i = 1; i < n; ++i)
                if (resid[static_cast<size_t>(i)] > resid[static_cast<size_t>(mi)]) mi = i;
            fg[static_cast<size_t>(mi)] = 1;
        }
    }

    std::vector<int> fgIdx;
    for (uint64_t i = 0; i < n; ++i)
        if (fg[static_cast<size_t>(i)]) fgIdx.push_back(static_cast<int>(i));

    // 自动半径：抽样前景点到最近邻距离均值的 3 倍。
    float rad = static_cast<float>(radius);
    if (rad <= 0.0f) {
        rad = 1e-2f;
        if (fgIdx.size() >= 2) {
            const size_t sampleN = std::min<size_t>(fgIdx.size(), 200);
            double sumNn = 0.0;
            size_t cnt = 0;
            std::vector<int> idx;
            std::vector<float> d2;
            const size_t step = std::max<size_t>(1, fgIdx.size() / sampleN);
            for (size_t s = 0; s < fgIdx.size(); s += step) {
                const int pi = fgIdx[s];
                tree.knn(pts[static_cast<size_t>(pi)], 2, idx, d2);
                for (size_t q = 0; q < idx.size(); ++q) {
                    if (idx[q] == pi) continue;
                    sumNn += std::sqrt(static_cast<double>(d2[q]));
                    ++cnt;
                    break;
                }
            }
            if (cnt > 0) rad = static_cast<float>(3.0 * sumNn / static_cast<double>(cnt));
            if (rad < 1e-3f) rad = 1e-3f;
        }
    }

    // 半径邻域内并查集连通分量。
    std::vector<int> parent(fgIdx.size());
    std::iota(parent.begin(), parent.end(), 0);
    std::vector<int> posOf(static_cast<size_t>(n), -1);
    for (size_t k = 0; k < fgIdx.size(); ++k) posOf[static_cast<size_t>(fgIdx[k])] = static_cast<int>(k);

    std::vector<int> nb;
    for (size_t k = 0; k < fgIdx.size(); ++k) {
        if ((static_cast<uint64_t>(k) % cp) == 0) {
            if (cancelled(req)) return PCDV_ERR_ABORTED;
            reportProgress(req, static_cast<double>(k) / static_cast<double>(fgIdx.size() * 2 + 1),
                           "instance-seg");
        }
        tree.radiusSearch(pts[static_cast<size_t>(fgIdx[k])], rad, nb, 256);
        for (int j : nb) {
            if (j < 0 || static_cast<uint64_t>(j) >= n) continue;
            const int pj = posOf[static_cast<size_t>(j)];
            if (pj < 0) continue;
            const int ra = findRoot(parent, static_cast<int>(k));
            const int rb = findRoot(parent, pj);
            if (ra != rb) parent[static_cast<size_t>(rb)] = ra;
        }
    }

    std::vector<int> compSize(fgIdx.size(), 0);
    for (size_t k = 0; k < fgIdx.size(); ++k) ++compSize[static_cast<size_t>(findRoot(parent, static_cast<int>(k)))];

    if (!allocLabels(out, n) || !allocScalar(out, n) || !allocXyz(out, n))
        return PCDV_ERR_EXEC_FAILED;
    copyXyz(req, out);
    for (uint64_t i = 0; i < n; ++i) {
        out.out_labels[i] = 0;
        out.out_scalar[i] = score[static_cast<size_t>(i)];
    }

    const int minPts = std::max(1, minPoints);
    std::vector<int> compId(fgIdx.size(), 0);
    int nextId = 0;
    for (size_t k = 0; k < fgIdx.size(); ++k) {
        const int r = findRoot(parent, static_cast<int>(k));
        if (r != static_cast<int>(k)) continue;
        if (compSize[static_cast<size_t>(r)] < minPts) continue;
        ++nextId;
        const uint8_t id = static_cast<uint8_t>(std::min(nextId, 255));
        for (size_t q = 0; q < fgIdx.size(); ++q) {
            if (findRoot(parent, static_cast<int>(q)) == r) compId[q] = id;
        }
    }
    for (size_t k = 0; k < fgIdx.size(); ++k)
        out.out_labels[static_cast<size_t>(fgIdx[k])] = static_cast<uint8_t>(compId[k]);

    if (instanceCount) *instanceCount = nextId;
    reportProgress(req, 1.0, "instance-seg-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
