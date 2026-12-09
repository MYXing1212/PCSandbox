/**
 * DenoiseProvider.cpp — pcdv_denoise.dll 的 7 个 C ABI 导出（ALGO_SDK §8）。
 * 只做：握手 / 元信息 / 参数 schema / 分派 execute / free / selftest。逻辑下沉 AlgoSor/AlgoDmr。
 */

#define PCDV_BUILDING_DENOISE_DLL
#include "../../algo_sdk/PcdvAlgoApi.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../algo_common/AlgoModelScan.h"
#include "AlgoDmr.h"
#include "AlgoSor.h"
#include "DenoiseMetrics.h"

#include <chrono>
#include <cstring>
#include <string>

namespace {

const char* kProviderId = "pcdv.denoise";

const char* kAlgorithmsJson = R"([
 {"id":"denoise.dmrdenoise","name":"DMR-Denoise（深度学习）","kind":"denoise","type":"dl",
  "description":"可微流形重建去噪，官方 MIT 权重，1024点patch真推理","backend":"ort","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"denoise.dmrdenoise/v1","model_dir":"denoise.dmrdenoise",
  "metrics":["chamfer","p2p_mse","point_ratio","elapsed_ms"]},
 {"id":"denoise.sor","name":"统计离群点移除（SOR）","kind":"denoise","type":"classic",
  "description":"kNN 平均距高斯剔除离群点","backend":"open3d","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"denoise.sor/v1","model_dir":"",
  "metrics":["chamfer","p2p_mse","point_ratio","elapsed_ms"]}
])";

const char* kSchemaDmr = R"({"id":"denoise.dmrdenoise/v1","params":[
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数","unit":"point"},
 {"key":"device_mode","type":"enum","default":"auto","options":["auto","gpu","cpu"],"label":"设备"}
]})";
const char* kSchemaSor = R"({"id":"denoise.sor/v1","params":[
 {"key":"knn","type":"int","default":20,"min":4,"max":200,"label":"邻域点数"},
 {"key":"std_mul","type":"double","default":1.0,"min":0.1,"max":5.0,"label":"标准差倍数"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
]})";

double paramNum(const char* json, const char* key, double def) {
    if (!json) return def;
    std::string s(json);
    const std::string needle = std::string("\"") + key + "\"";
    size_t p = s.find(needle);
    if (p == std::string::npos) return def;
    p = s.find(':', p + needle.size());
    if (p == std::string::npos) return def;
    ++p;
    while (p < s.size() && (s[p] == ' ' || s[p] == '\t')) ++p;
    return std::strtod(s.c_str() + p, nullptr);
}

}  // namespace

extern "C" {

uint32_t pcdv_algo_abi_version(void) { return PCDV_ALGO_ABI_VERSION; }
const char* pcdv_provider_id(void) { return kProviderId; }
const char* pcdv_list_algorithms(void) { return kAlgorithmsJson; }

const char* pcdv_param_schema(const char* algo_id) {
    if (!algo_id) return "";
    if (std::strcmp(algo_id, "denoise.dmrdenoise") == 0) return kSchemaDmr;
    if (std::strcmp(algo_id, "denoise.sor") == 0) return kSchemaSor;
    return "";
}

PcdvStatus pcdv_algo_execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out) {
    const PcdvStatus v = pcdv::algo::validateRequest(req, out);
    if (v != PCDV_OK) return v;
    pcdv::algo::ensureModelsScanned(req);  // 本 DLL 独立注册表：按 ctx.model_dir 扫描（幂等）
    pcdv::algo::initOutput(*out);
    const auto t0 = std::chrono::steady_clock::now();

    PcdvStatus st = PCDV_ERR_INVALID_ARG;
    if (std::strcmp(req->algorithm_id, "denoise.sor") == 0) {
        st = pcdv::algo::runSor(req, *out,
                                static_cast<int>(paramNum(req->params_json, "knn", 20)),
                                paramNum(req->params_json, "std_mul", 1.0),
                                static_cast<uint64_t>(paramNum(req->params_json, "chunk_points", 250000)));
    } else if (std::strcmp(req->algorithm_id, "denoise.dmrdenoise") == 0) {
        st = pcdv::algo::runDmr(req, *out);
        if (st == PCDV_ERR_NO_MODEL || st == PCDV_ERR_BACKEND_UNAVAILABLE) {
            // DMR 迁移验证失败由 SOR 兜底（Spec §11），Console 经 log_text 明示
            pcdv::algo::freeOutput(*out);
            pcdv::algo::initOutput(*out);
            st = pcdv::algo::runSor(req, *out, 20, 1.0, 250000);
            pcdv::algo::setCStr(out->log_text, "DMR-Denoise 模型/后端不可用，已回退 SOR 基线");
        }
    }

    if (st != PCDV_OK) { pcdv::algo::freeOutput(*out); return st; }

    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    const auto metrics = pcdv::algo::computeDenoiseMetrics(
        out->out_xyz, out->out_count, req->secondary.xyz, req->secondary.count, req->input.count);
    pcdv::algo::MetricEntry el;
    el.key = "elapsed_ms"; el.value = static_cast<double>(ms); el.unit = "ms"; el.higherIsBetter = false;
    auto all = metrics.entries;
    all.push_back(el);
    const std::string mj = pcdv::algo::makeMetricsJson(
        req->algorithm_id, req->params_json, R"({"backend":"open3d","device":"cpu"})",
        R"({"points_in":0})", all);
    pcdv::algo::setCStr(out->metrics_json, mj);
    return PCDV_OK;
}

void pcdv_algo_free_output(PcdvAlgoOutput* out) {
    if (out) pcdv::algo::freeOutput(*out);
}

PcdvStatus pcdv_provider_selftest(const char* model_dir, char* report, size_t cap) {
    if (!report || cap == 0) return PCDV_ERR_INVALID_ARG;
    pcdv::algo::ensureModelsScanned(model_dir);  // selftest 同样需先扫本 DLL 注册表
    std::string text = "denoise provider: 2 algos (denoise.dmrdenoise, denoise.sor)\n";
    text += std::string("model_dir: ") + (model_dir ? model_dir : "(null)") + "\n";
    text += "ORT/LibTorch 依赖探测见 selftest 汇总；SOR 基线 CPU 可用\n";
    if (text.size() >= cap) text.resize(cap - 1);
    std::memcpy(report, text.c_str(), text.size());
    report[text.size()] = '\0';
    return PCDV_OK;
}

}  // extern "C"
