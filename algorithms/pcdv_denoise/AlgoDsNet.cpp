/** AlgoDsNet.cpp — DSNet「Routing on Demand」渐进点云去噪的 C++ 解析移植。
 *
 * 流程与上游（cz-61/DSNet）逐段对应，见 AlgoDsNet.h 头部说明：
 *   单位球归一 → FPS 种子 + KNN 补丁 → 法向相似判别 ρ → 反向单调对数决策层深 →
 *   层号 4→1 逐级下降（每级 = MLS 二次曲面 jet 拟合沿法向投影，迭代 ℓ 次；
 *   每级后重算 ρ 并按 Γ(ρ, ℓ−1) 判定下一层，允许跨级跳过）→ 指数权补丁拼接 → 反归一化。
 */

#include "AlgoDsNet.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../../common/KdTree.h"

#include <Eigen/Core>
#include <Eigen/Eigenvalues>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace pcdv::algo {
namespace {

using Vec3 = Eigen::Vector3f;
using Vec3d = Eigen::Vector3d;
using Mat3d = Eigen::Matrix3d;

constexpr int kDiscKnn = 16;          // 上游 calculate_rho_pow4_factor 的邻域 k
constexpr double kDiscGamma = 0.003;  // 上游四次方角惩罚系数 gamma
constexpr double kStageGrowth = 1.5;  // 层号每 +1 的 jet 邻域增长系数
constexpr int kMaxNeighbors = 96;     // 级联邻域上限
constexpr int kGateKnn = 12;          // 法向门控/色散估计的邻域数
constexpr double kGateSigma = 0.25;   // 邻居法向夹角门控 σ（rad）
constexpr double kDampSigma = 0.6;    // 色散阻尼 σ（rad）：点周围法向色散越大（折痕/离群）位移越小
constexpr double kRidgeRel = 1e-6;    // 6×6 正规方程相对岭正则
constexpr int kMaxLevels = 4;         // 上游硬编码层号 4..1

bool finite3(const Vec3& v) {
    return std::isfinite(v.x()) && std::isfinite(v.y()) && std::isfinite(v.z());
}

/** 对称 3×3 最小特征向量（闭式 computeDirect，double 精度）；退化返回 (0,0,1)。 */
Vec3 smallestEigenvector(const Mat3d& cov) {
    Eigen::SelfAdjointEigenSolver<Mat3d> es;
    es.computeDirect(cov);
    const Vec3d v = es.eigenvectors().col(0);
    const double len = v.norm();
    if (!(len > 1e-12) || !std::isfinite(len)) return Vec3(0.0f, 0.0f, 1.0f);
    const Vec3d u = v / len;
    return Vec3(static_cast<float>(u.x()), static_cast<float>(u.y()), static_cast<float>(u.z()));
}

/** 解 6×6 线性方程（高斯消元 + 部分主元）；奇异返回 false。 */
bool solve6(double A[6][6], const double b[6], double x[6]) {
    double M[6][7];
    for (int r = 0; r < 6; ++r) {
        for (int c = 0; c < 6; ++c) M[r][c] = A[r][c];
        M[r][6] = b[r];
    }
    for (int col = 0; col < 6; ++col) {
        int piv = col;
        for (int r = col + 1; r < 6; ++r)
            if (std::fabs(M[r][col]) > std::fabs(M[piv][col])) piv = r;
        if (std::fabs(M[piv][col]) < 1e-14) return false;
        if (piv != col)
            for (int c = col; c < 7; ++c) std::swap(M[col][c], M[piv][c]);
        const double inv = 1.0 / M[col][col];
        for (int r = col + 1; r < 6; ++r) {
            const double f = M[r][col] * inv;
            if (f == 0.0) continue;
            for (int c = col; c < 7; ++c) M[r][c] -= f * M[col][c];
        }
    }
    for (int r = 5; r >= 0; --r) {
        double s = M[r][6];
        for (int c = r + 1; c < 6; ++c) s -= M[r][c] * x[c];
        x[r] = s / M[r][r];
        if (!std::isfinite(x[r])) return false;
    }
    return true;
}

/** 反向单调对数决策函数 Γ（逐字对应上游 get_layer_depth）。
 *  ρ 越高（越干净）→ 起始层越低（用到的级数越少）；ρ→0 最脏 → 从最高层 L 起步。 */
int layerDepth(double rho, int L, int nMin, double gamma) {
    L = std::clamp(L, 1, kMaxLevels);
    nMin = std::clamp(nMin, 1, L);
    if (!(rho > 0.0)) return L;
    const double g = std::max(gamma, 1e-6);
    const double lt = std::log(g * rho + 1.0) / std::log(g + 1.0);
    const double cont = static_cast<double>(L) - static_cast<double>(L - nMin) * lt;
    return std::clamp(static_cast<int>(std::lround(cont)), nMin, L);
}

/** 确定性最远点采样（起点 index 0，对应上游 random_start=False）。 */
std::vector<int> farthestPointSample(const std::vector<Vec3>& x, int m) {
    const int n = static_cast<int>(x.size());
    std::vector<int> sel;
    if (n <= 0 || m <= 0) return sel;
    m = std::min(m, n);
    sel.reserve(static_cast<size_t>(m));
    std::vector<float> d2(static_cast<size_t>(n), std::numeric_limits<float>::max());
    sel.push_back(0);
    for (int k = 1; k < m; ++k) {
        const Vec3& c = x[static_cast<size_t>(sel.back())];
        float best = -1.0f;
        int bi = -1;
        for (int i = 0; i < n; ++i) {
            const float dd = (x[static_cast<size_t>(i)] - c).squaredNorm();
            if (dd < d2[static_cast<size_t>(i)]) d2[static_cast<size_t>(i)] = dd;
            if (d2[static_cast<size_t>(i)] > best) {
                best = d2[static_cast<size_t>(i)];
                bi = i;
            }
        }
        if (bi < 0) break;
        sel.push_back(bi);
    }
    return sel;
}

/** 法向相似噪声判别器：每点由补丁内 k 近邻 PCA 估计法向，再对邻域法向对累加
 *  exp(−θ⁴/γ_ρ)（θ 为法向夹角），均值即 ρ∈(0,1]。邻域索引取自固定拓扑 nbr（行距 stride）。 */
double normalSimilarityRho(const std::vector<Vec3>& p, const std::vector<int>& nbr, int stride,
                           int discK, double gamma, std::vector<Vec3>& normals) {
    const int K = static_cast<int>(p.size());
    const int k = std::clamp(discK, 2, std::min(stride, K - 1));
    normals.assign(static_cast<size_t>(K), Vec3(0.0f, 0.0f, 1.0f));
    for (int i = 0; i < K; ++i) {
        const int* row = &nbr[static_cast<size_t>(i) * stride];
        Vec3 c = Vec3::Zero();
        for (int j = 0; j < k; ++j) c += p[static_cast<size_t>(row[j])];
        c /= static_cast<float>(k);
        Mat3d cov = Mat3d::Zero();
        for (int j = 0; j < k; ++j) {
            const Vec3 d = p[static_cast<size_t>(row[j])] - c;
            const Vec3d d3(d.x(), d.y(), d.z());
            cov.noalias() += d3 * d3.transpose();
        }
        normals[static_cast<size_t>(i)] = smallestEigenvector(cov);
    }
    double acc = 0.0;
    long long cnt = 0;
    for (int i = 0; i < K; ++i) {
        const int* row = &nbr[static_cast<size_t>(i) * stride];
        const Vec3& ni = normals[static_cast<size_t>(i)];
        for (int j = 0; j < k; ++j) {
            const Vec3& nj = normals[static_cast<size_t>(row[j])];
            double d = static_cast<double>(ni.dot(nj));
            if (d < 0.0) d = -d;  // 法向无朝向：取绝对值（等价于对齐符号）
            d = std::clamp(d, -1.0, 1.0);
            const double th = std::acos(d);
            const double t2 = th * th;
            acc += std::exp(-(t2 * t2) / gamma);
            ++cnt;
        }
    }
    return cnt > 0 ? acc / static_cast<double>(cnt) : 1.0;
}

/** 单级去噪算子：MLS 二次曲面（jet）局部拟合 + 沿法向投影，迭代 level 次。
 *  邻域 k_ℓ = stage_knn·1.5^(ℓ−1)（夹在 [8, min(stride, K−1, 96)]）。 */
void jetStage(std::vector<Vec3>& p, const std::vector<int>& nbr, int stride, int level,
              const DsNetParams& pr) {
    const int K = static_cast<int>(p.size());
    const int hi = std::min({stride, K - 1, kMaxNeighbors});
    if (K < 8 || hi < 4) return;
    int k = static_cast<int>(std::lround(static_cast<double>(pr.stageKnn) *
                                         std::pow(kStageGrowth, level - 1)));
    k = std::clamp(k, 4, hi);
    const double sigmaFrac = std::clamp(pr.kernelSigma, 0.25, 2.0);
    const int iters = std::clamp(level, 1, kMaxLevels);
    // 法向门控 + 色散阻尼（按本阶段起始坐标算一次，阶段内各迭代复用）：
    //  · gate：邻居法向与本点法向夹角越大权重越低 → 跨折痕/锐边不再互相平均；
    //  · damp：点周围法向色散越大（折痕、孔缘、离群点）位移整体越小 → 保边并抑制离群甩飞。
    std::vector<float> gate(static_cast<size_t>(K) * static_cast<size_t>(hi), 1.0f);
    std::vector<float> damp(static_cast<size_t>(K), 1.0f);
    {
        std::vector<Vec3> n0(static_cast<size_t>(K), Vec3(0.0f, 0.0f, 1.0f));
        const int kn = std::min({kGateKnn, hi, K - 1});
        for (int i = 0; i < K; ++i) {
            const int* row = &nbr[static_cast<size_t>(i) * stride];
            Vec3 c = Vec3::Zero();
            for (int j = 0; j < kn; ++j)
                c += p[static_cast<size_t>(row[j])];
            c /= static_cast<float>(kn);
            Mat3d cov = Mat3d::Zero();
            for (int j = 0; j < kn; ++j) {
                const Vec3 dv = p[static_cast<size_t>(row[j])] - c;
                const Vec3d d3(dv.x(), dv.y(), dv.z());
                cov.noalias() += d3 * d3.transpose();
            }
            n0[static_cast<size_t>(i)] = smallestEigenvector(cov);
        }
        for (int i = 0; i < K; ++i) {
            const int* row = &nbr[static_cast<size_t>(i) * stride];
            double dsum = 0.0;
            for (int j = 0; j < hi; ++j) {
                double d = static_cast<double>(n0[static_cast<size_t>(i)].dot(n0[static_cast<size_t>(row[j])]));
                if (d < 0.0) d = -d;
                d = std::clamp(d, -1.0, 1.0);
                const double ang = std::acos(d);
                gate[static_cast<size_t>(i) * static_cast<size_t>(hi) + static_cast<size_t>(j)] =
                    static_cast<float>(std::exp(-(ang * ang) / (2.0 * kGateSigma * kGateSigma)));
                if (j < kn) dsum += ang;
            }
            const double disp = dsum / static_cast<double>(kn);
            damp[static_cast<size_t>(i)] =
                static_cast<float>(std::exp(-(disp * disp) / (kDampSigma * kDampSigma)));
        }
    }
    std::vector<Vec3> next(static_cast<size_t>(K));
    for (int it = 0; it < iters; ++it) {
        next = p;
        for (int i = 0; i < K; ++i) {
            const int* row = &nbr[static_cast<size_t>(i) * stride];
            const Vec3& pi = p[static_cast<size_t>(i)];
            double d2[kMaxNeighbors];
            double maxD2 = 0.0;
            for (int j = 0; j < k; ++j) {
                const Vec3 dv = p[static_cast<size_t>(row[j])] - pi;
                d2[j] = static_cast<double>(dv.squaredNorm());
                if (d2[j] > maxD2) maxD2 = d2[j];
            }
            const double rk = std::sqrt(maxD2);
            if (!(rk > 1e-12)) continue;
            const double sig2 = (sigmaFrac * rk) * (sigmaFrac * rk);
            double w[kMaxNeighbors];
            double wsum = 0.0;
            for (int j = 0; j < k; ++j) {
                w[j] = std::exp(-d2[j] / (2.0 * sig2)) *
                       static_cast<double>(gate[static_cast<size_t>(i) * static_cast<size_t>(hi) +
                                                  static_cast<size_t>(j)]);
                wsum += w[j];
            }
            if (!(wsum > 1e-12)) continue;
            Vec3 c = Vec3::Zero();
            for (int j = 0; j < k; ++j) c += p[static_cast<size_t>(row[j])] * static_cast<float>(w[j]);
            c /= static_cast<float>(wsum);
            Mat3d cov = Mat3d::Zero();
            for (int j = 0; j < k; ++j) {
                const Vec3 dv = p[static_cast<size_t>(row[j])] - c;
                const Vec3d d3(dv.x(), dv.y(), dv.z());
                cov.noalias() += w[j] * (d3 * d3.transpose());
            }
            Eigen::SelfAdjointEigenSolver<Mat3d> es;
            es.computeDirect(cov);
            const Vec3d nrm = es.eigenvectors().col(0);
            const Vec3d e2 = es.eigenvectors().col(1);
            const Vec3d e1 = es.eigenvectors().col(2);
            const Vec3d pv(static_cast<double>(pi.x() - c.x()), static_cast<double>(pi.y() - c.y()),
                           static_cast<double>(pi.z() - c.z()));
            double s = pv.dot(nrm);
            Vec3d nn = nrm;
            if (s < 0.0) {
                nn = -nrm;
                s = -s;
            }
            double B[6][6] = {{0.0}};
            double rhs[6] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
            for (int j = 0; j < k; ++j) {
                const Vec3 dv = p[static_cast<size_t>(row[j])] - c;
                const Vec3d d3(static_cast<double>(dv.x()), static_cast<double>(dv.y()),
                               static_cast<double>(dv.z()));
                const double u = d3.dot(e1) / rk;
                const double v = d3.dot(e2) / rk;
                const double z = d3.dot(nn) / rk;
                const double a[6] = {u * u, u * v, v * v, u, v, 1.0};
                for (int m = 0; m < 6; ++m) {
                    const double wam = w[j] * a[m];
                    rhs[m] += wam * z;
                    for (int q = m; q < 6; ++q) B[m][q] += wam * a[q];
                }
            }
            for (int m = 0; m < 6; ++m)
                for (int q = 0; q < m; ++q) B[m][q] = B[q][m];
            const double tr = B[0][0] + B[2][2] + B[5][5];
            const double reg = kRidgeRel * std::max(tr, 1e-12);
            for (int m = 0; m < 6; ++m) B[m][m] += reg;
            double beta[6];
            if (!solve6(B, rhs, beta)) continue;
            const double ui = pv.dot(e1) / rk;
            const double vi = pv.dot(e2) / rk;
            const double wi = s / rk;
            // 支撑域守卫：点必须在邻域切向支撑内（ui,vi ≤ 1.5·rk），否则属于外插（离群点/锐边外）
            if (ui * ui + vi * vi > 2.25) continue;
            const double h = beta[0] * ui * ui + beta[1] * ui * vi + beta[2] * vi * vi +
                             beta[3] * ui + beta[4] * vi + beta[5];
            if (!std::isfinite(h)) continue;
            // 单步法向位移上限 0.35×rk：仅允许局部贴面修正，避免离群点/退化邻域被级联甩飞；
            // 再乘色散阻尼（折痕/孔缘/离群点附近法向色散大 → 基本不动，保边）
            const double lim = 0.35 * rk;
            const double dd = std::clamp((h - wi) * rk, -lim, lim) *
                              static_cast<double>(damp[static_cast<size_t>(i)]);
            const Vec3 np = pi + Vec3(static_cast<float>(nn.x() * dd), static_cast<float>(nn.y() * dd),
                                      static_cast<float>(nn.z() * dd));
            if (finite3(np)) next[static_cast<size_t>(i)] = np;
        }
        p.swap(next);
    }
}

}  // namespace

PcdvStatus runDsNet(const PcdvAlgoRequest* req, PcdvAlgoOutput& out, const DsNetParams& paramsIn,
                    DsNetStats* statsOut) {
    const uint64_t n = req->input.count;
    DsNetStats st;
    st.points = static_cast<int>(n);
    const auto flush = [&]() {
        if (st.patches > 0) {
            st.rhoMean = st.rhoSum / static_cast<double>(st.patches);
            st.stageMean = st.stageSum / static_cast<double>(st.patches);
        }
        if (statsOut) *statsOut = st;
    };

    if (!allocXyz(out, n)) return PCDV_ERR_EXEC_FAILED;
    for (uint64_t i = 0; i < n; ++i) {
        out.out_xyz[3 * i + 0] = req->input.xyz[3 * i + 0];
        out.out_xyz[3 * i + 1] = req->input.xyz[3 * i + 1];
        out.out_xyz[3 * i + 2] = req->input.xyz[3 * i + 2];
    }
    if (n < 8) {  // 点数过少：无补丁可建，原样返回（确定性恒等）
        reportProgress(req, 1.0, "dsnet-skip");
        flush();
        return PCDV_OK;
    }

    DsNetParams pr = paramsIn;
    pr.patchSize = std::clamp(pr.patchSize, 64, 8192);
    pr.seedK = std::clamp(pr.seedK, 1, 40);
    pr.numModules = std::clamp(pr.numModules, 1, kMaxLevels);
    pr.minDepth = std::clamp(pr.minDepth, 1, pr.numModules);
    pr.gamma = std::clamp(pr.gamma, 0.01, 2.0);
    pr.stageKnn = std::clamp(pr.stageKnn, 4, 64);
    pr.kernelSigma = std::clamp(pr.kernelSigma, 0.25, 2.0);

    // ---- 1. 单位球归一（上游 test.py NormalizeUnitSphere）----
    Vec3 lo(std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
            std::numeric_limits<float>::max());
    Vec3 hi(std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
            std::numeric_limits<float>::lowest());
    for (uint64_t i = 0; i < n; ++i) {
        const Vec3 p(req->input.xyz[3 * i + 0], req->input.xyz[3 * i + 1], req->input.xyz[3 * i + 2]);
        lo = lo.cwiseMin(p);
        hi = hi.cwiseMax(p);
    }
    const Vec3 center = (lo + hi) * 0.5f;
    double scale = 0.0;
    for (uint64_t i = 0; i < n; ++i) {
        const Vec3 p(req->input.xyz[3 * i + 0], req->input.xyz[3 * i + 1], req->input.xyz[3 * i + 2]);
        scale = std::max(scale, std::sqrt(static_cast<double>((p - center).squaredNorm())));
    }
    if (!(scale > 1e-12)) {  // 全体重合：无几何可去噪
        reportProgress(req, 1.0, "dsnet-degenerate");
        flush();
        return PCDV_OK;
    }
    st.scale = scale;
    const float invScale = static_cast<float>(1.0 / scale);
    std::vector<Vec3> X(static_cast<size_t>(n));
    for (uint64_t i = 0; i < n; ++i) {
        X[static_cast<size_t>(i)] =
            Vec3(req->input.xyz[3 * i + 0], req->input.xyz[3 * i + 1], req->input.xyz[3 * i + 2]) * invScale -
            Vec3(center.x() * invScale, center.y() * invScale, center.z() * invScale);
    }

    // ---- 2. 补丁规划：num_patches = max(1, seed_k·N/patch_size)，FPS 选种子 ----
    const int K = std::min<int>(pr.patchSize, static_cast<int>(n));
    int numPatches = static_cast<int>(std::floor(static_cast<double>(pr.seedK) *
                                                 static_cast<double>(n) / static_cast<double>(pr.patchSize)));
    numPatches = std::clamp(numPatches, 1, static_cast<int>(n));
    const std::vector<int> seeds = farthestPointSample(X, numPatches);
    numPatches = static_cast<int>(seeds.size());
    st.patches = numPatches;
    if (numPatches <= 0) {
        reportProgress(req, 1.0, "dsnet-skip");
        flush();
        return PCDV_OK;
    }

    pcdv::KdTree tree;
    tree.build(&X);
    std::vector<float> bestW(static_cast<size_t>(n), -1.0f);
    std::vector<int> bestPatch(static_cast<size_t>(n), -1);
    std::vector<int> bestSlot(static_cast<size_t>(n), 0);

    // 补丁半径（种子到第 K 近邻距离）中位数：用于限制稀疏/离群补丁的归一化权重，
    // 防止「孤立种子的大半径补丁」把附近表面点抢走（上游 PUNet 均匀密集采样无此问题）。
    std::vector<double> patchRadius(static_cast<size_t>(numPatches), 0.0);
    {
        std::vector<int> tmpIdx;
        std::vector<float> tmpD2;
        for (int p = 0; p < numPatches; ++p) {
            tree.knn(X[static_cast<size_t>(seeds[static_cast<size_t>(p)])], K, tmpIdx, tmpD2);
            if (!tmpD2.empty()) patchRadius[static_cast<size_t>(p)] = std::sqrt(static_cast<double>(tmpD2.back()));
        }
    }
    double medianRadius = 0.0;
    {
        std::vector<double> rs;
        rs.reserve(static_cast<size_t>(numPatches));
        for (double r : patchRadius)
            if (r > 1e-9) rs.push_back(r);
        if (!rs.empty()) {
            const size_t mid = rs.size() / 2;
            std::nth_element(rs.begin(), rs.begin() + static_cast<long long>(mid), rs.end());
            medianRadius = rs[mid];
        }
    }
    const double radiusCap = medianRadius > 1e-9 ? 2.0 * medianRadius : 0.0;

    int maxLevelK = pr.stageKnn;
    for (int l = 1; l < pr.numModules; ++l)
        maxLevelK = static_cast<int>(std::lround(static_cast<double>(maxLevelK) * kStageGrowth));
    const int kTopoCap = std::clamp(std::max(kDiscKnn, maxLevelK), 4, kMaxNeighbors);

    std::vector<std::vector<Vec3>> denoised(static_cast<size_t>(numPatches));
    std::vector<int> knnIdx, tmpIdx;
    std::vector<float> knnD2, tmpD2;
    std::vector<Vec3> local, normals;
    std::vector<int> nbr;

    auto statsCancel = [&]() {
        flush();
        return PCDV_ERR_ABORTED;
    };

    for (int p = 0; p < numPatches; ++p) {
        if (cancelled(req)) return statsCancel();
        if ((p & 3) == 0)
            reportProgress(req, 0.02 + 0.96 * static_cast<double>(p) / static_cast<double>(numPatches),
                           "dsnet-patch");
        const Vec3 seedPos = X[static_cast<size_t>(seeds[static_cast<size_t>(p)])];
        tree.knn(seedPos, K, knnIdx, knnD2);
        const int kk = static_cast<int>(knnIdx.size());
        if (kk < 3) continue;

        // 2.1 补丁中心化 + 拼接权重（归一化距离 → exp(−d_norm)，逐原始点取最大）
        local.resize(static_cast<size_t>(kk));
        const double dmax = std::sqrt(static_cast<double>(knnD2.back()));
        double denom = dmax > 1e-12 ? dmax : 1.0;
        if (radiusCap > 0.0) denom = std::min(denom, radiusCap);  // 稀疏/离群补丁降权
        for (int s = 0; s < kk; ++s) {
            const int gi = knnIdx[static_cast<size_t>(s)];
            local[static_cast<size_t>(s)] = X[static_cast<size_t>(gi)] - seedPos;
            const double w = std::exp(-std::sqrt(static_cast<double>(knnD2[static_cast<size_t>(s)])) / denom);
            if (w > static_cast<double>(bestW[static_cast<size_t>(gi)])) {
                bestW[static_cast<size_t>(gi)] = static_cast<float>(w);
                bestPatch[static_cast<size_t>(gi)] = p;
                bestSlot[static_cast<size_t>(gi)] = s;
            }
        }

        // 2.2 补丁内 kNN 拓扑（一次性建好，路由过程中复用；排除自身）
        const int kTopo = std::min(kk - 1, kTopoCap);
        if (kTopo < 3) continue;
        pcdv::KdTree ptree;
        ptree.build(&local);
        nbr.assign(static_cast<size_t>(kk) * static_cast<size_t>(kTopo), 0);
        for (int i = 0; i < kk; ++i) {
            ptree.knn(local[static_cast<size_t>(i)], std::min(kk, kTopo + 1), tmpIdx, tmpD2);
            int w = 0;
            int last = i;
            for (size_t t = 0; t < tmpIdx.size() && w < kTopo; ++t) {
                const int j = tmpIdx[t];
                if (j == i) continue;
                nbr[static_cast<size_t>(i) * static_cast<size_t>(kTopo) + static_cast<size_t>(w)] = j;
                last = j;
                ++w;
            }
            while (w < kTopo) {  // 极端重复点导致邻居不足：补末位有效邻居
                nbr[static_cast<size_t>(i) * static_cast<size_t>(kTopo) + static_cast<size_t>(w)] = last;
                ++w;
            }
        }

        // ---- 3. 初始 ρ → 反向单调对数决策得到起始层 ----
        const double rho0 = normalSimilarityRho(local, nbr, kTopo, kDiscKnn, kDiscGamma, normals);
        int layer = layerDepth(rho0, pr.numModules, pr.minDepth, pr.gamma);
        st.hist[std::clamp(layer, 1, kMaxLevels)]++;
        st.rhoSum += rho0;

        // ---- 4. 逐级下降（每级后重算 ρ 并按 Γ(ρ, ℓ−1) 判定下一层，允许跨级跳过）----
        int used = 0;
        int guard = 0;
        while (layer >= 1 && guard++ <= kMaxLevels + 1) {
            jetStage(local, nbr, kTopo, layer, pr);
            ++used;
            if (layer == 1) break;
            const double rho = normalSimilarityRho(local, nbr, kTopo, kDiscKnn, kDiscGamma, normals);
            int next = layerDepth(rho, layer - 1, pr.minDepth, pr.gamma);
            next = std::min(next, layer - 1);
            if (next < 1) break;
            if (next < layer - 1) st.skipped += (layer - 1 - next);
            layer = next;
        }
        st.stageSum += used;

        // 回写补丁（归一化坐标）
        std::vector<Vec3>& dp = denoised[static_cast<size_t>(p)];
        dp.resize(static_cast<size_t>(kk));
        for (int s = 0; s < kk; ++s)
            dp[static_cast<size_t>(s)] = local[static_cast<size_t>(s)] + seedPos;
    }

    // ---- 5. 指数权补丁拼接 + 反归一化 ----
    for (uint64_t i = 0; i < n; ++i) {
        const int bp = bestPatch[static_cast<size_t>(i)];
        if (bp < 0 || bp >= numPatches) continue;  // 未被任何补丁覆盖：保留原始点
        const std::vector<Vec3>& dp = denoised[static_cast<size_t>(bp)];
        const int slot = bestSlot[static_cast<size_t>(i)];
        if (slot < 0 || static_cast<size_t>(slot) >= dp.size()) continue;
        const Vec3 v = dp[static_cast<size_t>(slot)] * static_cast<float>(scale) + center;
        if (!finite3(v)) continue;
        out.out_xyz[3 * i + 0] = v.x();
        out.out_xyz[3 * i + 1] = v.y();
        out.out_xyz[3 * i + 2] = v.z();
    }
    reportProgress(req, 1.0, "dsnet-done");
    flush();
    return PCDV_OK;
}

}  // namespace pcdv::algo
