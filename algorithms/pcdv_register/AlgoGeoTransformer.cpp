/** AlgoGeoTransformer.cpp — 深度配准网络粗配 + ICP 精配（无模型/后端 → 回退纯 ICP）。 */

#include "AlgoGeoTransformer.h"

#include "AlgoIcp.h"
#include "RegisterPreprocess.h"
#include "../../../common/Se3.h"
#include "../algo_common/AlgoInfer.h"
#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"

#include <Eigen/Core>
#include <Eigen/Geometry>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace pcdv::algo {
namespace {

constexpr int64_t kHalf = 512;                       // 每侧采样点数（模型输入前半 src / 后半 tgt）
constexpr int64_t kTotal = 2 * kHalf;

/** 均匀采样（不足则循环补齐）到 count 点，写入 buf[0..3*count)。 */
void samplePoints(const float* src, uint64_t n, int64_t count, float* buf) {
    if (n == 0) return;
    for (int64_t i = 0; i < count; ++i) {
        const uint64_t idx = (static_cast<uint64_t>(i) * n) / static_cast<uint64_t>(count);
        buf[3 * i + 0] = src[3 * idx + 0];
        buf[3 * i + 1] = src[3 * idx + 1];
        buf[3 * i + 2] = src[3 * idx + 2];
    }
}

/** 模型输出 (w,x,y,z,tx,ty,tz) → 4x4 行主序刚体变换（q = R*p + t）。 */
bool quatToTransform(const float* v, Mat4f& T) {
    const float nrm = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2] + v[3] * v[3]);
    if (!(std::isfinite(nrm)) || nrm < 1e-6f) return false;  // 退化四元数 → 交给纯 ICP
    const Eigen::Quaternionf q(v[0] / nrm, v[1] / nrm, v[2] / nrm, v[3] / nrm);
    const Eigen::Matrix3f R = q.toRotationMatrix();
    T = Mat4f::Identity();
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) T(r, c) = R(r, c);
        T(r, 3) = v[4 + r];
    }
    return std::isfinite(static_cast<double>(T(0, 3))) &&
           std::isfinite(static_cast<double>(T(1, 3))) &&
           std::isfinite(static_cast<double>(T(2, 3)));
}

}  // namespace

PcdvStatus runGeoTransformer(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                             int maxIter, double tolerance, double voxelCm,
                             GeoRunInfo* info) {
    if (!req->secondary.xyz || req->secondary.count == 0) return PCDV_ERR_INVALID_ARG;

    std::string err;
    bool noModel = false;
    std::string usedBackend, usedDevice;
    IInferenceBackend* be = loadSotaBackend(req, "register.geotrans-icp", err, noModel,
                                            &usedBackend, &usedDevice);
    if (!be) return noModel ? PCDV_ERR_NO_MODEL : PCDV_ERR_BACKEND_UNAVAILABLE;
    if (info) {
        info->usedBackend = usedBackend;
        info->usedDevice = usedDevice;
    }

    // AC-06：体素尺度与 dataset_prep 同源（models/register/voxel.json）；
    // schema 的 voxel_cm 允许按工件复核，非法值回退到 manifest。
    const VoxelConfig vc = loadVoxelConfig(req->ctx.model_dir);
    double effectiveVoxelCm = voxelCm;
    if (!(effectiveVoxelCm > 0.0) || !std::isfinite(effectiveVoxelCm))
        effectiveVoxelCm = vc.loaded ? vc.voxelSizeCm : 2.5;

    // 尺度归一：点云平均间距与训练体素不一致时，把网络输入整体缩放到训练尺度；
    // 网络输出的平移量再除回原始单位。只作用于推理期临时缓冲，不改调用方原始几何，
    // 并在 log_text 明示缩放因子（AC-06 不静默换算）。
    const double factor = normalizeScale(req->input, effectiveVoxelCm);
    const float s = (factor > 0.0 && std::isfinite(factor)) ? static_cast<float>(factor) : 1.0f;
    if (info && std::abs(s - 1.0f) > 1e-6f) {
        char buf[192];
        const int n = std::snprintf(
            buf, sizeof(buf),
            "体素尺度归一：点云间距与 %.2fcm 训练体素不一致，推理期输入缩放 ×%.3f（原始几何不变）",
            effectiveVoxelCm, static_cast<double>(s));
        info->hint = n > 0 ? std::string(buf) : std::string();
    }

    std::vector<float> inBuf(3 * static_cast<size_t>(kTotal), 0.0f);
    samplePoints(req->input.xyz, req->input.count, kHalf, inBuf.data());
    samplePoints(req->secondary.xyz, req->secondary.count, kHalf,
                 inBuf.data() + 3 * static_cast<size_t>(kHalf));
    if (s != 1.0f) {
        for (float& v : inBuf) v *= s;
    }

    std::vector<float> pose(7, 0.0f);
    const std::vector<int64_t> inShape{1, kTotal, 3};
    const std::vector<int64_t> outShape{1, 7};
    const PcdvStatus st = inferHostF32(be, inShape, inBuf.data(), outShape, pose.data());
    if (st != PCDV_OK) return st;

    Mat4f coarse = Mat4f::Identity();
    if (!quatToTransform(pose.data(), coarse)) coarse = Mat4f::Identity();
    if (s != 1.0f) {
        // 缩放空间中的平移 t' = s·t → 还原到原始单位 t = t' / s（旋转不受缩放影响）
        for (int r = 0; r < 3; ++r) coarse(r, 3) /= s;
    }
    float T0[16];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) T0[r * 4 + c] = coarse(r, c);

    // 网络粗配 → ICP 精配（迭代上限/容差来自参数 schema，不再写死）。
    const int iter = maxIter > 0 ? maxIter : 100;
    const double tol = tolerance > 0.0 ? tolerance : 1e-4;
    return runIcpFrom(req, out, iter, tol, T0);
}

}  // namespace pcdv::algo
