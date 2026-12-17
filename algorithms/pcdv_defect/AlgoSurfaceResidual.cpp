/** AlgoSurfaceResidual.cpp — 基元模型 + 有符号凹陷残差 + 法向一致性 + 连通簇分类（凹坑/划痕）。 */

#include "AlgoSurfaceResidual.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../algo_common/PrimitiveFit.h"
#include "../../common/KdTree.h"

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

namespace pcdv::algo {
namespace {

void orthoBasis(const Eigen::Vector3f& n, Eigen::Vector3f& e1, Eigen::Vector3f& e2) {
    const Eigen::Vector3f ref =
        std::fabs(n.x()) < 0.9f ? Eigen::Vector3f::UnitX() : Eigen::Vector3f::UnitY();
    e1 = n.cross(ref).normalized();
    e2 = n.cross(e1).normalized();
}

/** 全点最近邻距离中位数。 */
float medianNearestDistance(const std::vector<Eigen::Vector3f>& pts, const pcdv::KdTree& tree) {
    std::vector<float> ds;
    ds.reserve(pts.size());
    std::vector<int> idx;
    std::vector<float> d2;
    for (size_t i = 0; i < pts.size(); ++i) {
        tree.knn(pts[i], 2, idx, d2);
        float best = 0.0f;
        for (size_t k = 0; k < idx.size(); ++k) {
            if (idx[k] != static_cast<int>(i)) {
                best = std::sqrt(d2[k]);
                break;
            }
        }
        ds.push_back(best);
    }
    if (ds.empty()) return 0.0f;
    std::nth_element(ds.begin(), ds.begin() + ds.size() / 2, ds.end());
    return ds[ds.size() / 2];
}

}  // namespace

PcdvStatus runSurfaceResidual(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                              const SurfaceResidualParams& p, SurfaceResidualInfo* info) {
    const uint64_t n = req->input.count;
    if (n < 10) return PCDV_ERR_INVALID_ARG;
    (void)p.chunkPoints;

    std::vector<Eigen::Vector3f> pts(static_cast<size_t>(n));
    for (uint64_t i = 0; i < n; ++i)
        pts[static_cast<size_t>(i)] =
            Eigen::Vector3f(req->input.xyz[3 * i], req->input.xyz[3 * i + 1], req->input.xyz[3 * i + 2]);
    pcdv::KdTree tree;
    tree.build(&pts);

    // ---------- 1) 局部 PCA 法向（仅用于法向一致性校验；外法向符号由基元几何定向，不依赖传播） ----------
    reportProgress(req, 0.02, "surface-normals");
    if (cancelled(req)) return PCDV_ERR_ABORTED;
    const std::vector<Eigen::Vector3f> nLocal = estimatePcaNormals(pts, 16);
    reportProgress(req, 0.15, "surface-normals-done");
    if (cancelled(req)) return PCDV_ERR_ABORTED;

    // ---------- 2) 基元模型（共享 PrimitiveFit） ----------
    PrimitiveFitOptions fo;
    fo.maxPlanes = std::max(1, std::min(p.maxPlanes, 16));
    fo.maxCylinders = std::max(0, std::min(p.maxCylinders, 16));
    fo.maxSpheres = std::max(0, std::min(p.maxSpheres, 2));
    fo.distanceThreshold = p.distanceThreshold > 1e-5 ? p.distanceThreshold : 1e-5;
    fo.minInliers = std::max(3, p.minInliers);
    fo.iterations = std::max(1, std::min(p.iterations, 5000));
    bool aborted = false;
    const PrimitiveFitResult fit = fitPrimitives(
        pts, fo,
        [&](double f, const char* stage) {
            reportProgress(req, 0.2 + 0.55 * f, stage ? stage : "surface-fit");
        },
        [&]() {
            if (cancelled(req)) {
                aborted = true;
                return true;
            }
            return false;
        });
    if (aborted || cancelled(req)) return PCDV_ERR_ABORTED;

    // ---------- 2b) 基元外法向定向（几何规则，不依赖法向传播的全局符号） ----------
    // 平面：① 平行面厚度规则——支撑域重叠的最近平行面位于材料侧，外法向背离它；
    //       ② 无平行伙伴（单层开放面）——支撑域附近捕获带内离面点的多数侧为材料侧，外法向背离它。
    // 圆柱：PrimitiveFit 的孔/内孔判定（cm.hole）→ 外法向朝轴线（-径向，孔壁/内孔/凹圆角）；否则 +径向（外圆柱）。
    // 球面：默认 +径向（凸球）。
    const float capture = static_cast<float>(p.captureRadius > 1e-4 ? p.captureRadius : 1e-4);
    const float depthThr = static_cast<float>(p.defectDepth > 1e-4 ? p.defectDepth : 1e-4);
    const float growThr = 0.5f * depthThr;
    const float cosLimit =
        static_cast<float>(std::cos(std::max(0.0, std::min(90.0, p.normalAngleDeg)) * 3.14159265358979 / 180.0));

    struct OPlane {
        Eigen::Vector3f n;
        float d;
    };
    struct OCyl {
        Eigen::Vector3f axis;
        Eigen::Vector3f center;
        float radius;
        float s;  // +1: 外法向 = +径向；-1: 外法向 = -径向
    };
    struct OSphere {
        Eigen::Vector3f c;
        float radius;
        float s;
    };
    const int P = static_cast<int>(fit.planes.size());
    const int C = static_cast<int>(fit.cylinders.size());
    std::vector<OPlane> oPlanes;
    oPlanes.reserve(static_cast<size_t>(P));
    {
        struct PlaneInliers {
            std::vector<int> idx;
            Eigen::Vector3f mean = Eigen::Vector3f::Zero();
            float umin = 0.0f, umax = 0.0f, vmin = 0.0f, vmax = 0.0f;
        };
        std::vector<PlaneInliers> pbs(static_cast<size_t>(P));
        for (uint64_t i = 0; i < n; ++i) {
            const uint8_t lab = fit.labels[static_cast<size_t>(i)];
            if (lab >= 1 && lab <= P) pbs[lab - 1].idx.push_back(static_cast<int>(i));
        }
        for (int j = 0; j < P; ++j) {
            PlaneInliers& b = pbs[static_cast<size_t>(j)];
            if (b.idx.empty()) continue;
            for (int i : b.idx) b.mean += pts[static_cast<size_t>(i)];
            b.mean /= static_cast<float>(b.idx.size());
            Eigen::Vector3f e1, e2;
            orthoBasis(fit.planes[static_cast<size_t>(j)].n, e1, e2);
            b.umin = b.vmin = std::numeric_limits<float>::max();
            b.umax = b.vmax = -std::numeric_limits<float>::max();
            for (int i : b.idx) {
                const float u = pts[static_cast<size_t>(i)].dot(e1);
                const float v = pts[static_cast<size_t>(i)].dot(e2);
                b.umin = std::min(b.umin, u);
                b.umax = std::max(b.umax, u);
                b.vmin = std::min(b.vmin, v);
                b.vmax = std::max(b.vmax, v);
            }
        }
        // bb 的 inlier 投影到 na 所在平面的 2D 坐标系，统计落入 a 支撑域 bbox（外扩 5%）的比例。
        auto overlapFrac = [&](const PlaneInliers& a, const Eigen::Vector3f& na,
                               const PlaneInliers& bb) -> float {
            if (a.idx.empty() || bb.idx.empty()) return 0.0f;
            Eigen::Vector3f e1, e2;
            orthoBasis(na, e1, e2);
            const float span = std::max(1e-3f, std::max(a.umax - a.umin, a.vmax - a.vmin));
            const float mu = 0.05f * span + capture;
            int in = 0;
            for (int i : bb.idx) {
                const float u = pts[static_cast<size_t>(i)].dot(e1);
                const float v = pts[static_cast<size_t>(i)].dot(e2);
                if (u >= a.umin - mu && u <= a.umax + mu && v >= a.vmin - mu && v <= a.vmax + mu) ++in;
            }
            return static_cast<float>(in) / static_cast<float>(bb.idx.size());
        };
        for (int j = 0; j < P; ++j) {
            const PlaneModel& pm = fit.planes[static_cast<size_t>(j)];
            const PlaneInliers& bj = pbs[static_cast<size_t>(j)];
            float bestH = 0.0f;
            bool hasPartner = false;
            for (int k = 0; k < P; ++k) {
                if (k == j) continue;
                const PlaneModel& pk = fit.planes[static_cast<size_t>(k)];
                if (std::fabs(pm.n.dot(pk.n)) < 0.996f) continue;  // 非平行（夹角 > ~5°）
                const float ov = std::max(overlapFrac(bj, pm.n, pbs[static_cast<size_t>(k)]),
                                          overlapFrac(pbs[static_cast<size_t>(k)], pk.n, bj));
                if (ov < 0.25f) continue;  // 支撑域不重叠（如台阶两侧的同向面）
                if (bj.idx.empty()) continue;
                const float h = (pbs[static_cast<size_t>(k)].mean - pts[static_cast<size_t>(bj.idx[0])])
                                    .dot(pm.n);
                if (std::fabs(h) < 1e-3f) continue;
                if (!hasPartner || std::fabs(h) < std::fabs(bestH)) {
                    bestH = h;
                    hasPartner = true;
                }
            }
            float s = 1.0f;
            if (hasPartner) {
                // 平行伙伴在 +n 侧 → 材料在 +n 侧 → 外法向取 -n；反之取 +n。
                s = bestH > 0.0f ? -1.0f : 1.0f;
            } else if (!bj.idx.empty()) {
                Eigen::Vector3f e1, e2;
                orthoBasis(pm.n, e1, e2);
                const float dThrF = static_cast<float>(fo.distanceThreshold);
                const float band = std::max(2.0f * capture, 4.0f * dThrF);
                int plus = 0, minus = 0;
                for (uint64_t i = 0; i < n; ++i) {
                    const Eigen::Vector3f& q = pts[static_cast<size_t>(i)];
                    const float v = q.dot(pm.n) - pm.d;
                    const float av = std::fabs(v);
                    if (av <= fo.distanceThreshold || av > band) continue;
                    const float u = q.dot(e1), w = q.dot(e2);
                    if (u < bj.umin - band || u > bj.umax + band || w < bj.vmin - band ||
                        w > bj.vmax + band)
                        continue;
                    if (v > 0.0f) ++plus; else ++minus;
                }
                s = (minus >= plus) ? 1.0f : -1.0f;
            }
            oPlanes.push_back({pm.n * s, pm.d * s});
        }
    }
    std::vector<OCyl> oCyls;
    oCyls.reserve(static_cast<size_t>(C));
    for (int j = 0; j < C; ++j) {
        const CylinderModel& cm = fit.cylinders[static_cast<size_t>(j)];
        oCyls.push_back({cm.axis, cm.center, cm.radius, cm.hole ? -1.0f : 1.0f});
    }
    OSphere oSphere{Eigen::Vector3f::Zero(), 0.0f, 1.0f};
    if (fit.hasSphere) oSphere = {fit.sphere.c, fit.sphere.radius, 1.0f};

    // ---------- 3) 逐点归属最近基元 + 有符号凹陷残差 ----------
    reportProgress(req, 0.80, "surface-residual");
    std::vector<int> primId(static_cast<size_t>(n), -1);
    std::vector<float> signedE(static_cast<size_t>(n), 0.0f);
    std::vector<float> cosAng(static_cast<size_t>(n), 0.0f);
    std::vector<Eigen::Vector3f> primN(static_cast<size_t>(n), Eigen::Vector3f::Zero());
    for (uint64_t i = 0; i < n; ++i) {
        const Eigen::Vector3f& q = pts[static_cast<size_t>(i)];
        float bestAbs = capture + 1e-6f;
        int best = -1;
        float bestSigned = 0.0f;
        Eigen::Vector3f bestN = Eigen::Vector3f::Zero();
        for (size_t j = 0; j < oPlanes.size(); ++j) {
            const float d = q.dot(oPlanes[j].n) - oPlanes[j].d;
            const float a = std::fabs(d);
            if (a < bestAbs) {
                bestAbs = a;
                best = static_cast<int>(j);
                bestSigned = d;
                bestN = oPlanes[j].n;
            }
        }
        for (size_t j = 0; j < oCyls.size(); ++j) {
            const OCyl& c = oCyls[j];
            const Eigen::Vector3f w = q - c.center;
            const Eigen::Vector3f wp = w - c.axis * w.dot(c.axis);
            const float rho = wp.norm();
            if (rho < 1e-6f) continue;
            const float a = std::fabs(rho - c.radius);
            if (a < bestAbs) {
                bestAbs = a;
                best = P + static_cast<int>(j);
                bestSigned = c.s * (rho - c.radius);
                bestN = c.s * (wp / rho);
            }
        }
        if (fit.hasSphere) {
            const Eigen::Vector3f w = q - oSphere.c;
            const float rho = w.norm();
            if (rho > 1e-6f) {
                const float a = std::fabs(rho - oSphere.radius);
                if (a < bestAbs) {
                    bestAbs = a;
                    best = P + C;
                    bestSigned = oSphere.s * (rho - oSphere.radius);
                    bestN = oSphere.s * (w / rho);
                }
            }
        }
        if (best >= 0) {
            primId[static_cast<size_t>(i)] = best;
            signedE[static_cast<size_t>(i)] = bestSigned;
            primN[static_cast<size_t>(i)] = bestN;
            cosAng[static_cast<size_t>(i)] = std::fabs(nLocal[static_cast<size_t>(i)].dot(bestN));
        }
    }
    // ---------- 4) 种子（凹陷超阈值 + 法向一致）→ 同基元连通簇生长（含浅边）→ 分类 ----------
    const float nnMed = medianNearestDistance(pts, tree);
    const float clusterRadius = std::max(3.0f * nnMed, 1e-3f);
    std::vector<uint8_t> outLabel(static_cast<size_t>(n), 0);
    std::vector<float> outDepth(static_cast<size_t>(n), 0.0f);
    std::vector<uint8_t> visited(static_cast<size_t>(n), 0);
    std::vector<int> nbr, stack;
    int clusters = 0;
    int defectPoints = 0;
    for (uint64_t s = 0; s < n; ++s) {
        if (visited[static_cast<size_t>(s)]) continue;
        if (primId[static_cast<size_t>(s)] < 0) continue;
        if (cosAng[static_cast<size_t>(s)] < cosLimit) continue;
        if (signedE[static_cast<size_t>(s)] >= -depthThr) continue;
        const int compPrim = primId[static_cast<size_t>(s)];
        std::vector<int> comp;
        visited[static_cast<size_t>(s)] = 1;
        comp.push_back(static_cast<int>(s));
        stack.clear();
        stack.push_back(static_cast<int>(s));
        while (!stack.empty()) {
            const int cur = stack.back();
            stack.pop_back();
            nbr.clear();
            tree.radiusSearch(pts[static_cast<size_t>(cur)], clusterRadius, nbr);
            for (int nb : nbr) {
                if (nb < 0 || visited[static_cast<size_t>(nb)]) continue;
                if (primId[static_cast<size_t>(nb)] != compPrim) continue;
                if (cosAng[static_cast<size_t>(nb)] < cosLimit) continue;
                if (signedE[static_cast<size_t>(nb)] >= -growThr) continue;
                visited[static_cast<size_t>(nb)] = 1;
                comp.push_back(nb);
                stack.push_back(nb);
            }
        }
        if (static_cast<int>(comp.size()) < std::max(1, p.minClusterPoints)) continue;

        // 切平面 2D 协方差长宽比：长条 → 划痕(2)，近圆 → 凹坑(1)。
        Eigen::Vector3f centroid = Eigen::Vector3f::Zero();
        Eigen::Vector3f repN = Eigen::Vector3f::Zero();
        for (int i : comp) {
            centroid += pts[static_cast<size_t>(i)];
            repN += primN[static_cast<size_t>(i)];
        }
        centroid /= static_cast<float>(comp.size());
        if (repN.squaredNorm() < 1e-9f) continue;
        repN.normalize();
        Eigen::Vector3f e1, e2;
        orthoBasis(repN, e1, e2);
        double cuu = 0.0, cvv = 0.0, cuv = 0.0;
        for (int i : comp) {
            const Eigen::Vector3f d = pts[static_cast<size_t>(i)] - centroid;
            const double u = static_cast<double>(d.dot(e1));
            const double v = static_cast<double>(d.dot(e2));
            cuu += u * u;
            cvv += v * v;
            cuv += u * v;
        }
        const double invN = 1.0 / static_cast<double>(comp.size());
        const double a = cuu * invN, c = cvv * invN, b = cuv * invN;
        const double tr = 0.5 * (a + c);
        const double disc = std::sqrt(std::max(0.0, 0.25 * (a - c) * (a - c) + b * b));
        const double l1 = tr + disc;
        const double l2 = std::max(tr - disc, 1e-12);
        const double elongation = std::sqrt(std::max(l1, 1e-12) / l2);
        const uint8_t cls = (elongation >= 3.0 && comp.size() >= 6) ? 2 : 1;
        for (int i : comp) {
            outLabel[static_cast<size_t>(i)] = cls;
            outDepth[static_cast<size_t>(i)] =
                std::max(0.0f, -signedE[static_cast<size_t>(i)]);
        }
        ++clusters;
        defectPoints += static_cast<int>(comp.size());
        if (cancelled(req)) return PCDV_ERR_ABORTED;
    }

    if (!allocXyz(out, n) || !allocLabels(out, n) || !allocScalar(out, n))
        return PCDV_ERR_EXEC_FAILED;
    std::memcpy(out.out_xyz, req->input.xyz, sizeof(float) * static_cast<size_t>(3 * n));
    for (uint64_t i = 0; i < n; ++i) {
        out.out_labels[i] = outLabel[static_cast<size_t>(i)];
        out.out_scalar[i] = outDepth[static_cast<size_t>(i)];
    }
    if (info) {
        info->planes = P;
        info->cylinders = C;
        info->spheres = fit.hasSphere ? 1 : 0;
        info->clusters = clusters;
        info->defectPoints = defectPoints;
    }
    reportProgress(req, 1.0, "surface-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
