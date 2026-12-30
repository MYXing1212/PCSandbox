/**
 * PrimitiveFit.cpp — 几何基元拟合（纯 CPU、确定性种子）：
 *  1) 平面 RANSAC：自适应迭代预算 + 局部二维支撑校验（剔除沿细带/细环分布的退化"平面"）；
 *  2) 圆柱/圆孔 RANSAC：法向引导三点假设（kNN 邻域局部采样 + 全局采样交替）→ LM 6 参几何最小二乘
 *     精修至内点集稳定 → 全点法向-径向一致性 / 邻域支撑 / 弧长 / 厚度校验 → 同轴去重 → 孔特征判定；
 *  3) 球面 Kasa 最小二乘；
 *  4) 冗余平面剔除（内点被已接受圆柱/球面覆盖的相切近似平面）→ 输出标签与残差。
 */

#include "PrimitiveFit.h"

#include "../../common/KdTree.h"

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <limits>

namespace pcdv::algo {
namespace {

struct Rng {
    uint32_t s = 0x9E3779B9u;
    uint32_t next() {
        s = s * 1664525u + 1013904223u;
        return s >> 8;
    }
};

void cylinderBasis(const Eigen::Vector3f& axis, Eigen::Vector3f& e1, Eigen::Vector3f& e2) {
    const Eigen::Vector3f ref =
        std::fabs(axis.x()) < 0.9f ? Eigen::Vector3f::UnitX() : Eigen::Vector3f::UnitY();
    e1 = axis.cross(ref).normalized();
    e2 = axis.cross(e1).normalized();
}

/** 2D Kasa 圆最小二乘：u²+v² = A·u + B·v + C，返回中心与半径；失败返回 false。 */
bool kasaCircle2D(const std::vector<double>& us, const std::vector<double>& vs, double& cx,
                  double& cy, double& r) {
    Eigen::Matrix3d M = Eigen::Matrix3d::Zero();
    Eigen::Vector3d b = Eigen::Vector3d::Zero();
    for (size_t i = 0; i < us.size(); ++i) {
        const double u = us[i], v = vs[i];
        const double q = u * u + v * v;
        Eigen::Vector3d row(u, v, 1.0);
        M += row * row.transpose();
        b += row * q;
    }
    Eigen::FullPivLU<Eigen::Matrix3d> lu(M);
    if (!lu.isInvertible()) return false;
    const Eigen::Vector3d sol = lu.solve(b);
    cx = sol.x() * 0.5;
    cy = sol.y() * 0.5;
    const double r2 = sol.z() + cx * cx + cy * cy;
    if (!(r2 > 0.0)) return false;
    r = std::sqrt(r2);
    return std::isfinite(r);
}

/** 2D 几何圆最小二乘（Gauss-Newton，Kasa 作初值）：min Σ (√((u−cx)²+(v−cy)²) − r)²。
 *  相比纯代数 Kasa，几何拟合对局部弧段/偏心初值不产生系统偏移（半径与圆心无偏）。 */
bool fitCircle2D(const std::vector<double>& us, const std::vector<double>& vs, double& cx,
                 double& cy, double& r) {
    if (!kasaCircle2D(us, vs, cx, cy, r)) return false;
    const size_t cnt = us.size();
    for (int it = 0; it < 8; ++it) {
        Eigen::Matrix3d JtJ = Eigen::Matrix3d::Zero();
        Eigen::Vector3d Jtf = Eigen::Vector3d::Zero();
        for (size_t i = 0; i < cnt; ++i) {
            const double dx = us[i] - cx, dy = vs[i] - cy;
            const double d = std::sqrt(dx * dx + dy * dy);
            if (d < 1e-12) continue;
            const double f = d - r;
            Eigen::Vector3d row(-dx / d, -dy / d, -1.0);  // ∂f/∂(cx,cy,r)
            JtJ += row * row.transpose();
            Jtf += row * f;
        }
        Eigen::FullPivLU<Eigen::Matrix3d> lu(JtJ);
        if (!lu.isInvertible()) break;
        const Eigen::Vector3d step = -lu.solve(Jtf);
        if (!step.allFinite()) break;
        cx += step.x();
        cy += step.y();
        r += step.z();
        if (step.norm() < 1e-7) break;
    }
    return std::isfinite(cx) && std::isfinite(cy) && std::isfinite(r) && r > 0.0;
}

/** 孔/内孔判定：柱内无实体点，且柱外邻近材料在周向 ≥9/12 扇区包围（凸圆角/外圆柱不算孔）。 */
bool detectHole(const std::vector<Eigen::Vector3f>& pts, const CylinderModel& m,
                const std::vector<int>& inliers, float dThr) {
    const float R = m.radius;
    if (!(R > 0.0f) || inliers.empty()) return false;
    Eigen::Vector3f e1, e2;
    cylinderBasis(m.axis, e1, e2);
    float t0 = std::numeric_limits<float>::max();
    float t1 = -std::numeric_limits<float>::max();
    for (int idx : inliers) {
        const float t = (pts[static_cast<size_t>(idx)] - m.center).dot(m.axis);
        t0 = std::min(t0, t);
        t1 = std::max(t1, t);
    }
    const float pad = 0.6f * R + 2.0f * dThr;
    const float tMin = t0 - pad, tMax = t1 + pad;
    const float rIn = R - 2.0f * dThr;
    const float rOutLo = R + 2.0f * dThr;
    const float rOutHi = R + 1.5f * R + 2.0f * dThr;
    int inside = 0;
    int outside = 0;
    bool sector[12] = {false};
    for (const auto& p : pts) {
        const Eigen::Vector3f w = p - m.center;
        const float t = w.dot(m.axis);
        if (t < tMin || t > tMax) continue;
        const Eigen::Vector3f wperp = w - m.axis * t;
        const float rho = wperp.norm();
        if (rho < rIn) {
            ++inside;
        } else if (rho > rOutLo && rho <= rOutHi) {
            ++outside;
            const float ang = std::atan2(wperp.dot(e2), wperp.dot(e1));
            int s = static_cast<int>((ang + 3.14159265358979f) / (2.0f * 3.14159265358979f) * 12.0f);
            s = std::max(0, std::min(11, s));
            sector[s] = true;
        }
    }
    int occupied = 0;
    for (bool b : sector) if (b) ++occupied;
    const int insideAllow = 1 + static_cast<int>(inliers.size()) / 100;
    return inside <= insideAllow && outside > 0 && occupied >= 9;
}

/** 圆柱假设的周向覆盖弧长（弧度）：2π − 相邻方位角最大缺口（角度排序后）。
 *  平面残片拟合出的大半径"圆柱"只覆盖极短弧段，借此与真实圆柱/圆孔/圆角区分。 */
float cylinderArcSpan(std::vector<float>& angles) {
    if (angles.size() < 2) return 0.0f;
    std::sort(angles.begin(), angles.end());
    const float kTwoPi = 2.0f * 3.14159265358979f;
    float maxGap = angles.front() + kTwoPi - angles.back();
    for (size_t i = 1; i < angles.size(); ++i) {
        maxGap = std::max(maxGap, angles[i] - angles[i - 1]);
    }
    return std::max(0.0f, kTwoPi - maxGap);
}

constexpr float kMinCylinderArcSpan = 0.5235988f;  // 30°：小于此弧长不算圆柱特征

/** 自适应 RANSAC 迭代预算（三点假设）：按当前最优内点率 w 估计达到置信度所需次数，
 *  返回值夹在 [minIters, kAdaptiveIterCap]。sampleFactor 为有效采样概率折扣（如局部/全局混合取 0.5）。 */
constexpr double kRansacConfidence = 0.995;
constexpr int kAdaptiveIterCap = 2500;
int adaptiveRansacNeed(int bestCnt, int m, int minIters, double sampleFactor = 1.0) {
    if (bestCnt <= 0 || m <= 0) return minIters;
    const double w = static_cast<double>(bestCnt) / static_cast<double>(m);
    const double p = sampleFactor * w * w * w;
    if (!(p > 0.0)) return minIters;
    if (p >= 1.0) return minIters;
    const double n = std::log(1.0 - kRansacConfidence) / std::log(1.0 - p);
    if (!(n > 0.0)) return minIters;
    const double capped = std::min<double>(kAdaptiveIterCap, std::ceil(n));
    return std::max(minIters, static_cast<int>(capped));
}

}  // namespace

std::vector<Eigen::Vector3f> estimatePcaNormals(const std::vector<Eigen::Vector3f>& pts, int k) {
    const size_t n = pts.size();
    std::vector<Eigen::Vector3f> normals(n, Eigen::Vector3f::Zero());
    if (n < 4) return normals;
    pcdv::KdTree tree;
    tree.build(&pts);
    const int kk = std::max(4, k);
    std::vector<int> idx;
    std::vector<float> d2;
    for (size_t i = 0; i < n; ++i) {
        tree.knn(pts[i], kk + 1, idx, d2);
        Eigen::Vector3f mean = Eigen::Vector3f::Zero();
        int cnt = 0;
        for (size_t j = 0; j < idx.size(); ++j) {
            if (idx[j] == static_cast<int>(i)) continue;
            mean += pts[static_cast<size_t>(idx[j])];
            ++cnt;
        }
        if (cnt < 3) continue;
        mean /= static_cast<float>(cnt);
        Eigen::Matrix3f cov = Eigen::Matrix3f::Zero();
        for (size_t j = 0; j < idx.size(); ++j) {
            if (idx[j] == static_cast<int>(i)) continue;
            const Eigen::Vector3f d = pts[static_cast<size_t>(idx[j])] - mean;
            cov += d * d.transpose();
        }
        Eigen::SelfAdjointEigenSolver<Eigen::Matrix3f> eig(cov);
        if (eig.info() != Eigen::Success) continue;
        Eigen::Vector3f nrm = eig.eigenvectors().col(0);
        const float len = nrm.norm();
        if (len > 1e-9f) normals[i] = nrm / len;
    }
    return normals;
}

PrimitiveFitResult fitPrimitives(const std::vector<Eigen::Vector3f>& pts,
                                 const PrimitiveFitOptions& opts, const FitProgressFn& progress,
                                 const FitCancelFn& cancelled) {
    PrimitiveFitResult res;
    const size_t n = pts.size();
    res.labels.assign(n, 0);
    res.residual.assign(n, 0.0f);
    if (n < 4) return res;

    const int maxP = std::max(1, std::min(opts.maxPlanes, 16));
    const int maxC = std::max(0, std::min(opts.maxCylinders, 16));
    const int maxS = std::max(0, std::min(opts.maxSpheres, 2));
    const float dThr =
        static_cast<float>(opts.distanceThreshold > 1e-5 ? opts.distanceThreshold : 1e-5);
    const int minIn = std::max(3, opts.minInliers);
    const int iters = std::max(1, std::min(opts.iterations, 5000));
    const double rMin = std::max(1e-3, opts.minRadius);
    const double rMax = opts.maxRadius > rMin ? opts.maxRadius : 1e9;

    std::vector<int> remain(n);
    for (size_t i = 0; i < n; ++i) remain[i] = static_cast<int>(i);
    auto relProg = [&](double f, const char* stage) {
        if (progress) progress(f, stage);
    };
    auto isCancelled = [&]() { return cancelled && cancelled(); };

    // 局部 kNN 邻域表（平面局部二维支撑校验 + 圆柱邻域采样共用）
    std::vector<std::vector<int>> localNbr(n);
    {
        pcdv::KdTree tree;
        tree.build(&pts);
        std::vector<int> idx;
        std::vector<float> d2;
        const int kLocal = static_cast<int>(std::min<size_t>(25, pts.size()));
        for (size_t i = 0; i < n; ++i) {
            tree.knn(pts[i], kLocal, idx, d2);
            localNbr[i].reserve(idx.size());
            for (int nb : idx) {
                if (nb >= 0) localNbr[i].push_back(nb);
            }
        }
    }

    // 平面局部二维支撑校验：抽样内点，取其 kNN 邻域内同平面内点做面内 2D PCA。真实平面片在局部
    // 是二维铺开的；内点若沿一条细带/细环分布（如焊缝顶部窄环带被当成平面），次要标准差远小于
    // 阈值 → 视为退化平面假设剔除。
    const float minPlaneLocalWidth = 7.0f * dThr;
    std::vector<uint8_t> inlMark(n, 0);
    auto planeHasArea = [&](const std::vector<int>& inl, const Eigen::Vector3f& nrm) -> bool {
        if (inl.size() < 8) return true;
        Eigen::Vector3f e1, e2;
        cylinderBasis(nrm, e1, e2);
        std::fill(inlMark.begin(), inlMark.end(), static_cast<uint8_t>(0));
        for (int idx : inl) inlMark[static_cast<size_t>(idx)] = 1;
        const size_t step = std::max<size_t>(1, inl.size() / 64);
        std::vector<float> minors;
        for (size_t t = 0; t < inl.size(); t += step) {
            const int c = inl[t];
            double mu = 0.0, mv = 0.0;
            int k = 0;
            for (int nb : localNbr[static_cast<size_t>(c)]) {
                if (!inlMark[static_cast<size_t>(nb)]) continue;
                mu += static_cast<double>(pts[static_cast<size_t>(nb)].dot(e1));
                mv += static_cast<double>(pts[static_cast<size_t>(nb)].dot(e2));
                ++k;
            }
            if (k < 5) continue;
            mu /= k;
            mv /= k;
            double suu = 0.0, svv = 0.0, suv = 0.0;
            for (int nb : localNbr[static_cast<size_t>(c)]) {
                if (!inlMark[static_cast<size_t>(nb)]) continue;
                const double u = static_cast<double>(pts[static_cast<size_t>(nb)].dot(e1)) - mu;
                const double v = static_cast<double>(pts[static_cast<size_t>(nb)].dot(e2)) - mv;
                suu += u * u;
                svv += v * v;
                suv += u * v;
            }
            suu /= k;
            svv /= k;
            suv /= k;
            const double tr = 0.5 * (suu + svv);
            const double disc =
                std::sqrt(std::max(0.0, 0.25 * (suu - svv) * (suu - svv) + suv * suv));
            minors.push_back(static_cast<float>(std::sqrt(std::max(tr - disc, 0.0))));
        }
        if (minors.empty()) return true;
        const size_t mid = minors.size() / 2;
        std::nth_element(minors.begin(), minors.begin() + static_cast<std::ptrdiff_t>(mid),
                         minors.end());
        return minors[mid] >= minPlaneLocalWidth;
    };

    // ---------- 1) 平面 RANSAC（同种子同采样顺序；迭代预算按最优内点率自适应放大） ----------
    Rng rng;
    rng.s = 0x1234567u;
    int planes = 0;
    std::vector<float> rx, ry, rz;
    for (int p = 0; p < maxP && remain.size() >= static_cast<size_t>(minIn); ++p) {
        const size_t m = remain.size();
        rx.resize(m);
        ry.resize(m);
        rz.resize(m);
        for (size_t k = 0; k < m; ++k) {
            const Eigen::Vector3f& q = pts[static_cast<size_t>(remain[k])];
            rx[k] = q.x();
            ry[k] = q.y();
            rz[k] = q.z();
        }
        Eigen::Vector3f bestN = Eigen::Vector3f::Zero();
        float bestD = 0.0f;
        int bestCnt = 0;
        int need = iters;
        for (int it = 0; it < need; ++it) {
            if ((it & 127) == 0 && isCancelled()) return res;
            const size_t i0 = rng.next() % m;
            const size_t i1 = rng.next() % m;
            const size_t i2 = rng.next() % m;
            if (i0 == i1 || i0 == i2 || i1 == i2) continue;
            const float ax = rx[i0], ay = ry[i0], az = rz[i0];
            const float ux = rx[i1] - ax, uy = ry[i1] - ay, uz = rz[i1] - az;
            const float vx = rx[i2] - ax, vy = ry[i2] - ay, vz = rz[i2] - az;
            float nx = uy * vz - uz * vy;
            float ny = uz * vx - ux * vz;
            float nz = ux * vy - uy * vx;
            const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (len < 1e-9f) continue;
            nx /= len;
            ny /= len;
            nz /= len;
            const float d0 = nx * ax + ny * ay + nz * az;
            int cnt = 0;
            for (size_t k = 0; k < m; ++k) {
                const float dist = rx[k] * nx + ry[k] * ny + rz[k] * nz - d0;
                if (dist <= dThr && dist >= -dThr) ++cnt;
            }
            if (cnt > bestCnt) {
                std::vector<int> cand;
                cand.reserve(cnt);
                for (size_t k = 0; k < m; ++k) {
                    const float dist = rx[k] * nx + ry[k] * ny + rz[k] * nz - d0;
                    if (dist <= dThr && dist >= -dThr) cand.push_back(remain[k]);
                }
                if (!planeHasArea(cand, Eigen::Vector3f(nx, ny, nz))) continue;
                bestCnt = cnt;
                bestN = Eigen::Vector3f(nx, ny, nz);
                bestD = d0;
                need = adaptiveRansacNeed(bestCnt, static_cast<int>(m), iters);
            }
        }
        if (bestCnt < minIn || bestN.squaredNorm() < 0.5f) break;

        ++planes;
        PlaneModel pm;
        pm.n = bestN;
        pm.d = bestD;
        res.planes.push_back(pm);
        std::vector<int> nextRemain;
        nextRemain.reserve(remain.size());
        for (int idx : remain) {
            const float dist = std::fabs(pts[static_cast<size_t>(idx)].dot(bestN) - bestD);
            if (dist <= dThr) {
                res.labels[static_cast<size_t>(idx)] = static_cast<uint8_t>(planes);
                res.residual[static_cast<size_t>(idx)] = dist;
            } else {
                nextRemain.push_back(idx);
            }
        }
        remain.swap(nextRemain);
        relProg(0.55 * static_cast<double>(p + 1) / static_cast<double>(maxP + 1), "primitive-plane");
    }

    // ---------- 2) 圆柱/圆孔 RANSAC（法向引导三点假设：局部邻域 + 全局交替采样 → LM 精修 → 全点校验） ----------
    std::vector<std::vector<int>> cylInliers;
    if (maxC > 0 && remain.size() >= static_cast<size_t>(minIn)) {
        // 法向只在 remain（非平面点）集合内取邻域估计：薄壁件（如 2mm 钣金孔壁）若用全点
        // kNN，孔壁点邻域会混入大量板面点，PCA 法向被拉向板面法向（|n·径向| p10≈0.13、
        // |n0×n1| 中位数 0.081 < 0.21），轴线假设 100% 被拒 → 圆柱/圆孔永远检不出。
        // 板面点已随平面阶段移出 remain，remain 内的孔壁邻域即为干净的径向法向。
        std::vector<Eigen::Vector3f> normals(pts.size(), Eigen::Vector3f::Zero());
        {
            std::vector<Eigen::Vector3f> rpts;
            rpts.reserve(remain.size());
            for (int idx : remain) rpts.push_back(pts[static_cast<size_t>(idx)]);
            const std::vector<Eigen::Vector3f> refNormals =
                estimatePcaNormals(rpts, std::max(6, opts.normalK));
            for (size_t k = 0; k < remain.size(); ++k)
                normals[static_cast<size_t>(remain[k])] = refNormals[k];
        }
        // 局部采样邻域表 localNbr（见上）：圆柱/圆孔是局部特征，三点假设从种子点的 kNN 邻域内抽取；
        // 均匀全局抽样在大点云上几乎抽不到同一个圆孔上的三点（如支架 12 孔只占剩余点 ~1.5%）。
        std::vector<uint8_t> inRemain(pts.size(), 0);
        Rng crng;
        crng.s = 0x51ED270Bu;

        struct CylHypothesis {
            Eigen::Vector3f axis = Eigen::Vector3f::Zero();
            Eigen::Vector3f center = Eigen::Vector3f::Zero();
            double radius = 0.0;
            int cnt = 0;
        };

        for (int c = 0; c < maxC && remain.size() >= static_cast<size_t>(minIn); ++c) {
            if (isCancelled()) return res;
            std::fill(inRemain.begin(), inRemain.end(), static_cast<uint8_t>(0));
            for (int idx : remain) inRemain[static_cast<size_t>(idx)] = 1;
            const size_t m = remain.size();
            rx.resize(m);
            ry.resize(m);
            rz.resize(m);
            for (size_t k = 0; k < m; ++k) {
                const Eigen::Vector3f& q = pts[static_cast<size_t>(remain[k])];
                rx[k] = q.x();
                ry[k] = q.y();
                rz[k] = q.z();
            }
            // 内点计数（避免 sqrt：比较 |w⊥|² 与 (r±thr)² 区间）。
            auto countInliers = [&](const Eigen::Vector3f& axis, const Eigen::Vector3f& center,
                                    double radius, float thr) -> int {
                const float rf = static_cast<float>(radius);
                const float lo = rf - thr;
                const float hi = rf + thr;
                const float lo2 = lo > 0.0f ? lo * lo : 0.0f;
                const float hi2 = hi * hi;
                const float ax = axis.x(), ay = axis.y(), az = axis.z();
                const float cx = center.x(), cy = center.y(), cz = center.z();
                int cnt = 0;
                for (size_t k = 0; k < m; ++k) {
                    const float wx = rx[k] - cx, wy = ry[k] - cy, wz = rz[k] - cz;
                    const float t = wx * ax + wy * ay + wz * az;
                    const float rp2 = wx * wx + wy * wy + wz * wz - t * t;
                    if (rp2 >= lo2 && rp2 <= hi2) ++cnt;
                }
                return cnt;
            };
            // 内点周向覆盖弧长。
            auto inlierArcSpan = [&](const Eigen::Vector3f& axis, const Eigen::Vector3f& center,
                                     double radius, float thr) -> float {
                Eigen::Vector3f e1, e2;
                cylinderBasis(axis, e1, e2);
                const float rf = static_cast<float>(radius);
                const float lo = rf - thr, hi = rf + thr;
                const float lo2 = lo > 0.0f ? lo * lo : 0.0f;
                const float hi2 = hi * hi;
                const float ax = axis.x(), ay = axis.y(), az = axis.z();
                const float cx = center.x(), cy = center.y(), cz = center.z();
                std::vector<float> angs;
                for (size_t k = 0; k < m; ++k) {
                    const float wx = rx[k] - cx, wy = ry[k] - cy, wz = rz[k] - cz;
                    const float t = wx * ax + wy * ay + wz * az;
                    const float rp2 = wx * wx + wy * wy + wz * wz - t * t;
                    if (rp2 < lo2 || rp2 > hi2) continue;
                    const float px = wx - ax * t, py = wy - ay * t, pz = wz - az * t;
                    angs.push_back(std::atan2(px * e2.x() + py * e2.y() + pz * e2.z(),
                                              px * e1.x() + py * e1.y() + pz * e1.z()));
                }
                return cylinderArcSpan(angs);
            };
            // 内点云厚度：内点过质心最佳拟合平面的最小主成分标准差。平面残片上拟合出的"圆柱"
            // 内点共面（厚度 ≈ 噪声，< 0.7·dThr），真实圆柱/圆孔/圆角内点在弧向上有可测量厚度。
            auto inlierThickness = [&](const Eigen::Vector3f& axis, const Eigen::Vector3f& center,
                                       double radius, float thr) -> float {
                const float rf = static_cast<float>(radius);
                const float lo = rf - thr, hi = rf + thr;
                const float lo2 = lo > 0.0f ? lo * lo : 0.0f;
                const float hi2 = hi * hi;
                const float ax = axis.x(), ay = axis.y(), az = axis.z();
                const float cx = center.x(), cy = center.y(), cz = center.z();
                Eigen::Vector3d mean = Eigen::Vector3d::Zero();
                std::vector<Eigen::Vector3f> S;
                for (size_t k = 0; k < m; ++k) {
                    const float wx = rx[k] - cx, wy = ry[k] - cy, wz = rz[k] - cz;
                    const float t = wx * ax + wy * ay + wz * az;
                    const float rp2 = wx * wx + wy * wy + wz * wz - t * t;
                    if (rp2 < lo2 || rp2 > hi2) continue;
                    S.emplace_back(rx[k], ry[k], rz[k]);
                    mean += S.back().cast<double>();
                }
                if (S.size() < 3) return 0.0f;
                mean /= static_cast<double>(S.size());
                Eigen::Matrix3d cov = Eigen::Matrix3d::Zero();
                for (const auto& q : S) {
                    const Eigen::Vector3d dq = q.cast<double>() - mean;
                    cov += dq * dq.transpose();
                }
                Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> eig(cov);
                if (eig.info() != Eigen::Success) return 0.0f;
                const double lam = std::max(0.0, eig.eigenvalues()(0));
                return static_cast<float>(std::sqrt(lam / static_cast<double>(S.size())));
            };
            // 圆柱几何最小二乘（Levenberg-Marquardt）：固定内点集上优化 [轴向切向 2 + 圆心 3 + 半径 1]，
            // 残差 f_i = ρ_i − R（点到轴线的垂直距离减半径）。轴用切向基扰动再归一化，Huber 无、纯平方误差。
            // 相比"内点法向散布定轴"（对长圆柱/小孔的病态条件数下倾角误差可达 1e-3 rad），
            // 几何 LS 由全部内点约束轴线与截面圆，倾角/圆心无偏且对小孔/长管统一适用。
            auto refineCylinderLS = [&](Eigen::Vector3f& axis, Eigen::Vector3f& center, double& radius,
                                        const std::vector<int>& S) -> bool {
                if (S.size() < 6) return false;
                auto costOf = [&](const Eigen::Vector3f& a, const Eigen::Vector3f& c, double R) {
                    double cost = 0.0;
                    for (int id : S) {
                        const Eigen::Vector3f w = pts[static_cast<size_t>(id)] - c;
                        const float t = w.dot(a);
                        const Eigen::Vector3f wp = w - a * t;
                        const double f = static_cast<double>(wp.norm()) - R;
                        cost += f * f;
                    }
                    return cost;
                };
                double cost = costOf(axis, center, radius);
                for (int it = 0; it < 15; ++it) {
                    Eigen::Vector3f g1, g2;
                    cylinderBasis(axis, g1, g2);
                    Eigen::Matrix<double, 6, 6> JtJ = Eigen::Matrix<double, 6, 6>::Zero();
                    Eigen::Matrix<double, 6, 1> Jtf = Eigen::Matrix<double, 6, 1>::Zero();
                    for (int id : S) {
                        const Eigen::Vector3f w = pts[static_cast<size_t>(id)] - center;
                        const float t = w.dot(axis);
                        const Eigen::Vector3f wp = w - axis * t;
                        const float rho = wp.norm();
                        if (rho < 1e-6f) continue;
                        const Eigen::Vector3f u = wp / rho;
                        Eigen::Matrix<double, 6, 1> J;
                        J(0) = -static_cast<double>(t) * static_cast<double>(u.dot(g1));
                        J(1) = -static_cast<double>(t) * static_cast<double>(u.dot(g2));
                        J(2) = -static_cast<double>(u.x());
                        J(3) = -static_cast<double>(u.y());
                        J(4) = -static_cast<double>(u.z());
                        J(5) = -1.0;
                        JtJ += J * J.transpose();
                        Jtf += J * (static_cast<double>(rho) - radius);
                    }
                    const double tr = JtJ.trace() / 6.0 + 1e-12;
                    double lambda = 1e-4;
                    bool improved = false;
                    Eigen::Vector3f a2 = axis, c2 = center;
                    double r2 = radius, cost2 = cost, stepNorm = 0.0;
                    for (int tries = 0; tries < 8; ++tries) {
                        Eigen::Matrix<double, 6, 6> A = JtJ;
                        for (int d = 0; d < 6; ++d) A(d, d) += lambda * tr;
                        Eigen::FullPivLU<Eigen::Matrix<double, 6, 6>> lu(A);
                        if (!lu.isInvertible()) {
                            lambda *= 10.0;
                            continue;
                        }
                        const Eigen::Matrix<double, 6, 1> delta = -lu.solve(Jtf);
                        if (!delta.allFinite()) {
                            lambda *= 10.0;
                            continue;
                        }
                        Eigen::Vector3f an = axis + g1 * static_cast<float>(delta(0)) +
                                             g2 * static_cast<float>(delta(1));
                        if (an.squaredNorm() < 0.25f) {
                            lambda *= 10.0;
                            continue;
                        }
                        an.normalize();
                        const Eigen::Vector3f cn =
                            center + Eigen::Vector3f(static_cast<float>(delta(2)),
                                                     static_cast<float>(delta(3)),
                                                     static_cast<float>(delta(4)));
                        const double rn = radius + delta(5);
                        if (!(rn >= rMin && rn <= rMax)) {
                            lambda *= 10.0;
                            continue;
                        }
                        const double cst = costOf(an, cn, rn);
                        if (cst <= cost) {
                            a2 = an;
                            c2 = cn;
                            r2 = rn;
                            cost2 = cst;
                            stepNorm = delta.norm();
                            improved = true;
                            break;
                        }
                        lambda *= 10.0;
                    }
                    if (!improved) break;
                    axis = a2;
                    // 规范圆心：去掉沿轴分量（同一轴线的不同表示不改变任何几何量，输出表示稳定）。
                    center = c2 - axis * c2.dot(axis);
                    radius = r2;
                    const double dec = cost - cost2;
                    cost = cost2;
                    if (stepNorm < 1e-7 || dec <= 1e-13 * (cost + 1e-13)) break;
                }
                return std::isfinite(radius) && radius > 0.0;
            };
            // 精修：按当前模型取内点 → 几何 LS 重估轴线/圆心/半径 → 重计内点（不劣化才采纳），
            // 迭代至内点集稳定（截断内点集下每轮只推进一部分，偏心初值可能需十余轮才收敛到全体内点）。
            auto refine = [&](CylHypothesis h) -> CylHypothesis {
                std::vector<int> S;
                for (int pass = 0; pass < 16; ++pass) {
                    S.clear();
                    const float rf = static_cast<float>(h.radius);
                    const float lo = rf - dThr, hi = rf + dThr;
                    const float lo2 = lo > 0.0f ? lo * lo : 0.0f;
                    const float hi2 = hi * hi;
                    const float ax = h.axis.x(), ay = h.axis.y(), az = h.axis.z();
                    const float cx = h.center.x(), cy = h.center.y(), cz = h.center.z();
                    for (size_t k = 0; k < m; ++k) {
                        const float wx = rx[k] - cx, wy = ry[k] - cy, wz = rz[k] - cz;
                        const float t = wx * ax + wy * ay + wz * az;
                        const float rp2 = wx * wx + wy * wy + wz * wz - t * t;
                        if (rp2 < lo2 || rp2 > hi2) continue;
                        S.push_back(remain[k]);
                    }
                    if (S.size() < 6) break;
                    Eigen::Vector3f a2 = h.axis, c2 = h.center;
                    double r2 = h.radius;
                    if (!refineCylinderLS(a2, c2, r2, S)) break;
                    const int cnt2 = countInliers(a2, c2, r2, dThr);
                    if (cnt2 < h.cnt) break;
                    const bool settled = cnt2 == h.cnt && (a2 - h.axis).norm() < 2e-4f &&
                                         (c2 - h.center).norm() < 2e-3f &&
                                         std::fabs(r2 - h.radius) < 2e-3;
                    h.axis = a2;
                    h.center = c2;
                    h.radius = r2;
                    h.cnt = cnt2;
                    if (settled) break;
                }
                return h;
            };
            // 全点带内支持统计（全点集上统计，避免"仅剩余点"口径随前置基元漂移）：
            //  alignP10 — 法向-径向一致性 |n·u| 的 10 分位：真圆柱/圆孔内点沿径向（≈1），
            //             多面拼凑的伪圆柱显著偏低；
            //  support  — 局部邻域支撑：抽样内点的 kNN(25) 中仍落在圆柱带内的比例。真圆柱内点的
            //             邻居都在同一圆柱面上（≈1）；切线擦边伪圆柱的邻居沿平面远离圆柱（残差二次增长）
            //             而迅速出带，且平面擦边时法向仍与径向一致（对齐分位无法识别，需靠本项）。
            auto inlierStats = [&](const Eigen::Vector3f& axis, const Eigen::Vector3f& center,
                                   double radius, float thr, float& alignP10, float& support) {
                const float rf = static_cast<float>(radius);
                const float lo = rf - thr, hi = rf + thr;
                const float lo2 = lo > 0.0f ? lo * lo : 0.0f;
                const float hi2 = hi * hi;
                const float ax = axis.x(), ay = axis.y(), az = axis.z();
                const float cx = center.x(), cy = center.y(), cz = center.z();
                std::vector<uint8_t> band(pts.size(), 0);
                std::vector<int> idxList;
                std::vector<float> dots;
                for (size_t i = 0; i < pts.size(); ++i) {
                    const float wx = pts[i].x() - cx, wy = pts[i].y() - cy, wz = pts[i].z() - cz;
                    const float t = wx * ax + wy * ay + wz * az;
                    const float rp2 = wx * wx + wy * wy + wz * wz - t * t;
                    if (rp2 < lo2 || rp2 > hi2) continue;
                    band[i] = 1;
                    idxList.push_back(static_cast<int>(i));
                    const Eigen::Vector3f& nrm = normals[i];
                    if (nrm.squaredNorm() < 0.5f) continue;
                    const float rho = std::sqrt(rp2);
                    if (rho < 1e-6f) continue;
                    const float px = wx - ax * t, py = wy - ay * t, pz = wz - az * t;
                    dots.push_back(std::fabs((nrm.x() * px + nrm.y() * py + nrm.z() * pz) / rho));
                }
                if (dots.size() < 8) {
                    alignP10 = 1.0f;
                } else {
                    const size_t k = dots.size() * 10 / 100;
                    std::nth_element(dots.begin(), dots.begin() + static_cast<std::ptrdiff_t>(k),
                                     dots.end());
                    alignP10 = dots[k];
                }
                const size_t step = std::max<size_t>(1, idxList.size() / 64);
                double acc = 0.0;
                int used = 0;
                for (size_t t = 0; t < idxList.size(); t += step) {
                    const std::vector<int>& nb = localNbr[static_cast<size_t>(idxList[t])];
                    if (nb.empty()) continue;
                    int in = 0;
                    for (int j : nb) {
                        if (band[static_cast<size_t>(j)]) ++in;
                    }
                    acc += static_cast<double>(in) / static_cast<double>(nb.size());
                    ++used;
                }
                support = used > 0 ? static_cast<float>(acc / used) : 1.0f;
            };
            // 同轴重复圆柱判定：与已接受圆柱轴向近平行、半径接近、轴线距离在容差内 → 是同一物理圆柱
            // 的噪声尾壳（精修后主圆柱已取走主体内点，残壳再拟合只会制造伪基元/重复孔）。
            auto isCoaxialDuplicate = [&](const Eigen::Vector3f& axis, const Eigen::Vector3f& center,
                                          double radius) -> bool {
                for (const CylinderModel& cm : res.cylinders) {
                    if (std::fabs(radius - static_cast<double>(cm.radius)) >
                        std::max(3.0 * static_cast<double>(dThr), 0.015 * static_cast<double>(cm.radius)))
                        continue;
                    if (axis.cross(cm.axis).norm() > 0.1f) continue;
                    const Eigen::Vector3f dd = center - cm.center;
                    const Eigen::Vector3f perp = dd - cm.axis * dd.dot(cm.axis);
                    if (perp.norm() <= std::max(4.0f * dThr, 0.03f * cm.radius)) return true;
                }
                return false;
            };

            CylHypothesis best;
            int bestSeen = 0;
            int need = iters;
            for (int it = 0; it < need; ++it) {
                if ((it & 127) == 0 && isCancelled()) return res;
                // 交替采样：偶数次取种子点 kNN 邻域（小孔/圆角等局部特征），奇数次全局三点（大圆柱）。
                int a0 = -1, a1 = -1, a2 = -1;
                if ((it & 1) == 0) {
                    a0 = remain[crng.next() % m];
                    const std::vector<int>& nb = localNbr[static_cast<size_t>(a0)];
                    if (nb.size() < 3) continue;
                    int cand[2] = {-1, -1};
                    int got = 0;
                    for (size_t t = 0; t < nb.size() * 3 && got < 2; ++t) {
                        const int ci = nb[crng.next() % nb.size()];
                        if (ci == a0 || !inRemain[static_cast<size_t>(ci)]) continue;
                        if (got == 1 && ci == cand[0]) continue;
                        cand[got++] = ci;
                    }
                    if (got < 2) continue;
                    a1 = cand[0];
                    a2 = cand[1];
                } else {
                    const size_t i0 = crng.next() % m;
                    const size_t i1 = crng.next() % m;
                    const size_t i2 = crng.next() % m;
                    if (i0 == i1 || i0 == i2 || i1 == i2) continue;
                    a0 = remain[i0];
                    a1 = remain[i1];
                    a2 = remain[i2];
                }
                const Eigen::Vector3f& n0 = normals[static_cast<size_t>(a0)];
                const Eigen::Vector3f& n1 = normals[static_cast<size_t>(a1)];
                const Eigen::Vector3f& n2 = normals[static_cast<size_t>(a2)];
                if (n0.squaredNorm() < 0.5f || n1.squaredNorm() < 0.5f || n2.squaredNorm() < 0.5f)
                    continue;
                Eigen::Vector3f axis = n0.cross(n1);
                const float alen = axis.norm();
                if (alen < 0.21f) continue;  // 法向近平行 → 轴线不可定
                axis /= alen;
                if (std::fabs(n2.dot(axis)) > 0.35f) continue;  // 第三点法向须 ⟂ 轴线
                Eigen::Vector3f e1, e2;
                cylinderBasis(axis, e1, e2);
                const Eigen::Vector3f& p0 = pts[static_cast<size_t>(a0)];
                const Eigen::Vector3f& p1 = pts[static_cast<size_t>(a1)];
                const Eigen::Vector3f& p2 = pts[static_cast<size_t>(a2)];
                const double ax = p0.dot(e1), ay = p0.dot(e2);
                const double bx = p1.dot(e1), by = p1.dot(e2);
                const double cx = p2.dot(e1), cy = p2.dot(e2);
                const double d = 2.0 * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by));
                if (std::fabs(d) < 1e-9) continue;
                const double qa = ax * ax + ay * ay, qb = bx * bx + by * by, qc = cx * cx + cy * cy;
                const double ux = (qa * (by - cy) + qb * (cy - ay) + qc * (ay - by)) / d;
                const double uy = (qa * (cx - bx) + qb * (ax - cx) + qc * (bx - ax)) / d;
                const double r2 = (ax - ux) * (ax - ux) + (ay - uy) * (ay - uy);
                const double r = std::sqrt(r2);
                if (!(r >= rMin && r <= rMax)) continue;
                CylHypothesis hyp;
                hyp.axis = axis;
                hyp.center = e1 * static_cast<float>(ux) + e2 * static_cast<float>(uy);
                hyp.radius = r;
                hyp.cnt = countInliers(hyp.axis, hyp.center, hyp.radius, dThr);
                if (hyp.cnt <= best.cnt) continue;
                if (isCoaxialDuplicate(hyp.axis, hyp.center, hyp.radius)) continue;
                hyp = refine(hyp);
                if (hyp.cnt <= best.cnt) continue;
                if (isCoaxialDuplicate(hyp.axis, hyp.center, hyp.radius)) continue;
                if (hyp.cnt > bestSeen) {
                    bestSeen = hyp.cnt;  // 被拒候选同样放大迭代预算（平面残片伪圆柱占多数时需继续搜索）
                    need = adaptiveRansacNeed(bestSeen, static_cast<int>(m), iters, 0.5);
                }
                if (inlierThickness(hyp.axis, hyp.center, hyp.radius, dThr) < 0.7f * dThr) continue;
                float alignP10 = 1.0f, support = 1.0f;
                inlierStats(hyp.axis, hyp.center, hyp.radius, dThr, alignP10, support);
                if (alignP10 < 0.78f || support < 0.72f) continue;
                if (inlierArcSpan(hyp.axis, hyp.center, hyp.radius, dThr) < kMinCylinderArcSpan)
                    continue;
                best = hyp;
                need = adaptiveRansacNeed(best.cnt, static_cast<int>(m), iters, 0.5);
            }
            if (best.cnt < minIn || best.axis.squaredNorm() < 0.5f) break;

            // 后置几何圆精修（固定轴）：中心/半径最小二乘后重新统计内点，不劣化才采纳。
            {
                Eigen::Vector3f e1, e2;
                cylinderBasis(best.axis, e1, e2);
                std::vector<double> us, vs;
                us.reserve(static_cast<size_t>(best.cnt));
                vs.reserve(static_cast<size_t>(best.cnt));
                const float rf = static_cast<float>(best.radius);
                for (int idx : remain) {
                    const Eigen::Vector3f& q = pts[static_cast<size_t>(idx)];
                    const Eigen::Vector3f w = q - best.center;
                    const Eigen::Vector3f wperp = w - best.axis * w.dot(best.axis);
                    if (std::fabs(wperp.norm() - rf) <= dThr) {
                        us.push_back(static_cast<double>(q.dot(e1)));
                        vs.push_back(static_cast<double>(q.dot(e2)));
                    }
                }
                double cx = 0.0, cy = 0.0, rr = 0.0;
                if (us.size() >= 3 && fitCircle2D(us, vs, cx, cy, rr) && rr >= rMin && rr <= rMax) {
                    const Eigen::Vector3f center =
                        e1 * static_cast<float>(cx) + e2 * static_cast<float>(cy);
                    const int cnt = countInliers(best.axis, center, rr, dThr);
                    if (cnt >= best.cnt) {
                        best.center = center;
                        best.radius = rr;
                        best.cnt = cnt;
                    }
                }
            }

            CylinderModel cm;
            cm.axis = best.axis;
            cm.center = best.center;
            cm.radius = static_cast<float>(best.radius);
            cm.inliers = best.cnt;
            const float rf = cm.radius;
            std::vector<int> inl;
            inl.reserve(static_cast<size_t>(best.cnt));
            std::vector<int> nextRemain;
            nextRemain.reserve(remain.size());
            for (int idx : remain) {
                const Eigen::Vector3f w = pts[static_cast<size_t>(idx)] - best.center;
                const Eigen::Vector3f wperp = w - best.axis * w.dot(best.axis);
                if (std::fabs(wperp.norm() - rf) <= dThr) inl.push_back(idx);
                else nextRemain.push_back(idx);
            }
            if (inl.size() < static_cast<size_t>(minIn)) break;
            {
                // 终检：精修后的内点仍须覆盖足够弧段，否则不接受该圆柱。
                Eigen::Vector3f e1, e2;
                cylinderBasis(cm.axis, e1, e2);
                std::vector<float> angs;
                angs.reserve(inl.size());
                for (int idx : inl) {
                    const Eigen::Vector3f w = pts[static_cast<size_t>(idx)] - cm.center;
                    const Eigen::Vector3f wperp = w - cm.axis * w.dot(cm.axis);
                    angs.push_back(std::atan2(wperp.dot(e2), wperp.dot(e1)));
                }
                if (cylinderArcSpan(angs) < kMinCylinderArcSpan) break;
            }
            cm.hole = detectHole(pts, cm, inl, dThr);
            cm.inliers = static_cast<int>(inl.size());
            res.cylinders.push_back(cm);
            cylInliers.push_back(std::move(inl));
            remain.swap(nextRemain);
            relProg(0.55 + 0.30 * static_cast<double>(c + 1) / static_cast<double>(maxC + 1),
                    "primitive-cylinder");
        }
    }

    // ---------- 3) 球面：剩余点 Kasa 最小二乘（|x|² + a·x + d = 0） ----------
    std::vector<int> sphereInliers;
    if (maxS > 0 && remain.size() >= static_cast<size_t>(minIn) && remain.size() >= 4) {
        if (isCancelled()) return res;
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
            if (r >= rMin && r <= rMax) {
                for (int idx : remain) {
                    const double d = std::fabs((pts[static_cast<size_t>(idx)].cast<double>() - c).norm() - r);
                    if (d <= dThr) sphereInliers.push_back(idx);
                }
                if (sphereInliers.size() >= static_cast<size_t>(minIn)) {
                    res.hasSphere = true;
                    res.sphere.c = c.cast<float>();
                    res.sphere.radius = static_cast<float>(r);
                } else {
                    sphereInliers.clear();
                }
            }
        }
    }
    relProg(0.95, "primitive-sphere");

    // ---------- 4) 汇总标签与残差 ----------
    // 4a) 冗余伪平面剔除：内点绝大多数（≥85%）落在已接受圆柱/球面带内的平面是柱面/球面的相切
    //     （弦）近似（如管外壁切向的窄条点被拟合为竖直平面），释放其标签并重排平面编号。
    {
        const int oldP = static_cast<int>(res.planes.size());
        if (oldP > 0 && (!res.cylinders.empty() || res.hasSphere)) {
            std::vector<int> total(static_cast<size_t>(oldP), 0);
            std::vector<int> covered(static_cast<size_t>(oldP), 0);
            for (size_t i = 0; i < n; ++i) {
                const uint8_t lab = res.labels[i];
                if (lab < 1 || lab > oldP) continue;
                ++total[static_cast<size_t>(lab - 1)];
                const Eigen::Vector3f& q = pts[i];
                bool cov = false;
                for (const CylinderModel& cm : res.cylinders) {
                    const Eigen::Vector3f w = q - cm.center;
                    const Eigen::Vector3f wperp = w - cm.axis * w.dot(cm.axis);
                    if (std::fabs(wperp.norm() - cm.radius) <= dThr) {
                        cov = true;
                        break;
                    }
                }
                if (!cov && res.hasSphere) {
                    if (std::fabs((q - res.sphere.c).norm() - res.sphere.radius) <= dThr) cov = true;
                }
                if (cov) ++covered[static_cast<size_t>(lab - 1)];
            }
            std::vector<uint8_t> remap(static_cast<size_t>(oldP) + 1, 0);
            std::vector<PlaneModel> kept;
            kept.reserve(static_cast<size_t>(oldP));
            for (int j = 0; j < oldP; ++j) {
                const bool drop = total[static_cast<size_t>(j)] > 0 &&
                                  covered[static_cast<size_t>(j)] * 20 >=
                                      total[static_cast<size_t>(j)] * 17;
                if (!drop) {
                    kept.push_back(res.planes[static_cast<size_t>(j)]);
                    remap[static_cast<size_t>(j) + 1] = static_cast<uint8_t>(kept.size());
                }
            }
            if (kept.size() != res.planes.size()) {
                for (size_t i = 0; i < n; ++i) {
                    const uint8_t lab = res.labels[i];
                    if (lab >= 1 && lab <= oldP) {
                        res.labels[i] = remap[lab];
                        if (res.labels[i] == 0) res.residual[i] = 0.0f;
                    }
                }
                res.planes.swap(kept);
            }
        }
    }
    const int P = static_cast<int>(res.planes.size());
    if (res.hasSphere) {
        const uint8_t sl = static_cast<uint8_t>(std::min(P + 1, 255));
        for (int idx : sphereInliers) {
            const double d =
                std::fabs((pts[static_cast<size_t>(idx)].cast<double>() - res.sphere.c.cast<double>()).norm() -
                          res.sphere.radius);
            res.labels[static_cast<size_t>(idx)] = sl;
            res.residual[static_cast<size_t>(idx)] = static_cast<float>(d);
        }
    }
    const int base = res.cylinderLabelBase();
    for (size_t c = 0; c < res.cylinders.size(); ++c) {
        const CylinderModel& cm = res.cylinders[c];
        const uint8_t lab = static_cast<uint8_t>(std::min(base + static_cast<int>(c), 255));
        for (int idx : cylInliers[c]) {
            const Eigen::Vector3f w = pts[static_cast<size_t>(idx)] - cm.center;
            const Eigen::Vector3f wperp = w - cm.axis * w.dot(cm.axis);
            res.labels[static_cast<size_t>(idx)] = lab;
            res.residual[static_cast<size_t>(idx)] = std::fabs(wperp.norm() - cm.radius);
        }
    }
    return res;
}

}  // namespace pcdv::algo
