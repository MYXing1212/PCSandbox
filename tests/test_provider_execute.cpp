/**
 * test_provider_execute.cpp — 三个算法 DLL 的真实执行冒烟测试。
 *
 * 运行时从 out/bin 动态加载 pcdv_denoise / pcdv_register / pcdv_defect，
 * 直接经 C ABI 调用 pcdv_algo_execute，验证 Provider 层的 metrics 回填、
 * 显式基线不误报回退、配准 transform 与取消令牌。
 * DLL 或模型目录缺失时跳过（GTEST_SKIP），不依赖链接期导入库。
 */

#include "PcdvAlgoTypes.h"

#include <gtest/gtest.h>

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

using ExecuteFn = PcdvStatus (*)(const PcdvAlgoRequest*, PcdvAlgoOutput*);
using FreeOutputFn = void (*)(PcdvAlgoOutput*);

struct LoadedDll {
    HMODULE mod = nullptr;
    ExecuteFn execute = nullptr;
    FreeOutputFn freeOutput = nullptr;
    bool ok() const { return mod && execute && freeOutput; }
};

fs::path exeDir() {
    char buf[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    return fs::path(buf).parent_path();
}

LoadedDll loadDll(const char* name) {
    LoadedDll d;
    d.mod = LoadLibraryA(name);
    if (!d.mod) return d;
    d.execute = reinterpret_cast<ExecuteFn>(GetProcAddress(d.mod, "pcdv_algo_execute"));
    d.freeOutput =
        reinterpret_cast<FreeOutputFn>(GetProcAddress(d.mod, "pcdv_algo_free_output"));
    return d;
}

constexpr uint64_t kN = 2000;

/** 2000 点平面网格（带轻微 z 起伏），满足 DMR/PointNet2 的 1024 点 patch 下限。 */
std::vector<float> makeGrid() {
    std::vector<float> xyz;
    xyz.reserve(kN * 3);
    for (uint64_t i = 0; i < kN; ++i) {
        const int ix = static_cast<int>(i % 50);
        const int iy = static_cast<int>(i / 50);
        xyz.push_back(static_cast<float>(ix) * 0.5f);
        xyz.push_back(static_cast<float>(iy) * 0.5f);
        xyz.push_back(0.02f * std::sin(static_cast<float>(ix)) * std::cos(static_cast<float>(iy)));
    }
    return xyz;
}

/** 源点云平移 (+0.3, -0.2, 0) 并绕 Z 微旋 2° 生成目标，供 ICP 对齐。 */
std::vector<float> makeShifted(const std::vector<float>& src) {
    const double a = 2.0 * 3.14159265358979323846 / 180.0;
    const float c = static_cast<float>(std::cos(a));
    const float s = static_cast<float>(std::sin(a));
    std::vector<float> out(src.size());
    for (size_t i = 0; i < src.size(); i += 3) {
        const float x = src[i], y = src[i + 1], z = src[i + 2];
        out[i] = c * x - s * y + 0.3f;
        out[i + 1] = s * x + c * y - 0.2f;
        out[i + 2] = z;
    }
    return out;
}

PcdvAlgoRequest makeRequest(const char* algoId, const char* params,
                            const std::vector<float>& xyz, const std::string& modelDir) {
    PcdvAlgoRequest req{};
    req.abi_version = PCDV_ALGO_ABI_VERSION;
    req.algorithm_id = algoId;
    req.params_json = params;
    req.device = PCDV_DEVICE_AUTO;
    req.input.xyz = xyz.data();
    req.input.count = xyz.size() / 3;
    req.ctx.model_dir = modelDir.c_str();
    return req;
}

std::string jsonText(const char* p) { return p ? std::string(p) : std::string(); }

bool hasKv(const std::string& metrics, const std::string& key, const std::string& value) {
    const std::string needle = "\"" + key + "\"" + ":" + value;
    return metrics.find(needle) != std::string::npos;
}

struct Env {
    fs::path modelDir;
    LoadedDll denoise, reg, defect, measure;
    bool ready() const { return !modelDir.empty() && denoise.ok() && reg.ok() && defect.ok(); }
};

Env& env() {
    static Env e = [] {
        Env x;
        const fs::path bin = exeDir();
        const fs::path m = bin / ".." / "models";
        if (fs::exists(m / "denoise.dmrdenoise") && fs::exists(m / "register")) {
            x.modelDir = fs::weakly_canonical(m);
        }
        x.denoise = loadDll("pcdv_denoise.dll");
        x.reg = loadDll("pcdv_register.dll");
        x.defect = loadDll("pcdv_defect.dll");
        x.measure = loadDll("pcdv_measure.dll");
        return x;
    }();
    return e;
}

/** 在 makeGrid 上叠加确定性高斯噪声（仅 z 向，模拟扫描仪法向噪声）。 */
std::vector<float> makeNoisyGrid(float sigma, uint32_t seed) {
    std::vector<float> xyz = makeGrid();
    std::mt19937 rng(seed);
    std::normal_distribution<float> g(0.0f, sigma);
    for (size_t i = 2; i < xyz.size(); i += 3) xyz[i] += g(rng);
    return xyz;
}

/** 输出点云对干净 GT 的 RMSE（逐点欧氏距离均方根）。 */
double rmseTo(const float* out, const std::vector<float>& clean) {
    const size_t n = clean.size() / 3;
    double s = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double dx = static_cast<double>(out[3 * i]) - clean[3 * i];
        const double dy = static_cast<double>(out[3 * i + 1]) - clean[3 * i + 1];
        const double dz = static_cast<double>(out[3 * i + 2]) - clean[3 * i + 2];
        s += dx * dx + dy * dy + dz * dz;
    }
    return std::sqrt(s / static_cast<double>(n));
}

/** 从 metrics_json 取某指标 value（形状 `"key":"<k>","value":<v>`）；找不到返回 NaN。 */
double metricValue(const std::string& metrics, const std::string& key) {
    const std::string needle = "\"key\":\"" + key + "\",\"value\":";
    const size_t p = metrics.find(needle);
    if (p == std::string::npos) return std::nan("");
    return std::strtod(metrics.c_str() + p + needle.size(), nullptr);
}

}  // namespace

TEST(ProviderExecute, DenoiseSor与Dmr真实执行并回填metrics) {
    Env& e = env();
    if (!e.ready()) GTEST_SKIP() << "算法 DLL 或模型目录缺失: " << e.modelDir.string();
    const std::vector<float> xyz = makeGrid();
    const std::string modelDir = e.modelDir.string();

    // SOR 基线：显式基线不算回退，log 不应出现"回退"提示。
    {
        PcdvAlgoRequest req = makeRequest("denoise.sor", "{\"knn\":20,\"std_mul\":1.0}", xyz, modelDir);
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.denoise.execute(&req, &out), PCDV_OK);
        EXPECT_GT(out.out_count, 0u);
        EXPECT_LE(out.out_count, kN);
        EXPECT_NE(out.out_xyz, nullptr);
        const std::string metrics = jsonText(out.metrics_json);
        const std::string log = jsonText(out.log_text);
        EXPECT_NE(metrics.find("\"points_in\":2000"), std::string::npos) << metrics;
        EXPECT_NE(metrics.find("\"points_out\""), std::string::npos) << metrics;
        EXPECT_NE(metrics.find("\"elapsed_ms\""), std::string::npos) << metrics;
        EXPECT_TRUE(hasKv(metrics, "backend", "\"classic\"")) << metrics;
        EXPECT_EQ(log.find("回退"), std::string::npos) << log;
        e.denoise.freeOutput(&out);
    }
    // DMR（DL 主算法）：无 ORT 权重时允许回退 SOR，但 metrics 必须回填真实 backend/device。
    {
        PcdvAlgoRequest req = makeRequest("denoise.dmrdenoise", "{}", xyz, modelDir);
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.denoise.execute(&req, &out), PCDV_OK);
        EXPECT_EQ(out.out_count, kN);
        const std::string metrics = jsonText(out.metrics_json);
        const std::string log = jsonText(out.log_text);
        EXPECT_NE(metrics.find("\"points_in\":2000"), std::string::npos) << metrics;
        EXPECT_NE(metrics.find("\"backend\":\""), std::string::npos) << metrics;
        EXPECT_NE(metrics.find("\"device\":\""), std::string::npos) << metrics;
        if (!log.empty()) EXPECT_NE(log.find("回退"), std::string::npos) << log;
        e.denoise.freeOutput(&out);
    }
}

TEST(ProviderExecute, RegisterIcp输出transform与points_target) {
    Env& e = env();
    if (!e.ready()) GTEST_SKIP() << "算法 DLL 或模型目录缺失";
    const std::vector<float> src = makeGrid();
    const std::vector<float> dst = makeShifted(src);
    const std::string modelDir = e.modelDir.string();
    PcdvAlgoRequest req = makeRequest("register.icp", "{\"max_iter\":50,\"tolerance\":0.0001}", src, modelDir);
    req.secondary.xyz = dst.data();
    req.secondary.count = dst.size() / 3;
    PcdvAlgoOutput out{};
    ASSERT_EQ(e.reg.execute(&req, &out), PCDV_OK);
    EXPECT_EQ(out.out_count, kN);
    for (int i = 0; i < 16; ++i) EXPECT_TRUE(std::isfinite(out.transform[i])) << i;
    // 行主序 4x4：末元素为 1，近似刚体（平移量非零但有限）
    EXPECT_FLOAT_EQ(out.transform[15], 1.0f);
    const std::string metrics = jsonText(out.metrics_json);
    const std::string log = jsonText(out.log_text);
    EXPECT_NE(metrics.find("\"points_target\":2000"), std::string::npos) << metrics;
    EXPECT_NE(metrics.find("\"backend\":\""), std::string::npos) << metrics;
    EXPECT_EQ(log.find("回退"), std::string::npos) << log;
    e.reg.freeOutput(&out);

    // 缺少目标点云：必须明确失败而非返回单位阵
    PcdvAlgoRequest bare = makeRequest("register.icp", "{}", src, modelDir);
    PcdvAlgoOutput bad{};
    EXPECT_EQ(e.reg.execute(&bare, &bad), PCDV_ERR_INVALID_ARG);
    e.reg.freeOutput(&bad);
}

TEST(ProviderExecute, DefectNormalAnomaly与PointNet2Seg输出标签) {
    Env& e = env();
    if (!e.ready()) GTEST_SKIP() << "算法 DLL 或模型目录缺失";
    const std::vector<float> xyz = makeGrid();
    const std::string modelDir = e.modelDir.string();

    // 法向异常基线
    {
        PcdvAlgoRequest req = makeRequest("defect.normal-anomaly", "{}", xyz, modelDir);
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.defect.execute(&req, &out), PCDV_OK);
        EXPECT_EQ(out.out_count, kN);
        EXPECT_NE(out.out_labels, nullptr);
        const std::string metrics = jsonText(out.metrics_json);
        EXPECT_NE(metrics.find("\"points_in\":2000"), std::string::npos) << metrics;
        EXPECT_NE(metrics.find("\"has_gt\":false"), std::string::npos) << metrics;
        EXPECT_TRUE(hasKv(metrics, "backend", "\"classic\"")) << metrics;
        e.defect.freeOutput(&out);
    }
    // PointNet2-Seg（DL 主算法）：无权重时允许回退，但标签与 metrics 必须有效。
    {
        PcdvAlgoRequest req = makeRequest(
            "defect.pointnet2-seg", "{\"num_classes\":6,\"chunk_points\":250000}", xyz, modelDir);
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.defect.execute(&req, &out), PCDV_OK);
        EXPECT_EQ(out.out_count, kN);
        EXPECT_NE(out.out_labels, nullptr);
        const std::string log = jsonText(out.log_text);
        const std::string metrics = jsonText(out.metrics_json);
        if (!log.empty()) EXPECT_NE(log.find("回退法向异常"), std::string::npos) << log;
        EXPECT_NE(metrics.find("\"has_gt\":false"), std::string::npos) << metrics;
        EXPECT_NE(metrics.find("\"backend\":\""), std::string::npos) << metrics;
        e.defect.freeOutput(&out);
    }
}

TEST(ProviderExecute, DefectSurfaceResidual检测浅凹坑并接入GT指标) {
    Env& e = env();
    if (!e.ready()) GTEST_SKIP() << "算法 DLL 或模型目录缺失";
    const std::string modelDir = e.modelDir.string();
    // 60x60 平面网格（间距 0.25mm），中心高斯凹坑（最深 0.6mm）
    std::vector<float> xyz;
    std::vector<uint8_t> gtLabels;
    const int side = 60;
    xyz.reserve(static_cast<size_t>(side) * static_cast<size_t>(side) * 3);
    for (int iy = 0; iy < side; ++iy) {
        for (int ix = 0; ix < side; ++ix) {
            const float x = (static_cast<float>(ix) - 29.5f) * 0.25f;
            const float y = (static_cast<float>(iy) - 29.5f) * 0.25f;
            const float r2 = x * x + y * y;
            xyz.push_back(x);
            xyz.push_back(y);
            xyz.push_back(-0.6f * std::exp(-r2 / 2.0f));
            gtLabels.push_back(r2 <= 1.5f * 1.5f ? 1 : 0);
        }
    }
    const uint64_t n = static_cast<uint64_t>(side) * static_cast<uint64_t>(side);
    PcdvAlgoRequest req = makeRequest(
        "defect.surface-residual",
        "{\"defect_depth\":0.15,\"capture_radius\":2.5,\"normal_angle_deg\":50.0,\"max_planes\":2,"
        "\"max_cylinders\":0,\"max_spheres\":0,\"min_inliers\":200,\"iterations\":80,"
        "\"min_cluster_points\":4}",
        xyz, modelDir);
    req.secondary.xyz = xyz.data();
    req.secondary.count = n;
    req.secondary.labels = gtLabels.data();
    PcdvAlgoOutput out{};
    ASSERT_EQ(e.defect.execute(&req, &out), PCDV_OK);
    EXPECT_EQ(out.out_count, n);
    ASSERT_NE(out.out_labels, nullptr);
    ASSERT_NE(out.out_scalar, nullptr);
    uint64_t pit = 0;
    float maxDepth = 0.0f;
    for (uint64_t i = 0; i < n; ++i) {
        if (out.out_labels[i] == 1) ++pit;
        EXPECT_TRUE(out.out_labels[i] == 0 || out.out_labels[i] == 1)
            << static_cast<int>(out.out_labels[i]);
        if (out.out_scalar[i] > maxDepth) maxDepth = out.out_scalar[i];
    }
    EXPECT_GT(pit, 50u);
    EXPECT_LT(pit, n / 4) << "平坦区域不应被标为缺陷";
    EXPECT_GT(maxDepth, 0.45f);
    const std::string metrics = jsonText(out.metrics_json);
    EXPECT_NE(metrics.find("\"has_gt\":true"), std::string::npos) << metrics;
    EXPECT_NE(metrics.find("\"planes\":1"), std::string::npos) << metrics;
    EXPECT_NE(metrics.find("\"defect_clusters\":1"), std::string::npos) << metrics;
    EXPECT_NE(metrics.find("\"precision\""), std::string::npos) << metrics;
    EXPECT_NE(metrics.find("\"recall_c1\""), std::string::npos) << metrics;
    EXPECT_NE(metrics.find("\"instance_iou\""), std::string::npos) << metrics;
    EXPECT_EQ(jsonText(out.log_text).find("回退"), std::string::npos);
    e.defect.freeOutput(&out);
}

TEST(ProviderExecute, 取消令牌返回ABORTED) {
    Env& e = env();
    if (!e.ready()) GTEST_SKIP() << "算法 DLL 或模型目录缺失";
    const std::vector<float> xyz = makeGrid();
    const std::string modelDir = e.modelDir.string();
    volatile int32_t cancel = 1;
    PcdvAlgoRequest req = makeRequest("denoise.sor", "{\"knn\":20,\"std_mul\":1.0}", xyz, modelDir);
    req.ctx.cancel_flag = &cancel;
    PcdvAlgoOutput out{};
    EXPECT_EQ(e.denoise.execute(&req, &out), PCDV_ERR_ABORTED);
    e.denoise.freeOutput(&out);
}

TEST(ProviderExecute, DenoiseScoreRorAndUpsample) {
    Env& e = env();
    if (!e.ready()) GTEST_SKIP() << "算法 DLL 或模型目录缺失";
    const std::vector<float> xyz = makeGrid();
    const std::string modelDir = e.modelDir.string();

    // ScoreDenoise（DL）：无权重时回退 ROR 并在 log_text 明示
    {
        PcdvAlgoRequest req = makeRequest("denoise.score-denoise", "{}", xyz, modelDir);
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.denoise.execute(&req, &out), PCDV_OK);
        EXPECT_GT(out.out_count, 0u);
        EXPECT_LE(out.out_count, kN);
        EXPECT_NE(out.out_xyz, nullptr);
        const std::string log = jsonText(out.log_text);
        EXPECT_NE(log.find("回退 ROR"), std::string::npos) << log;
        const std::string metrics = jsonText(out.metrics_json);
        EXPECT_TRUE(hasKv(metrics, "backend", "\"classic\"")) << metrics;
        e.denoise.freeOutput(&out);
    }
    // ROR 显式基线：不算回退
    {
        PcdvAlgoRequest req = makeRequest("denoise.ror", "{\"knn\":8,\"radius_mul\":1.5}", xyz, modelDir);
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.denoise.execute(&req, &out), PCDV_OK);
        EXPECT_GT(out.out_count, 0u);
        EXPECT_LE(out.out_count, kN);
        EXPECT_EQ(jsonText(out.log_text).find("回退"), std::string::npos);
        e.denoise.freeOutput(&out);
    }
    // Upsample（DL）：无权重时回退几何细分，输出点数为 factor * N
    {
        PcdvAlgoRequest req = makeRequest("denoise.upsample", "{\"factor\":2}", xyz, modelDir);
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.denoise.execute(&req, &out), PCDV_OK);
        EXPECT_EQ(out.out_count, kN * 2);
        EXPECT_NE(out.out_xyz, nullptr);
        const std::string log = jsonText(out.log_text);
        EXPECT_NE(log.find("回退"), std::string::npos) << log;
        e.denoise.freeOutput(&out);
    }
}

TEST(ProviderExecute, DenoiseDsNetRoutingDenoise) {
    Env& e = env();
    if (!e.ready()) GTEST_SKIP() << "算法 DLL 或模型目录缺失";
    const std::vector<float> clean = makeGrid();  // 2000 点平面网格（间距 0.5，z 向轻微起伏）
    const std::string modelDir = e.modelDir.string();
    const auto runOnce = [&](const std::vector<float>& xyz, PcdvAlgoOutput& out,
                             const char* params, const volatile int32_t* cancel = nullptr) {
        PcdvAlgoRequest req = makeRequest("denoise.dsnet", params, xyz, modelDir);
        req.ctx.cancel_flag = cancel;
        return e.denoise.execute(&req, &out);
    };

    // 1) 干净输入：ρ 应接近 1 → 决策起始层=1（只用 1 级），输出几乎不破坏形状
    double cleanStage = 0.0, cleanRho = 0.0;
    {
        PcdvAlgoOutput out{};
        ASSERT_EQ(runOnce(clean, out, "{}"), PCDV_OK);
        ASSERT_EQ(out.out_count, kN);
        ASSERT_NE(out.out_xyz, nullptr);
        const std::string metrics = jsonText(out.metrics_json);
        const std::string log = jsonText(out.log_text);
        EXPECT_TRUE(hasKv(metrics, "backend", "\"classic\"")) << metrics;
        EXPECT_TRUE(hasKv(metrics, "device", "\"cpu\"")) << metrics;
        EXPECT_TRUE(hasKv(metrics, "points_in", "2000")) << metrics;
        EXPECT_TRUE(hasKv(metrics, "points_out", "2000")) << metrics;
        EXPECT_NE(metrics.find("\"elapsed_ms\""), std::string::npos) << metrics;
        EXPECT_NE(log.find("DSNet 解析移植"), std::string::npos) << log;
        EXPECT_NE(log.find("层分布"), std::string::npos) << log;
        EXPECT_EQ(log.find("回退"), std::string::npos) << log;
        cleanStage = metricValue(metrics, "stage_mean");
        cleanRho = metricValue(metrics, "rho_mean");
        ASSERT_FALSE(std::isnan(cleanStage)) << metrics;
        ASSERT_FALSE(std::isnan(cleanRho)) << metrics;
        EXPECT_GE(cleanRho, 0.95) << "干净平面 ρ 应接近 1";
        EXPECT_LE(cleanStage, 1.2) << "干净样本应路由到第 1 级（stage_mean≈1）";
        const double drift = rmseTo(out.out_xyz, clean);
        std::printf("[dsnet] clean rho=%.3f stage=%.2f drift=%.5f\n", cleanRho, cleanStage, drift);
        EXPECT_LT(drift, 0.02) << "干净输入不应被明显改动";
        e.denoise.freeOutput(&out);
    }

    // 2) 中度噪声：ρ 下降 → 路由层数上升，RMSE 对干净 GT 明显下降
    const std::vector<float> noisyMid = makeNoisyGrid(0.12f, 20261231u);
    double midStage = 0.0, midRho = 0.0;
    {
        PcdvAlgoOutput out{};
        ASSERT_EQ(runOnce(noisyMid, out, "{}"), PCDV_OK);
        const double rmseIn = rmseTo(noisyMid.data(), clean);
        const double rmseOut = rmseTo(out.out_xyz, clean);
        const std::string metrics = jsonText(out.metrics_json);
        midStage = metricValue(metrics, "stage_mean");
        midRho = metricValue(metrics, "rho_mean");
        ASSERT_FALSE(std::isnan(midStage)) << metrics;
        std::printf("[dsnet] noisy(sigma=0.12) rho=%.3f stage=%.2f rmse %.4f -> %.4f (%.0f%%)\n",
                    midRho, midStage, rmseIn, rmseOut, 100.0 * (1.0 - rmseOut / std::max(rmseIn, 1e-9)));
        EXPECT_LT(midRho, cleanRho) << "噪声越大初始 ρ 越低";
        EXPECT_LT(rmseOut, rmseIn) << "DSNet 应降低噪声";
        e.denoise.freeOutput(&out);
    }

    // 3) 强噪声：路由应使用更多级（stage_mean > 1），降噪幅度更明显
    const std::vector<float> noisyStrong = makeNoisyGrid(0.25f, 20261232u);
    {
        PcdvAlgoOutput out{};
        ASSERT_EQ(runOnce(noisyStrong, out, "{}"), PCDV_OK);
        const double rmseIn = rmseTo(noisyStrong.data(), clean);
        const double rmseOut = rmseTo(out.out_xyz, clean);
        const std::string metrics = jsonText(out.metrics_json);
        const std::string log = jsonText(out.log_text);
        const double stage = metricValue(metrics, "stage_mean");
        const double rho = metricValue(metrics, "rho_mean");
        std::printf("[dsnet] noisy(sigma=0.25) rho=%.3f stage=%.2f rmse %.4f -> %.4f (%.0f%%)\n", rho, stage,
                    rmseIn, rmseOut, 100.0 * (1.0 - rmseOut / std::max(rmseIn, 1e-9)));
        EXPECT_LT(rho, midRho);
        EXPECT_GT(stage, cleanStage + 0.3) << "强噪声应触发多级路由";
        EXPECT_LE(stage, 4.01);
        EXPECT_LT(rmseOut, rmseIn * 0.92) << "强噪声下 RMSE 应至少下降 8%";
        // 输出仍为固定点数（补丁拼接不增删点），且 log 给出路由统计
        EXPECT_EQ(out.out_count, kN);
        EXPECT_NE(log.find("平均层数"), std::string::npos) << log;
        e.denoise.freeOutput(&out);
    }

    // 4) 确定性：同输入同参数两次执行逐字节一致（固定 FPS 起点 + 无随机数）
    {
        PcdvAlgoOutput a{}, b{};
        ASSERT_EQ(runOnce(noisyStrong, a, "{}"), PCDV_OK);
        ASSERT_EQ(runOnce(noisyStrong, b, "{}"), PCDV_OK);
        ASSERT_EQ(a.out_count, b.out_count);
        EXPECT_EQ(std::memcmp(a.out_xyz, b.out_xyz, static_cast<size_t>(a.out_count) * 3 * sizeof(float)), 0);
        e.denoise.freeOutput(&a);
        e.denoise.freeOutput(&b);
    }

    // 5) 参数生效：缩小补丁/种子密度仍应成功且保持点数
    {
        PcdvAlgoOutput out{};
        ASSERT_EQ(runOnce(clean, out, "{\"patch_size\":500,\"seed_k\":2,\"num_modules\":2}"), PCDV_OK);
        EXPECT_EQ(out.out_count, kN);
        const std::string log = jsonText(out.log_text);
        EXPECT_NE(log.find("L1="), std::string::npos) << log;
        EXPECT_NE(log.find("L3=0"), std::string::npos) << "num_modules=2 时不应有补丁路由到 L3/L4: " << log;
        e.denoise.freeOutput(&out);
    }

    // 6) 取消令牌：分块边界返回 ABORTED
    {
        volatile int32_t cancel = 1;
        PcdvAlgoOutput out{};
        EXPECT_EQ(runOnce(noisyStrong, out, "{}", &cancel), PCDV_ERR_ABORTED);
        e.denoise.freeOutput(&out);
    }
}

TEST(ProviderExecute, RegisterQualityEval输出质量分) {
    Env& e = env();
    if (!e.ready()) GTEST_SKIP() << "算法 DLL 或模型目录缺失";
    const std::vector<float> src = makeGrid();
    const std::vector<float> dst = makeShifted(src);
    const std::string modelDir = e.modelDir.string();
    PcdvAlgoRequest req = makeRequest(
        "register.quality-eval", "{\"max_iter\":20,\"tolerance\":0.0001,\"inlier_dist\":5.0}",
        src, modelDir);
    req.secondary.xyz = dst.data();
    req.secondary.count = dst.size() / 3;
    PcdvAlgoOutput out{};
    ASSERT_EQ(e.reg.execute(&req, &out), PCDV_OK);
    EXPECT_EQ(out.out_count, kN);
    const std::string metrics = jsonText(out.metrics_json);
    EXPECT_NE(metrics.find("\"quality_score\""), std::string::npos) << metrics;
    EXPECT_NE(metrics.find("\"overlap\""), std::string::npos) << metrics;
    EXPECT_NE(metrics.find("\"inlier_rmse\""), std::string::npos) << metrics;
    EXPECT_EQ(jsonText(out.log_text).find("回退"), std::string::npos);
    e.reg.freeOutput(&out);
}

TEST(ProviderExecute, DefectAnomaly3DPtv3AndInstanceSeg) {
    Env& e = env();
    if (!e.ready()) GTEST_SKIP() << "算法 DLL 或模型目录缺失";
    const std::vector<float> xyz = makeGrid();
    const std::string modelDir = e.modelDir.string();

    // 3D 无监督异常（DL）：无权重回退局部平面残差基线
    {
        PcdvAlgoRequest req = makeRequest(
            "defect.anomaly-3d", "{\"contamination\":0.02,\"threshold\":0.0}", xyz, modelDir);
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.defect.execute(&req, &out), PCDV_OK);
        EXPECT_EQ(out.out_count, kN);
        EXPECT_NE(out.out_labels, nullptr);
        EXPECT_NE(out.out_scalar, nullptr);
        const std::string log = jsonText(out.log_text);
        EXPECT_NE(log.find("回退"), std::string::npos) << log;
        e.defect.freeOutput(&out);
    }
    // PointTransformer V3（DL）：无权重回退法向异常
    {
        PcdvAlgoRequest req = makeRequest("defect.ptv3-seg", "{}", xyz, modelDir);
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.defect.execute(&req, &out), PCDV_OK);
        EXPECT_EQ(out.out_count, kN);
        EXPECT_NE(out.out_labels, nullptr);
        const std::string log = jsonText(out.log_text);
        EXPECT_NE(log.find("回退"), std::string::npos) << log;
        e.defect.freeOutput(&out);
    }
    // 实例分割：输入 labels 前景分两簇 → instances == 2
    {
        std::vector<uint8_t> labels(kN, 0);
        for (uint64_t i = 0; i < 10; ++i) {
            labels[i] = 1;          // 簇 A：y=0 行前 10 点
            labels[1900 + i] = 1;   // 簇 B：y=19 行前 10 点（与 A 相距甚远）
        }
        PcdvAlgoRequest req = makeRequest(
            "defect.instance-seg", "{\"radius\":0.0,\"min_points\":5}", xyz, modelDir);
        req.input.labels = labels.data();
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.defect.execute(&req, &out), PCDV_OK);
        EXPECT_EQ(out.out_count, kN);
        ASSERT_NE(out.out_labels, nullptr);
        EXPECT_GT(out.out_labels[0], 0);
        EXPECT_GT(out.out_labels[1900], 0);
        EXPECT_EQ(out.out_labels[0], out.out_labels[5]);
        EXPECT_NE(out.out_labels[0], out.out_labels[1900]);
        const std::string metrics = jsonText(out.metrics_json);
        EXPECT_TRUE(hasKv(metrics, "instances", "2")) << metrics;
        e.defect.freeOutput(&out);
    }
}

TEST(ProviderExecute, DefectMultimodalAndTextPrompt) {
    Env& e = env();
    if (!e.ready()) GTEST_SKIP() << "算法 DLL 或模型目录缺失";
    const std::vector<float> xyz = makeGrid();
    const std::string modelDir = e.modelDir.string();

    // 多模态：无深度图 → 回退曲率基线并明示
    {
        PcdvAlgoRequest req = makeRequest("defect.multimodal-seg", "{}", xyz, modelDir);
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.defect.execute(&req, &out), PCDV_OK);
        EXPECT_EQ(out.out_count, kN);
        EXPECT_NE(out.out_labels, nullptr);
        const std::string log = jsonText(out.log_text);
        EXPECT_NE(log.find("回退"), std::string::npos) << log;
        EXPECT_NE(log.find("曲率"), std::string::npos) << log;
        const std::string metrics = jsonText(out.metrics_json);
        EXPECT_NE(metrics.find("\"has_depth\":false"), std::string::npos) << metrics;
        e.defect.freeOutput(&out);
    }
    // 多模态：带小深度图 → 回退深度融合基线
    {
        std::vector<uint16_t> depth(16, 0);
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                depth[static_cast<size_t>(static_cast<size_t>(y) * 4 + static_cast<size_t>(x))] =
                    static_cast<uint16_t>(1000 + 200 * x + 50 * y);
        PcdvAlgoRequest req = makeRequest("defect.multimodal-seg", "{}", xyz, modelDir);
        req.depth.depth = depth.data();
        req.depth.w = 4;
        req.depth.h = 4;
        req.depth.scale = 1.0f;
        req.depth.offset = 0.0f;
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.defect.execute(&req, &out), PCDV_OK);
        EXPECT_EQ(out.out_count, kN);
        EXPECT_NE(out.out_labels, nullptr);
        const std::string log = jsonText(out.log_text);
        EXPECT_NE(log.find("回退"), std::string::npos) << log;
        EXPECT_NE(log.find("深度"), std::string::npos) << log;
        const std::string metrics = jsonText(out.metrics_json);
        EXPECT_NE(metrics.find("\"has_depth\":true"), std::string::npos) << metrics;
        e.defect.freeOutput(&out);
    }
    // 文本提示分割：划线类提示 + 极低阈值 → 仅输出 0/2 且存在 2
    {
        std::vector<float> bumpy = makeGrid();
        for (uint64_t i = 0; i < kN; i += 7) bumpy[3 * i + 2] += 0.3f;  // 制造局部曲率异常
        PcdvAlgoRequest req = makeRequest(
            "defect.text-prompt-seg",
            "{\"prompt\":\"划痕\",\"threshold\":0.000001,\"chunk_points\":250000}", bumpy, modelDir);
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.defect.execute(&req, &out), PCDV_OK);
        EXPECT_EQ(out.out_count, kN);
        ASSERT_NE(out.out_labels, nullptr);
        uint64_t hits = 0;
        for (uint64_t i = 0; i < kN; ++i) {
            EXPECT_TRUE(out.out_labels[i] == 0 || out.out_labels[i] == 2) << static_cast<int>(out.out_labels[i]);
            if (out.out_labels[i] == 2) ++hits;
        }
        EXPECT_GT(hits, 0u);
        const std::string log = jsonText(out.log_text);
        EXPECT_NE(log.find("回退"), std::string::npos) << log;
        const std::string metrics = jsonText(out.metrics_json);
        EXPECT_TRUE(hasKv(metrics, "backend", "\"classic\"")) << metrics;
        e.defect.freeOutput(&out);
    }
    // 空提示 → INVALID_ARG
    {
        PcdvAlgoRequest req = makeRequest("defect.text-prompt-seg", "{\"prompt\":\"\"}", xyz, modelDir);
        PcdvAlgoOutput out{};
        EXPECT_EQ(e.defect.execute(&req, &out), PCDV_ERR_INVALID_ARG);
        e.defect.freeOutput(&out);
    }
}

TEST(ProviderExecute, MeasurePrimitiveSegAndDimensions) {
    Env& e = env();
    if (!e.ready() || !e.measure.ok()) GTEST_SKIP() << "算法 DLL 或模型目录缺失";
    const std::vector<float> xyz = makeGrid();
    const std::string modelDir = e.modelDir.string();

    // 基元分割：网格近平面 → 至少识别 1 个平面
    {
        PcdvAlgoRequest req = makeRequest(
            "measure.primitive-seg",
            "{\"max_planes\":2,\"distance_threshold\":0.05,\"min_inliers\":50,\"iterations\":100}",
            xyz, modelDir);
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.measure.execute(&req, &out), PCDV_OK);
        EXPECT_EQ(out.out_count, kN);
        ASSERT_NE(out.out_labels, nullptr);
        uint64_t assigned = 0;
        for (uint64_t i = 0; i < kN; ++i)
            if (out.out_labels[i] != 0) ++assigned;
        EXPECT_GT(assigned, 0u);
        const std::string metrics = jsonText(out.metrics_json);
        EXPECT_NE(metrics.find("\"planes\""), std::string::npos) << metrics;
        EXPECT_TRUE(hasKv(metrics, "planes", "1")) << metrics;
        EXPECT_NE(metrics.find("\"inlier_ratio\""), std::string::npos) << metrics;
        e.measure.freeOutput(&out);
    }
    // 尺寸测量：PCA 定向包围盒 + AABB + 厚度/平面度
    {
        PcdvAlgoRequest req = makeRequest("measure.dimensions", "{}", xyz, modelDir);
        PcdvAlgoOutput out{};
        ASSERT_EQ(e.measure.execute(&req, &out), PCDV_OK);
        EXPECT_EQ(out.out_count, kN);
        EXPECT_NE(out.out_scalar, nullptr);
        const std::string metrics = jsonText(out.metrics_json);
        EXPECT_NE(metrics.find("\"extent_x\""), std::string::npos) << metrics;
        EXPECT_NE(metrics.find("\"thickness\""), std::string::npos) << metrics;
        EXPECT_NE(metrics.find("\"flatness\""), std::string::npos) << metrics;
        EXPECT_NE(metrics.find("\"aabb_x\""), std::string::npos) << metrics;
        EXPECT_EQ(jsonText(out.log_text).find("回退"), std::string::npos);
        e.measure.freeOutput(&out);
    }
}
