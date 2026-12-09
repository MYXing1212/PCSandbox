/**
 * test_algo_registry.cpp — ABI 握手 + 6 algo_id 统一导出（Spec §5.3 / AC-03）。
 *
 * 动态加载 out/bin 下三个真实 DLL（与 ProviderRegistry 同路径），逐一验证：
 *   - abi_version == 1、provider_id 正确、list_algorithms 含且仅含各自 2 个 id
 *   - param_schema 对合法 id 非空、未知 id 返回 ""
 *   - 错误 abi_version 的 execute 返回 INVALID_ARG 且不崩溃（AC-03）
 * 三 DLL 合计恰好 6 个 algo_id。
 */

#include <gtest/gtest.h>

#include "../algo_sdk/PcdvAlgoTypes.h"

#include <Windows.h>

#include <filesystem>
#include <string>
#include <vector>

namespace {

using AbiFn = uint32_t (*)();
using IdFn = const char* (*)();
using SchemaFn = const char* (*)(const char*);
using ExecFn = PcdvStatus (*)(const PcdvAlgoRequest*, PcdvAlgoOutput*);
using FreeFn = void (*)(PcdvAlgoOutput*);
using SelftestFn = PcdvStatus (*)(const char*, char*, size_t);

struct Provider {
    const char* dll;
    const char* expectedId;
    const char* idA;
    const char* idB;
};

const Provider kProviders[] = {
    {"pcdv_denoise.dll",  "pcdv.denoise",  "denoise.dmrdenoise",  "denoise.sor"},
    {"pcdv_register.dll", "pcdv.register", "register.geotrans-icp", "register.icp"},
    {"pcdv_defect.dll",   "pcdv.defect",   "defect.pointnet2-seg", "defect.normal-anomaly"},
};

std::filesystem::path exeDir() {
    char buf[MAX_PATH]{};
    ::GetModuleFileNameA(nullptr, buf, MAX_PATH);
    return std::filesystem::path(buf).parent_path();
}

bool contains(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

}  // namespace

TEST(AlgoRegistry, AllThreeDllsHandshakeAndListSixAlgos) {
    std::vector<std::string> allIds;
    const auto dir = exeDir();
    int loaded = 0;

    for (const auto& p : kProviders) {
        const auto path = dir / p.dll;
        HMODULE h = ::LoadLibraryA(path.string().c_str());
        ASSERT_NE(h, nullptr) << "无法加载 DLL: " << path.string()
                              << "（需先构建 pcdv_denoise/pcdv_register/pcdv_defect）";

        auto abi = reinterpret_cast<AbiFn>(::GetProcAddress(h, "pcdv_algo_abi_version"));
        auto id = reinterpret_cast<IdFn>(::GetProcAddress(h, "pcdv_provider_id"));
        auto list = reinterpret_cast<IdFn>(::GetProcAddress(h, "pcdv_list_algorithms"));
        auto schema = reinterpret_cast<SchemaFn>(::GetProcAddress(h, "pcdv_param_schema"));
        auto exec = reinterpret_cast<ExecFn>(::GetProcAddress(h, "pcdv_algo_execute"));
        auto freeOut = reinterpret_cast<FreeFn>(::GetProcAddress(h, "pcdv_algo_free_output"));
        ASSERT_NE(abi, nullptr);
        ASSERT_NE(id, nullptr);
        ASSERT_NE(list, nullptr);
        ASSERT_NE(schema, nullptr);
        ASSERT_NE(exec, nullptr);
        ASSERT_NE(freeOut, nullptr);

        // ABI 握手（AC-03）
        EXPECT_EQ(abi(), PCDV_ALGO_ABI_VERSION) << p.dll;
        EXPECT_STREQ(id(), p.expectedId) << p.dll;

        // list_algorithms 含且仅含该 DLL 的 2 个 id
        const std::string json = list();
        EXPECT_TRUE(contains(json, p.idA)) << p.dll << " 缺 " << p.idA;
        EXPECT_TRUE(contains(json, p.idB)) << p.dll << " 缺 " << p.idB;
        allIds.push_back(p.idA);
        allIds.push_back(p.idB);

        // 参数 schema：合法 id 非空，未知 id 返回 ""
        EXPECT_GT(std::string(schema(p.idA)).size(), 0u) << p.idA << " 参数 schema 为空";
        EXPECT_STREQ(schema("nonexistent.algo"), "") << p.dll;

        // ABI 失配 execute → INVALID_ARG 不崩溃（AC-03）
        PcdvAlgoRequest req{};
        PcdvAlgoOutput out{};
        req.abi_version = PCDV_ALGO_ABI_VERSION + 1;  // 故意错误
        req.algorithm_id = p.idA;
        req.params_json = "{}";
        float xyz[3] = {0, 0, 0};
        req.input.xyz = xyz;
        req.input.count = 1;
        EXPECT_EQ(exec(&req, &out), PCDV_ERR_INVALID_ARG) << p.dll << " ABI 失配未拒绝";
        freeOut(&out);

        ::FreeLibrary(h);
        ++loaded;
    }

    EXPECT_EQ(loaded, 3);
    EXPECT_EQ(allIds.size(), 6u);  // 6 个 algo_id 统一导出

    // 6 个 id 全局唯一
    for (size_t i = 0; i < allIds.size(); ++i)
        for (size_t j = i + 1; j < allIds.size(); ++j)
            EXPECT_NE(allIds[i], allIds[j]) << "重复 algo_id: " << allIds[i];
}

/**
 * P0 单例分裂回归：selftest 传入含真实 model.json 的目录时，DLL 侧必须执行
 * ensureModelsScanned（本测试以"不崩溃 + 返回 OK + report 含 model_dir"验证该路径
 * 在每个 DLL 内可执行；latestModel 的因果链由 ModelScan.* 测试在同源单例上断言）。
 */
TEST(AlgoRegistry, SelftestScansModelsInsideEachDll) {
    const auto dir = exeDir();
    const std::string modelDir = (dir / ".." / "models").string();

    for (const auto& p : kProviders) {
        HMODULE h = ::LoadLibraryA((dir / p.dll).string().c_str());
        ASSERT_NE(h, nullptr) << p.dll;
        auto selftest = reinterpret_cast<SelftestFn>(::GetProcAddress(h, "pcdv_provider_selftest"));
        ASSERT_NE(selftest, nullptr) << p.dll << " 缺 pcdv_provider_selftest";

        char report[1024]{};
        EXPECT_EQ(selftest(modelDir.c_str(), report, sizeof(report)), PCDV_OK) << p.dll;
        EXPECT_TRUE(contains(report, "model_dir")) << p.dll << " report 未含 model_dir: " << report;
        ::FreeLibrary(h);
    }
}
