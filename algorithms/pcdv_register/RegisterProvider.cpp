/**
 * RegisterProvider.cpp — pcdv_register.dll 的 7 个 C ABI 导出。
 * GeoTransformer 两段式（无模型/后端 → ICP 兜底），ICP 精配经典基线。
 */

#define PCDV_BUILDING_REGISTER_DLL
#include "../../algo_sdk/PcdvAlgoApi.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../algo_common/AlgoModelScan.h"
#include "AlgoGeoTransformer.h"
#include "AlgoIcp.h"
#include "RegistrationMetrics.h"

#include <chrono>
#include <cstring>
#include <string>

namespace {

const char* kProviderId = "pcdv.register";

const char* kAlgorithmsJson = R"([
 {"id":"register.geotrans-icp","name":"深度配准网络+ICP","kind":"register","type":"dl",
  "description":"PointNet 刚体变换预测 + ICP 精配，输出4×4变换","backend":"ort","input_kinds":["pointcloud"],
  "needs_secondary":true,"param_schema_ref":"register.geotrans-icp/v1","model_dir":"register.geotrans-icp",
  "metrics":["rmse","rre","rte","overlap","elapsed_ms"]},
 {"id":"register.icp","name":"ICP 精配","kind":"register","type":"classic",
  "description":"point-to-point ICP 刚体配准","backend":"open3d","input_kinds":["pointcloud"],
  "needs_secondary":true,"param_schema_ref":"register.icp/v1","model_dir":"",
  "metrics":["rmse","rre","rte","overlap","elapsed_ms"]}
])";

const char* kSchemaGeo = R"PCDV({"id":"register.geotrans-icp/v1","params":[
 {"key":"max_iter","type":"int","default":30,"min":1,"max":200,"label":"ICP迭代上限"},
 {"key":"tolerance","type":"double","default":0.0001,"min":1e-8,"max":1.0,"label":"收敛容差"},
 {"key":"voxel_cm","type":"double","default":2.5,"min":0.1,"max":50.0,"label":"体素尺度(cm)"}
]})PCDV";
const char* kSchemaIcp = R"({"id":"register.icp/v1","params":[
 {"key":"max_iter","type":"int","default":50,"min":1,"max":500,"label":"迭代上限"},
 {"key":"tolerance","type":"double","default":0.0001,"min":1e-8,"max":1.0,"label":"收敛容差"}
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
    if (std::strcmp(algo_id, "register.geotrans-icp") == 0) return kSchemaGeo;
    if (std::strcmp(algo_id, "register.icp") == 0) return kSchemaIcp;
    return "";
}

PcdvStatus pcdv_algo_execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out) {
    const PcdvStatus v = pcdv::algo::validateRequest(req, out);
    if (v != PCDV_OK) return v;
    pcdv::algo::ensureModelsScanned(req);  // 本 DLL 独立注册表：按 ctx.model_dir 扫描（幂等）
    pcdv::algo::initOutput(*out);
    const auto t0 = std::chrono::steady_clock::now();

    const int maxIter = static_cast<int>(paramNum(req->params_json, "max_iter", 50));
    const double tol = paramNum(req->params_json, "tolerance", 0.0001);
    PcdvStatus st = PCDV_ERR_INVALID_ARG;
    bool geoFallback = false;

    if (std::strcmp(req->algorithm_id, "register.icp") == 0 ||
        std::strcmp(req->algorithm_id, "register.geotrans-icp") == 0) {
        if (std::strcmp(req->algorithm_id, "register.geotrans-icp") == 0) {
            st = pcdv::algo::runGeoTransformer(req, *out);
            if (st == PCDV_ERR_NO_MODEL || st == PCDV_ERR_BACKEND_UNAVAILABLE) geoFallback = true;
        } else {
            geoFallback = true;
        }
        if (geoFallback) {
            pcdv::algo::freeOutput(*out);
            pcdv::algo::initOutput(*out);
            st = pcdv::algo::runIcp(req, *out, maxIter, tol);
        }
    }

    if (st != PCDV_OK) { pcdv::algo::freeOutput(*out); return st; }

    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    // GT 变换：secondary.scalar 在前 16 浮点携带（契约允许 secondary 为配准目标或 GT）
    const float* gt = (req->secondary.scalar && req->secondary.count >= 16) ? req->secondary.scalar : nullptr;
    auto metrics = pcdv::algo::computeRegisterMetrics(
        req->input.xyz, req->input.count, req->secondary.xyz, req->secondary.count,
        out->transform, gt, 5.0);
    pcdv::algo::MetricEntry el;
    el.key = "elapsed_ms"; el.value = static_cast<double>(ms); el.unit = "ms"; el.higherIsBetter = false;
    metrics.entries.push_back(el);
    const std::string mj = pcdv::algo::makeMetricsJson(
        req->algorithm_id, req->params_json, R"({"backend":"open3d","device":"cpu"})",
        R"({"points_in":0})", metrics.entries);
    pcdv::algo::setCStr(out->metrics_json, mj);
    if (geoFallback) pcdv::algo::setCStr(out->log_text,
        "深度配准模型/后端不可用，已回退 ICP 基线（2.5cm 体素归一见 voxel.json）");
    return PCDV_OK;
}

void pcdv_algo_free_output(PcdvAlgoOutput* out) {
    if (out) pcdv::algo::freeOutput(*out);
}

PcdvStatus pcdv_provider_selftest(const char* model_dir, char* report, size_t cap) {
    if (!report || cap == 0) return PCDV_ERR_INVALID_ARG;
    pcdv::algo::ensureModelsScanned(model_dir);  // selftest 同样需先扫本 DLL 注册表
    std::string text = "register provider: 2 algos (register.geotrans-icp, register.icp)\n";
    text += std::string("model_dir: ") + (model_dir ? model_dir : "(null)") + "\n";
    text += "ICP 基线 CPU 可用；GeoTransformer 需 models/register/geotrans-icp/ 权重\n";
    if (text.size() >= cap) text.resize(cap - 1);
    std::memcpy(report, text.c_str(), text.size());
    report[text.size()] = '\0';
    return PCDV_OK;
}

}  // extern "C"
