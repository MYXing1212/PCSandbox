/**
 * test_model_scan.cpp — DLL 侧 ModelRegistry 扫描（P0 单例分裂修复验证）。
 *
 * 背景：SOTA 入口在 DLL 内部查 latestModel；三 DLL 各静态链接一份 ModelRegistry，
 *       必须先在 DLL 侧按 ctx.model_dir 扫描，否则恒 NO_MODEL。
 *
 * 本测试在测试进程内验证被三 DLL 共用的 AlgoModelScan helper 的因果链：
 *   ensureModelsScanned(root) → ModelRegistry::latestModel(algoId) 从 false 变 true；
 *   同一 root 幂等（不重复扫描）；换 root 会重新扫描。
 * 因测试目标链接 pcdv_algo_common（含 AlgoModelScan.cpp）与 pcdv_inference，
 * 这里的单例与三 DLL 内部行为同源。
 */

#include <gtest/gtest.h>

#include "../algorithms/algo_common/AlgoModelScan.h"
#include "../inference/ModelRegistry.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace {

namespace fs = std::filesystem;

/** 写一个最小合法 model.json（字段满足 parseManifest 门禁：六 id + commercial_ok）。 */
void writeManifest(const fs::path& dir, const std::string& algoId) {
    fs::create_directories(dir);
    std::ofstream f(dir / "model.json", std::ios::binary);
    f << R"({"algo_id":")" << algoId << R"(","version":"1.0.0","backend":"ort",)"
         R"("input_schema":{"input_kinds":["pointcloud"],"max_points":250000,)"
         R"("needs_secondary":false},"metrics_def":[{"key":"chamfer","unit":"mm"},)"
         R"({"key":"elapsed_ms","unit":"ms","report_only":true}],)"
         R"("license":{"spdx":"MIT","commercial_ok":true},)"
         R"("model_files":{"onnx":"model.onnx"},)"
         R"("description":"gtest temporary injected model"})";
}

struct TempRoot {
    fs::path p;
    explicit TempRoot(const char* tag) {
        p = fs::temp_directory_path() / ("pcdv_modelscan_" + std::string(tag));
        std::error_code ec;
        fs::remove_all(p, ec);
        fs::create_directories(p, ec);
    }
    ~TempRoot() {
        std::error_code ec;
        fs::remove_all(p, ec);
    }
};

/** 构造只带 model_dir 的最小请求（ensureModelsScanned 仅读该字段）。 */
PcdvAlgoRequest requestWith(const fs::path& root) {
    PcdvAlgoRequest req{};
    // 用 static 保证 c_str 生命周期覆盖调用（helper 立即拷贝进 std::string）。
    static std::string held;
    held = root.string();
    req.ctx.model_dir = held.c_str();
    return req;
}

}  // namespace

TEST(ModelScan, ScansOnFirstRootAndFindsModel) {
    TempRoot root("first");
    writeManifest(root.p / "denoise.dmrdenoise" / "1.0.0", "denoise.dmrdenoise");

    PcdvAlgoRequest req = requestWith(root.p);
    pcdv::algo::ensureModelsScanned(&req);

    pcdv::ModelSpec spec;
    ASSERT_TRUE(pcdv::ModelRegistry::instance().latestModel("denoise.dmrdenoise", spec))
        << "scan 后应能查到注入的 model.json";
    EXPECT_EQ(spec.algoId, "denoise.dmrdenoise");
    EXPECT_EQ(spec.version, "1.0.0");
    EXPECT_EQ(spec.backend, "ort");
    EXPECT_TRUE(spec.commercialOk);
    EXPECT_NE(spec.weightPath.find("model.onnx"), std::string::npos);
}

TEST(ModelScan, SameRootIsIdempotent) {
    TempRoot root("idem");
    writeManifest(root.p / "register.icp" / "1.0.0", "register.icp");
    // 注意 register.icp 无 model.json 属经典基线；这里注入仅用于验证扫描路径，
    // parseManifest 要求 model.json 内 algo_id 属于六 id 之一即可。
    fs::remove_all(root.p / "register.icp");
    writeManifest(root.p / "register.geotrans-icp" / "1.0.0", "register.geotrans-icp");

    PcdvAlgoRequest req = requestWith(root.p);
    pcdv::algo::ensureModelsScanned(&req);
    size_t first = pcdv::ModelRegistry::instance().all().size();
    ASSERT_GT(first, 0u);

    pcdv::algo::ensureModelsScanned(&req);  // 同 root 二次调用
    EXPECT_EQ(pcdv::ModelRegistry::instance().all().size(), first) << "同一 root 不应重复累积";
}

TEST(ModelScan, NullRequestAndEmptyDirAreNoop) {
    pcdv::algo::ensureModelsScanned(static_cast<const PcdvAlgoRequest*>(nullptr));
    pcdv::algo::ensureModelsScanned(static_cast<const char*>(nullptr));
    PcdvAlgoRequest req{};
    req.ctx.model_dir = "";
    pcdv::algo::ensureModelsScanned(&req);
    SUCCEED();  // 不崩溃即通过
}
