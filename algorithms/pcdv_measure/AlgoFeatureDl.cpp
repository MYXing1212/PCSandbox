/**
 * AlgoFeatureDl.cpp - DL local-patch shape prior for measure.feature-extract.
 *
 * Model: models/measure.feature-extract/<ver>/model.onnx (tiny PointNet-style classifier)
 * Input per point: K=48 local kNN patch in PCA canonical frame, scale normalized -> [B,48,3],
 * augmented with quadratic monomials [x,y,z,x^2,y^2,z^2,xy,xz,yz] -> [B,48,9]
 * Output: [B,5] logits (0=plane,1=cylinder/hole,2=sphere,3=edge,4=other).
 * The canonicalization / augmentation here must match tools/train/train_feature_prior.py.
 */

#include "AlgoFeatureExtract.h"

#include "../algo_common/AlgoInfer.h"
#include "../algo_common/AlgoValidate.h"
#include "../../common/KdTree.h"

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace pcdv::algo {
namespace {

constexpr int kK = 48;
constexpr int kDin = 9;
constexpr int kClasses = 5;
constexpr int kBatch = 2048;
constexpr int kMaxDlPoints = 60000;

void canonicalizePatch(const Eigen::Vector3f* patch, float* out) {
    Eigen::Matrix3f cov = Eigen::Matrix3f::Zero();
    for (int k = 0; k < kK; ++k) cov.noalias() += patch[k] * patch[k].transpose();
    cov /= static_cast<float>(kK);
    Eigen::SelfAdjointEigenSolver<Eigen::Matrix3f> es(cov);
    Eigen::Vector3f n = Eigen::Vector3f::UnitZ();
    if (es.info() == Eigen::Success) {
        n = es.eigenvectors().col(0);
        if (n.squaredNorm() < 1e-12f) n = Eigen::Vector3f::UnitZ();
        else n.normalize();
    }
    int farI = 0;
    float best = -1.0f;
    for (int k = 0; k < kK; ++k) {
        const float d2 = patch[k].squaredNorm();
        if (d2 > best) {
            best = d2;
            farI = k;
        }
    }
    const Eigen::Vector3f f = patch[farI];
    if (f.dot(n) < 0.0f) n = -n;
    const Eigen::Vector3f fp = f - f.dot(n) * n;
    Eigen::Vector3f e1;
    if (fp.squaredNorm() > 1e-18f) {
        e1 = fp.normalized();
    } else if (es.info() == Eigen::Success) {
        e1 = es.eigenvectors().col(2);
        e1 -= e1.dot(n) * n;
        if (e1.squaredNorm() < 1e-12f) {
            e1 = es.eigenvectors().col(1);
            e1 -= e1.dot(n) * n;
        }
        if (e1.squaredNorm() < 1e-12f) e1 = Eigen::Vector3f::UnitX();
        e1.normalize();
    } else {
        e1 = Eigen::Vector3f::UnitX();
    }
    const Eigen::Vector3f e2 = n.cross(e1);
    float tmp[kK * 3];
    double sumSq = 0.0;
    for (int k = 0; k < kK; ++k) {
        const float x = patch[k].dot(e1);
        const float y = patch[k].dot(e2);
        const float z = patch[k].dot(n);
        tmp[k * 3 + 0] = x;
        tmp[k * 3 + 1] = y;
        tmp[k * 3 + 2] = z;
        sumSq += static_cast<double>(x) * x + static_cast<double>(y) * y +
                 static_cast<double>(z) * z;
    }
    const double rms = std::sqrt(sumSq / static_cast<double>(kK));
    const float inv = rms > 1e-9 ? static_cast<float>(1.0 / rms) : 1.0f;
    for (int k = 0; k < kK; ++k) {
        const float x = tmp[k * 3 + 0] * inv;
        const float y = tmp[k * 3 + 1] * inv;
        const float z = tmp[k * 3 + 2] * inv;
        float* d = &out[static_cast<size_t>(k) * static_cast<size_t>(kDin)];
        d[0] = x;
        d[1] = y;
        d[2] = z;
        d[3] = x * x;
        d[4] = y * y;
        d[5] = z * z;
        d[6] = x * y;
        d[7] = x * z;
        d[8] = y * z;
    }
}

}  // namespace

bool buildFeatureDlPrior(const PcdvAlgoRequest* req, const std::vector<Eigen::Vector3f>& pts,
                         FeatureDlPrior& dl) {
    dl = FeatureDlPrior{};
    const int n = static_cast<int>(pts.size());
    if (n < kK) {
        dl.note = "DL 形状先验不可用（点数 < 48），回退纯经典";
        return false;
    }
    std::string err;
    bool noModel = false;
    std::string backend, device;
    IInferenceBackend* be =
        loadSotaBackend(req, "measure.feature-extract", err, noModel, &backend, &device);
    if (!be) {
        dl.note = "DL 形状先验不可用，回退纯经典（" + err + "）";
        return false;
    }

    pcdv::KdTree tree;
    tree.build(&pts);
    const int step = std::max(1, (n + kMaxDlPoints - 1) / kMaxDlPoints);
    const int m = (n + step - 1) / step;
    std::vector<uint8_t> sClass(static_cast<size_t>(m), 4);
    std::vector<float> sProb(static_cast<size_t>(m), 0.0f);
    std::vector<float> inBuf(static_cast<size_t>(kBatch) * kK * kDin, 0.0f);
    std::vector<float> outBuf(static_cast<size_t>(kBatch) * kClasses, 0.0f);
    std::vector<int> idx;
    std::vector<float> d2;

    for (int b0 = 0; b0 < m; b0 += kBatch) {
        if (cancelled(req)) {
            dl.note = "DL 形状先验已中止，回退纯经典";
            return false;
        }
        const int b = std::min(kBatch, m - b0);
        for (int bi = 0; bi < b; ++bi) {
            const int ci = std::min(n - 1, (b0 + bi) * step);
            tree.knn(pts[static_cast<size_t>(ci)], kK, idx, d2);
            Eigen::Vector3f patch[kK];
            for (int k = 0; k < kK; ++k) patch[k].setZero();
            const int got = std::min<int>(kK, static_cast<int>(idx.size()));
            for (int k = 0; k < got; ++k) {
                const int ni = idx[static_cast<size_t>(k)];
                if (ni >= 0 && ni < n)
                    patch[k] = pts[static_cast<size_t>(ni)] - pts[static_cast<size_t>(ci)];
            }
            canonicalizePatch(patch, &inBuf[static_cast<size_t>(bi) * kK * kDin]);
        }
        const std::vector<int64_t> inShape{b, kK, kDin};
        const std::vector<int64_t> outShape{b, kClasses};
        const PcdvStatus st =
            inferHostF32(be, inShape, inBuf.data(), outShape, outBuf.data());
        if (st != PCDV_OK) {
            dl.note = "DL 形状先验推理失败（状态 " + std::to_string(static_cast<int>(st)) +
                      "），回退纯经典";
            return false;
        }
        for (int bi = 0; bi < b; ++bi) {
            const float* row = &outBuf[static_cast<size_t>(bi) * kClasses];
            float mx = row[0];
            int best = 0;
            for (int c = 1; c < kClasses; ++c) {
                if (row[c] > mx) {
                    mx = row[c];
                    best = c;
                }
            }
            float sum = 0.0f;
            for (int c = 0; c < kClasses; ++c) sum += std::exp(row[c] - mx);
            // 先拓宽到 size_t 再相加，避免 int 溢出为负后转 size_t 变成极大下标越界写。
            const size_t dstIdx = static_cast<size_t>(b0) + static_cast<size_t>(bi);
            if (dstIdx >= sClass.size() || dstIdx >= sProb.size()) continue;
            sClass[dstIdx] = static_cast<uint8_t>(best);
            // stable softmax: prob of max class = 1 / sum(exp(row-mx))
            sProb[dstIdx] = sum > 0.0f ? 1.0f / sum : 0.0f;
        }
    }

    dl.used = true;
    dl.backend = backend;
    dl.device = device.empty() ? "cpu" : device;
    dl.pointClass.resize(static_cast<size_t>(n));
    dl.pointProb.resize(static_cast<size_t>(n));
    int confident = 0;
    for (int i = 0; i < n; ++i) {
        const int si = std::min(m - 1, i / step);
        dl.pointClass[static_cast<size_t>(i)] = sClass[static_cast<size_t>(si)];
        dl.pointProb[static_cast<size_t>(i)] = sProb[static_cast<size_t>(si)];
        if (dl.pointProb[static_cast<size_t>(i)] >= 0.60f) ++confident;
    }
    dl.coverage = static_cast<double>(confident) / static_cast<double>(n);
    return true;
}

}  // namespace pcdv::algo
