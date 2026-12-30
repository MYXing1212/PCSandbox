/**
 * AlgoFeatureExtract.cpp — 经典特征识别抽取（平面/圆柱/圆孔/球面实例化）。
 * 几何拟合复用 algo_common::PrimitiveFit；本文件只做「拟合结果 → 实例级特征」的
 * 统计汇总（点数/残差/包围盒/轴向高度/置信度）与可选 DL 先验融合。
 */

#include "AlgoFeatureExtract.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../algo_common/PrimitiveFit.h"

#include <Eigen/Core>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <set>

namespace pcdv::algo {
namespace {

std::string fmtNum(double v, int decimals = 4) {
    char buf[64];
    const int n = std::snprintf(buf, sizeof(buf), "%.*f", decimals, v);
    if (n <= 0) return std::string();
    return buf;
}

std::string fmtVec(const float v[3], int decimals = 4) {
    return "[" + fmtNum(v[0], decimals) + "," + fmtNum(v[1], decimals) + "," +
           fmtNum(v[2], decimals) + "]";
}

/** 稳定夹到 [0,1]。 */
float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

/** 几何置信度：残差越贴阈值、点数支撑越多 → 越接近 1。 */
float geometryConfidence(float rms, float dThr, int points) {
    const float residualScore = clamp01(1.0f - rms / std::max(dThr, 1e-6f));
    const float supportScore =
        clamp01(0.35f + 0.65f * static_cast<float>(std::log10(static_cast<double>(points) + 1.0)) / 3.0f);
    return clamp01(0.7f * residualScore + 0.3f * supportScore);
}

struct Stats {
    int points = 0;
    float rms = 0.0f;
    float maxResidual = 0.0f;
    float bmin[3] = {0, 0, 0};
    float bmax[3] = {0, 0, 0};
};

Stats gatherStats(const std::vector<Eigen::Vector3f>& pts, const std::vector<uint8_t>& labels,
                  const std::vector<float>& residual, int label, int n) {
    Stats s;
    double sumSq = 0.0;
    float mx = 0.0f;
    bool first = true;
    float lo[3] = {0, 0, 0};
    float hi[3] = {0, 0, 0};
    for (int i = 0; i < n; ++i) {
        if (labels[static_cast<size_t>(i)] != label) continue;
        const Eigen::Vector3f& p = pts[static_cast<size_t>(i)];
        const float r = residual[static_cast<size_t>(i)];
        ++s.points;
        sumSq += static_cast<double>(r) * r;
        mx = std::max(mx, r);
        if (first) {
            for (int a = 0; a < 3; ++a) lo[a] = hi[a] = p[a];
            first = false;
        } else {
            for (int a = 0; a < 3; ++a) {
                lo[a] = std::min(lo[a], p[a]);
                hi[a] = std::max(hi[a], p[a]);
            }
        }
    }
    s.rms = s.points > 0
                ? static_cast<float>(std::sqrt(sumSq / static_cast<double>(s.points)))
                : 0.0f;
    s.maxResidual = mx;
    for (int a = 0; a < 3; ++a) {
        s.bmin[a] = lo[a];
        s.bmax[a] = hi[a];
    }
    return s;
}

}  // namespace

std::string featuresJson(const std::vector<FeatureInstance>& features) {
    std::string j = "[";
    for (size_t i = 0; i < features.size(); ++i) {
        const FeatureInstance& f = features[i];
        if (i > 0) j += ",";
        j += "{\"id\":" + std::to_string(f.id);
        j += ",\"label\":" + std::to_string(f.label);
        j += ",\"type\":\"" + f.type + "\"";
        j += ",\"name\":\"" + f.name + "\"";
        j += ",\"points\":" + std::to_string(f.points);
        j += ",\"center\":" + fmtVec(f.center);
        j += ",\"axis\":" + fmtVec(f.axis);
        j += ",\"radius\":" + fmtNum(f.radius);
        j += ",\"diameter\":" + fmtNum(f.diameter);
        j += ",\"height\":" + fmtNum(f.height);
        j += ",\"offset\":" + fmtNum(f.offset);
        j += ",\"bbox_min\":" + fmtVec(f.bboxMin);
        j += ",\"bbox_max\":" + fmtVec(f.bboxMax);
        j += ",\"rms\":" + fmtNum(f.rms);
        j += ",\"max_residual\":" + fmtNum(f.maxResidual);
        j += ",\"confidence\":" + fmtNum(f.confidence, 3);
        j += ",\"dl_support\":" + fmtNum(f.dlSupport, 3);
        j += ",\"hole\":";
        j += f.hole ? "true" : "false";
        j += "}";
    }
    j += "]";
    return j;
}

PcdvStatus runFeatureExtract(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                             const FeatureExtractOptions& opts, FeatureDlPrior* dl,
                             FeatureExtractInfo* info) {
    const uint64_t un = req->input.count;
    if (un == 0) return PCDV_ERR_INVALID_ARG;
    const int n = static_cast<int>(std::min<uint64_t>(un, 0x7FFFFFFFull));
    if (static_cast<uint64_t>(n) != un) return PCDV_ERR_INVALID_ARG;

    std::vector<Eigen::Vector3f> pts;
    pts.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        const size_t b = static_cast<size_t>(i) * 3;
        pts.emplace_back(req->input.xyz[b], req->input.xyz[b + 1], req->input.xyz[b + 2]);
    }

    // DL 局部形状先验（可选）：模型/后端不可用时自动回退纯经典，回退原因写入 logText。
    FeatureDlPrior dlLocal;
    if (opts.useDl) {
        if (dl && dl->used) dlLocal = *dl;
        else buildFeatureDlPrior(req, pts, dlLocal);
        if (dlLocal.used) dl = &dlLocal;
    }

    PrimitiveFitOptions fitOpts;
    fitOpts.maxPlanes = std::max(1, std::min(opts.maxPlanes, 16));
    fitOpts.maxCylinders = std::max(0, std::min(opts.maxCylinders, 16));
    fitOpts.maxSpheres = std::max(0, std::min(opts.maxSpheres, 2));
    fitOpts.distanceThreshold =
        opts.distanceThreshold > 1e-5 ? opts.distanceThreshold : 1e-5;
    fitOpts.minInliers = std::max(3, opts.minInliers);
    fitOpts.iterations = std::max(1, std::min(opts.iterations, 5000));
    fitOpts.normalK = std::max(6, std::min(opts.normalK, 64));
    const float dThr = static_cast<float>(fitOpts.distanceThreshold);

    bool aborted = false;
    PrimitiveFitResult fit = fitPrimitives(
        pts, fitOpts,
        [&](double fraction, const char* stage) {
            reportProgress(req, fraction, stage ? stage : "feature");
        },
        [&]() {
            if (cancelled(req)) {
                aborted = true;
                return true;
            }
            return false;
        });
    if (aborted || cancelled(req)) return PCDV_ERR_ABORTED;

    const int P = static_cast<int>(fit.planes.size());
    const bool hasSphere = fit.hasSphere;
    const int cylBase = fit.cylinderLabelBase();
    std::vector<uint8_t> labels = fit.labels;
    std::vector<float> residual = fit.residual;

    FeatureExtractInfo localInfo;
    int nextId = 1;

    // ---------- 1) 实例化平面 ----------
    for (int p = 0; p < P; ++p) {
        const PlaneModel& pm = fit.planes[static_cast<size_t>(p)];
        FeatureInstance f;
        f.id = nextId++;
        f.label = p + 1;
        f.type = "plane";
        f.name = "平面 #" + std::to_string(f.id);
        f.axis[0] = pm.n.x();
        f.axis[1] = pm.n.y();
        f.axis[2] = pm.n.z();
        f.offset = pm.d;
        f.center[0] = pm.n.x() * pm.d;
        f.center[1] = pm.n.y() * pm.d;
        f.center[2] = pm.n.z() * pm.d;
        localInfo.features.push_back(f);
    }
    // ---------- 2) 球面 ----------
    if (hasSphere) {
        const SphereModel& sm = fit.sphere;
        FeatureInstance f;
        f.id = nextId++;
        f.label = P + 1;
        f.type = "sphere";
        f.name = "球面 #" + std::to_string(f.id);
        f.center[0] = sm.c.x();
        f.center[1] = sm.c.y();
        f.center[2] = sm.c.z();
        f.axis[0] = 0.0f;
        f.axis[1] = 0.0f;
        f.axis[2] = 1.0f;
        f.radius = sm.radius;
        f.diameter = sm.radius * 2.0f;
        localInfo.features.push_back(f);
    }
    // ---------- 3) 圆柱 / 圆孔 ----------
    for (size_t c = 0; c < fit.cylinders.size(); ++c) {
        const CylinderModel& cm = fit.cylinders[c];
        FeatureInstance f;
        f.id = nextId++;
        f.label = cylBase + static_cast<int>(c);
        f.hole = cm.hole;
        f.type = cm.hole ? "hole" : "cylinder";
        f.name = (cm.hole ? "圆孔 #" : "圆柱 #") + std::to_string(f.id);
        f.center[0] = cm.center.x();
        f.center[1] = cm.center.y();
        f.center[2] = cm.center.z();
        f.axis[0] = cm.axis.x();
        f.axis[1] = cm.axis.y();
        f.axis[2] = cm.axis.z();
        f.radius = cm.radius;
        f.diameter = cm.radius * 2.0f;
        // 轴向跨度：该圆柱内点的轴向投影范围（孔深 / 柱高）。
        float tMin = std::numeric_limits<float>::max();
        float tMax = -std::numeric_limits<float>::max();
        for (int i = 0; i < n; ++i) {
            if (labels[static_cast<size_t>(i)] != f.label) continue;
            const float t = (pts[static_cast<size_t>(i)] - cm.center).dot(cm.axis);
            tMin = std::min(tMin, t);
            tMax = std::max(tMax, t);
        }
        f.height = (tMin <= tMax) ? (tMax - tMin) : 0.0f;
        localInfo.features.push_back(f);
    }

    // ---------- 4) 统计 + 置信度 ----------
    for (FeatureInstance& f : localInfo.features) {
        const Stats s = gatherStats(pts, labels, residual, f.label, n);
        f.points = s.points;
        f.rms = s.rms;
        f.maxResidual = s.maxResidual;
        for (int a = 0; a < 3; ++a) {
            f.bboxMin[a] = s.bmin[a];
            f.bboxMax[a] = s.bmax[a];
        }
        f.confidence = geometryConfidence(f.rms, dThr, f.points);
    }

    // ---------- 5) 可选 DL 先验融合 ----------
    bool dlApplied = false;
    double dlSupportSum = 0.0;
    int dlSupportCnt = 0;
    if (dl && dl->used && dl->pointClass.size() == static_cast<size_t>(n)) {
        dlApplied = true;
        const auto typeClass = [](const std::string& type) -> int {
            if (type == "plane") return 0;
            if (type == "cylinder" || type == "hole") return 1;
            if (type == "sphere") return 2;
            return -1;
        };
        // 5a) 特征 DL 一致率：内点中被 DL 判为同类且置信的概率均值 → 融合置信度。
        for (FeatureInstance& f : localInfo.features) {
            const int tc = typeClass(f.type);
            if (tc < 0) continue;
            double acc = 0.0;
            int cnt = 0;
            for (int i = 0; i < n; ++i) {
                if (labels[static_cast<size_t>(i)] != f.label) continue;
                const uint8_t dc = dl->pointClass[static_cast<size_t>(i)];
                if (dc >= 3) continue;
                const float pr = dl->pointProb.empty() ? 0.0f : dl->pointProb[static_cast<size_t>(i)];
                acc += (dc == tc) ? static_cast<double>(pr) : 0.0;
                ++cnt;
            }
            f.dlSupport = cnt > 0 ? static_cast<float>(acc / cnt) : 0.0f;
            // 有界调制：DL 一致率作为置信度校准先验（一致最高 +15%，不一致最低 -15%），
            // 避免小尺度特征（局部块跨面导致先验退化）被过度惩罚。
            f.confidence = clamp01(f.confidence * (0.85f + 0.30f * f.dlSupport));
            dlSupportSum += f.dlSupport;
            ++dlSupportCnt;
        }
        // 5b) DL 边界补点：未归属点被 DL 高置信判为某基元类，且几何上落在
        //     对应已有基元带内（≤1.5·dThr）→ 补入该特征标签并更新残差。
        int completed = 0;
        for (int i = 0; i < n; ++i) {
            if (labels[static_cast<size_t>(i)] != 0) continue;
            const uint8_t dc = dl->pointClass[static_cast<size_t>(i)];
            if (dc >= 3) continue;
            const float pr = dl->pointProb.empty() ? 0.0f : dl->pointProb[static_cast<size_t>(i)];
            if (pr < 0.70f) continue;
            const Eigen::Vector3f& q = pts[static_cast<size_t>(i)];
            int bestFeat = -1;
            float bestRes = 1.5f * dThr;
            for (size_t fi = 0; fi < localInfo.features.size(); ++fi) {
                const FeatureInstance& f = localInfo.features[fi];
                if (typeClass(f.type) != static_cast<int>(dc)) continue;
                float r = 0.0f;
                if (f.type == "plane") {
                    r = std::fabs(q.dot(Eigen::Vector3f(f.axis[0], f.axis[1], f.axis[2])) - f.offset);
                } else if (f.type == "sphere") {
                    r = std::fabs((q - Eigen::Vector3f(f.center[0], f.center[1], f.center[2])).norm() -
                                  f.radius);
                } else {
                    const Eigen::Vector3f axis(f.axis[0], f.axis[1], f.axis[2]);
                    const Eigen::Vector3f w = q - Eigen::Vector3f(f.center[0], f.center[1], f.center[2]);
                    const Eigen::Vector3f wp = w - axis * w.dot(axis);
                    r = std::fabs(wp.norm() - f.radius);
                }
                if (r <= bestRes) {
                    bestRes = r;
                    bestFeat = static_cast<int>(fi);
                }
            }
            if (bestFeat >= 0) {
                const int lab = localInfo.features[static_cast<size_t>(bestFeat)].label;
                labels[static_cast<size_t>(i)] = static_cast<uint8_t>(lab);
                residual[static_cast<size_t>(i)] = bestRes;
                ++completed;
            }
        }
        localInfo.dlCompletedPoints = completed;
        // 补点后重算统计与置信度（保持 DL 一致率字段）。
        for (FeatureInstance& f : localInfo.features) {
            const Stats s = gatherStats(pts, labels, residual, f.label, n);
            f.points = s.points;
            f.rms = s.rms;
            f.maxResidual = s.maxResidual;
            for (int a = 0; a < 3; ++a) {
                f.bboxMin[a] = s.bmin[a];
                f.bboxMax[a] = s.bmax[a];
            }
            const float geom = geometryConfidence(f.rms, dThr, f.points);
            f.confidence = clamp01(geom * (0.85f + 0.30f * f.dlSupport));
        }
        localInfo.dlMeanSupport = dlSupportCnt > 0 ? dlSupportSum / dlSupportCnt : 0.0;
    }

    // ---------- 6) 逐点输出 + 汇总 ----------
    if (!allocXyz(out, un) || !allocLabels(out, un) || !allocScalar(out, un))
        return PCDV_ERR_EXEC_FAILED;
    std::memcpy(out.out_xyz, req->input.xyz, sizeof(float) * static_cast<size_t>(3 * un));
    int assigned = 0;
    double sumSq = 0.0;
    int confN = 0;
    double confSum = 0.0;
    for (int i = 0; i < n; ++i) {
        out.out_labels[i] = labels[static_cast<size_t>(i)];
        out.out_scalar[i] = residual[static_cast<size_t>(i)];
        if (out.out_labels[i] != 0) {
            ++assigned;
            sumSq += static_cast<double>(residual[static_cast<size_t>(i)]) *
                     residual[static_cast<size_t>(i)];
        }
    }
    localInfo.planes = P;
    localInfo.spheres = hasSphere ? 1 : 0;
    localInfo.cylinders = 0;
    localInfo.holes = 0;
    for (const FeatureInstance& f : localInfo.features) {
        confSum += f.confidence;
        ++confN;
        if (f.type == "cylinder") ++localInfo.cylinders;
        else if (f.type == "hole") {
            ++localInfo.cylinders;
            ++localInfo.holes;
        }
    }
    localInfo.assignedPoints = assigned;
    localInfo.coverage = static_cast<double>(assigned) / static_cast<double>(n);
    localInfo.rootRms = assigned > 0 ? std::sqrt(sumSq / static_cast<double>(assigned)) : 0.0;
    localInfo.meanConfidence = confN > 0 ? confSum / confN : 0.0;
    localInfo.dlUsed = dlApplied;
    if (dlApplied) {
        localInfo.source = "classic+dl";
        localInfo.deviceBackend = dl->backend.empty() ? "ort" : dl->backend;
        localInfo.deviceName = dl->device.empty() ? "cpu" : dl->device;
        localInfo.logText = dl->note;
    }
    if (!dlApplied && opts.useDl && !dlLocal.note.empty()) localInfo.logText = dlLocal.note;
    if (info) *info = localInfo;
    reportProgress(req, 1.0, "feature-extract-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
