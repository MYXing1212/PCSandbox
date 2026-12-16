/** DefectAlgoCommon.cpp — 缺陷 DLL 共享辅助实现。 */

#include "DefectAlgoCommon.h"

#include "../algo_common/AlgoInfer.h"
#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../../common/KdTree.h"

#include <Eigen/Core>
#include <Eigen/Eigenvalues>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <cstdlib>

namespace pcdv::algo {
namespace {

constexpr int64_t kPatch = 1024;

void fillPatch(const float* src, uint64_t n, uint64_t begin, float* buf) {
    const uint64_t take = n - begin < static_cast<uint64_t>(kPatch)
                              ? n - begin
                              : static_cast<uint64_t>(kPatch);
    for (int64_t i = 0; i < kPatch; ++i) {
        const uint64_t idx = begin + static_cast<uint64_t>(i) % take;
        buf[3 * i + 0] = src[3 * idx + 0];
        buf[3 * i + 1] = src[3 * idx + 1];
        buf[3 * i + 2] = src[3 * idx + 2];
    }
}

}  // namespace

PcdvStatus runPatchSegNet(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                          const char* algoId, int numClasses, const char* stageTag,
                          std::string* usedBackend, std::string* usedDevice) {
    std::string err;
    bool noModel = false;
    IInferenceBackend* be = loadSotaBackend(req, algoId, err, noModel, usedBackend, usedDevice);
    if (!be) return noModel ? PCDV_ERR_NO_MODEL : PCDV_ERR_BACKEND_UNAVAILABLE;

    const uint64_t n = req->input.count;
    if (n == 0 || numClasses < 2) return PCDV_ERR_INVALID_ARG;
    if (!allocLabels(out, n) || !allocScalar(out, n) || !allocXyz(out, n))
        return PCDV_ERR_EXEC_FAILED;
    copyXyz(req, out);

    std::vector<float> inBuf(3 * static_cast<size_t>(kPatch));
    std::vector<float> logits(static_cast<size_t>(kPatch) * static_cast<size_t>(numClasses));
    const std::vector<int64_t> inShape{1, kPatch, 3};
    const std::vector<int64_t> outShape{1, kPatch, numClasses};
    const std::string stagePatch = std::string(stageTag) + "-patch";
    const std::string stageDone = std::string(stageTag) + "-done";

    uint64_t done = 0;
    while (done < n) {
        if (cancelled(req)) return PCDV_ERR_ABORTED;
        fillPatch(req->input.xyz, n, done, inBuf.data());
        const PcdvStatus st = inferHostF32(be, inShape, inBuf.data(), outShape, logits.data());
        if (st != PCDV_OK) return st;
        const uint64_t take = n - done < static_cast<uint64_t>(kPatch)
                                  ? n - done
                                  : static_cast<uint64_t>(kPatch);
        for (uint64_t i = 0; i < take; ++i) {
            const float* p = logits.data() + static_cast<size_t>(i) * static_cast<size_t>(numClasses);
            int best = 0;
            float bv = p[0];
            float mx = p[0];
            for (int c = 1; c < numClasses; ++c) {
                if (p[c] > bv) { bv = p[c]; best = c; }
                if (p[c] > mx) mx = p[c];
            }
            out.out_labels[done + i] = static_cast<uint8_t>(best);
            float sum = 0.0f;
            for (int c = 0; c < numClasses; ++c) sum += std::exp(p[c] - mx);
            out.out_scalar[done + i] = sum > 0.0f ? std::exp(bv - mx) / sum : 0.0f;
        }
        done += take;
        reportProgress(req, static_cast<double>(done) / static_cast<double>(n), stagePatch.c_str());
    }
    reportProgress(req, 1.0, stageDone.c_str());
    return PCDV_OK;
}

PcdvStatus computeCurvature(const float* xyz, uint64_t n, int k, uint64_t chunkPoints,
                            const PcdvAlgoRequest* req, const char* stage,
                            std::vector<float>& curv) {
    curv.assign(static_cast<size_t>(n), 0.0f);
    if (n == 0) return PCDV_OK;
    const uint64_t cp = chunkPoints > 0 ? chunkPoints : 250000;
    std::vector<Eigen::Vector3f> pts;
    pts.reserve(static_cast<size_t>(n));
    for (uint64_t i = 0; i < n; ++i)
        pts.emplace_back(xyz[3 * i], xyz[3 * i + 1], xyz[3 * i + 2]);
    KdTree tree;
    tree.build(&pts);
    std::vector<int> idx;
    const int kk = std::max(4, std::min(k, 64));
    for (uint64_t i = 0; i < n; ++i) {
        if ((i % cp) == 0) {
            if (cancelled(req)) return PCDV_ERR_ABORTED;
            reportProgress(req, static_cast<double>(i) / static_cast<double>(n), stage);
        }
        tree.knn(pts[static_cast<size_t>(i)], kk, idx);
        if (static_cast<int>(idx.size()) < 3) continue;
        Eigen::Vector3f c = Eigen::Vector3f::Zero();
        for (int j : idx) c += pts[static_cast<size_t>(j)];
        c /= static_cast<float>(idx.size());
        Eigen::Matrix3f cov = Eigen::Matrix3f::Zero();
        for (int j : idx) {
            const Eigen::Vector3f d = pts[static_cast<size_t>(j)] - c;
            cov += d * d.transpose();
        }
        Eigen::SelfAdjointEigenSolver<Eigen::Matrix3f> es(cov);
        const float trace = static_cast<float>(es.eigenvalues().sum());
        curv[static_cast<size_t>(i)] = trace > 1e-9f ? es.eigenvalues()(0) / trace : 0.0f;
    }
    return PCDV_OK;
}

PcdvStatus computePlaneResidual(const float* xyz, uint64_t n, int k, uint64_t chunkPoints,
                                const PcdvAlgoRequest* req, const char* stage,
                                std::vector<float>& resid) {
    resid.assign(static_cast<size_t>(n), 0.0f);
    if (n == 0) return PCDV_OK;
    const uint64_t cp = chunkPoints > 0 ? chunkPoints : 250000;
    std::vector<Eigen::Vector3f> pts;
    pts.reserve(static_cast<size_t>(n));
    for (uint64_t i = 0; i < n; ++i)
        pts.emplace_back(xyz[3 * i], xyz[3 * i + 1], xyz[3 * i + 2]);
    KdTree tree;
    tree.build(&pts);
    std::vector<int> idx;
    const int kk = std::max(4, std::min(k, 64));
    for (uint64_t i = 0; i < n; ++i) {
        if ((i % cp) == 0) {
            if (cancelled(req)) return PCDV_ERR_ABORTED;
            reportProgress(req, static_cast<double>(i) / static_cast<double>(n), stage);
        }
        tree.knn(pts[static_cast<size_t>(i)], kk + 1, idx);
        Eigen::Vector3f c = Eigen::Vector3f::Zero();
        int cnt = 0;
        for (int j : idx) {
            if (j == static_cast<int>(i)) continue;  // 留一：剔除自身，拟合邻域局部平面
            c += pts[static_cast<size_t>(j)];
            ++cnt;
        }
        if (cnt < 3) continue;
        c /= static_cast<float>(cnt);
        Eigen::Matrix3f cov = Eigen::Matrix3f::Zero();
        for (int j : idx) {
            if (j == static_cast<int>(i)) continue;
            const Eigen::Vector3f d = pts[static_cast<size_t>(j)] - c;
            cov += d * d.transpose();
        }
        Eigen::SelfAdjointEigenSolver<Eigen::Matrix3f> es(cov);
        const Eigen::Vector3f nrm = es.eigenvectors().col(0);
        resid[static_cast<size_t>(i)] = std::fabs((pts[static_cast<size_t>(i)] - c).dot(nrm));
    }
    return PCDV_OK;
}

std::string paramString(const char* json, const char* key, const char* def) {
    if (!json || !key) return def ? def : "";
    const std::string s(json);
    const std::string needle = std::string("\"") + key + "\"";
    size_t p = s.find(needle);
    if (p == std::string::npos) return def ? def : "";
    p = s.find(':', p + needle.size());
    if (p == std::string::npos) return def ? def : "";
    ++p;
    while (p < s.size() && (s[p] == ' ' || s[p] == '\t')) ++p;
    if (p >= s.size() || s[p] != '"') return def ? def : "";
    ++p;
    std::string out;
    while (p < s.size() && s[p] != '"') {
        if (s[p] == '\\' && p + 1 < s.size()) {
            ++p;
            if (s[p] == 'n') out.push_back('\n');
            else if (s[p] == 't') out.push_back('\t');
            else out.push_back(s[p]);
        } else {
            out.push_back(s[p]);
        }
        ++p;
    }
    return out;
}

int promptToClassId(const std::string& prompt) {
    auto has = [&prompt](const char* kw) { return prompt.find(kw) != std::string::npos; };
    std::string lower = prompt;
    for (char& ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    auto hasLower = [&lower](const char* kw) { return lower.find(kw) != std::string::npos; };
    if (has("边缘") || has("缺损") || has("缺角") || hasLower("edge") || hasLower("chip")) return 5;
    if (has("凹坑") || has("坑") || hasLower("dent") || hasLower("pit")) return 1;
    if (has("划痕") || has("划伤") || hasLower("scratch")) return 2;
    if (has("气泡") || has("鼓包") || hasLower("bubble") || hasLower("blister")) return 3;
    if (has("异物") || has("杂质") || hasLower("foreign")) return 4;
    return 1;
}

void copyXyz(const PcdvAlgoRequest* req, PcdvAlgoOutput& out) {
    const uint64_t n = req->input.count;
    std::memcpy(out.out_xyz, req->input.xyz, sizeof(float) * static_cast<size_t>(3 * n));
}

}  // namespace pcdv::algo
