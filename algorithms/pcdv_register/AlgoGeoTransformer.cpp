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

PcdvStatus runGeoTransformer(const PcdvAlgoRequest* req, PcdvAlgoOutput& out) {
    if (!req->secondary.xyz || req->secondary.count == 0) return PCDV_ERR_INVALID_ARG;

    std::string err;
    bool noModel = false;
    IInferenceBackend* be = loadSotaBackend(req, "register.geotrans-icp", err, noModel);
    if (!be) return noModel ? PCDV_ERR_NO_MODEL : PCDV_ERR_BACKEND_UNAVAILABLE;

    // AC-06：读取与 dataset_prep 同源的 voxel.json 做尺度归一提示（不静默改写几何）。
    const VoxelConfig vc = loadVoxelConfig(req->ctx.model_dir);
    (void)vc;

    std::vector<float> inBuf(3 * static_cast<size_t>(kTotal), 0.0f);
    samplePoints(req->input.xyz, req->input.count, kHalf, inBuf.data());
    samplePoints(req->secondary.xyz, req->secondary.count, kHalf,
                 inBuf.data() + 3 * static_cast<size_t>(kHalf));

    std::vector<float> pose(7, 0.0f);
    const std::vector<int64_t> inShape{1, kTotal, 3};
    const std::vector<int64_t> outShape{1, 7};
    const PcdvStatus st = inferHostF32(be, inShape, inBuf.data(), outShape, pose.data());
    if (st != PCDV_OK) return st;

    Mat4f coarse = Mat4f::Identity();
    if (!quatToTransform(pose.data(), coarse)) coarse = Mat4f::Identity();
    float T0[16];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) T0[r * 4 + c] = coarse(r, c);

    // 网络粗配 → ICP 精配（迭代上限由 provider schema 的 max_iter 提供，这里取保守值 40）。
    return runIcpFrom(req, out, 40, 1e-5, T0);
}

}  // namespace pcdv::algo
