/**
 * RegisterProvider.cpp — pcdv_register.dll 的 7 个 C ABI 导出。
 * GeoTransformer 两段式（无模型/后端 → ICP 兜底），ICP 精配经典基线，
 * 配准质量评估（ICP + 重叠率/内点 RMSE → 置信质量分）。
 */

#define PCDV_BUILDING_REGISTER_DLL
#include "../../algo_sdk/PcdvAlgoApi.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../algo_common/AlgoModelScan.h"
#include "AlgoGeoTransformer.h"
#include "AlgoIcp.h"
#include "AlgoQualityEval.h"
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
  "metrics":["rmse","rre","rte","overlap","elapsed_ms"]},
 {"id":"register.quality-eval","name":"配准质量评估","kind":"register","type":"classic",
  "description":"ICP 对齐后按重叠率与内点 RMSE 计算置信质量分","backend":"open3d","input_kinds":["pointcloud"],
  "needs_secondary":true,"param_schema_ref":"register.quality-eval/v1","model_dir":"",
  "metrics":["rmse","overlap","quality_score","inlier_rmse","elapsed_ms"]}
])";

const char* kSchemaGeo = R"PCDV({"id":"register.geotrans-icp/v1","params":[
 {"key":"max_iter","type":"int","default":100,"min":1,"max":500,"label":"ICP迭代上限"},
 {"key":"tolerance","type":"double","default":0.0001,"min":1e-8,"max":1.0,"label":"收敛容差"},
 {"key":"voxel_cm","type":"double","default":2.5,"min":0.1,"max":50.0,"label":"体素尺度(cm)"}
]})PCDV";
const char* kSchemaIcp = R"({"id":"register.icp/v1","params":[
 {"key":"max_iter","type":"int","default":50,"min":1,"max":500,"label":"迭代上限"},
 {"key":"tolerance","type":"double","default":0.0001,"min":1e-8,"max":1.0,"label":"收敛容差"}
]})";
const char* kSchemaQuality = R"({"id":"register.quality-eval/v1","params":[
 {"key":"max_iter","type":"int","default":50,"min":1,"max":500,"label":"迭代上限"},
 {"key":"tolerance","type":"double","default":0.0001,"min":1e-8,"max":1.0,"label":"收敛容差"},
 {"key":"inlier_dist","type":"double","default":5.0,"min":0.01,"max":1000.0,"label":"内点距离阈值","unit":"mm"}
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
    if (std::strcmp(algo_id, "register.quality-eval") == 0) return kSchemaQuality;
    return "";
}

PcdvStatus pcdv_algo_execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out) {
    const PcdvStatus v = pcdv::algo::validateRequest(req, out);
    if (v != PCDV_OK) return v;
    pcdv::algo::ensureModelsScanned(req);  // 本 DLL 独立注册表：按 ctx.model_dir 扫描（幂等）
    pcdv::algo::initOutput(*out);
    const auto t0 = std::chrono::steady_clock::now();

    const bool isGeo = std::strcmp(req->algorithm_id, "register.geotrans-icp") == 0;
    const bool isIcp = std::strcmp(req->algorithm_id, "register.icp") == 0;
    const bool isQuality = std::strcmp(req->algorithm_id, "register.quality-eval") == 0;
    // GeoTransformer 粗配准在平板件上可能残留 20mm 级切向平移，point-to-point ICP 沿平板
    // 切向收敛慢（实测 30 轮剩 5mm、100 轮 <0.01mm），所以深度配准默认给 100 轮。
    const int maxIter = static_cast<int>(paramNum(req->params_json, "max_iter", isGeo ? 100 : 50));
    const double tol = paramNum(req->params_json, "tolerance", 0.0001);
    const double voxelCm = paramNum(req->params_json, "voxel_cm", 2.5);
    PcdvStatus st = PCDV_ERR_INVALID_ARG;
    bool usedFallback = false;   // 仅表示深度算法真回退；显式选 ICP 基线不算降级
    std::string backend = "classic";
    std::string device = "cpu";
    std::string hint;
    pcdv::algo::QualityInfo qinfo;
    const double inlierDist = paramNum(req->params_json, "inlier_dist", 5.0);

    if (isQuality) {
        st = pcdv::algo::runQualityEval(req, *out, maxIter, tol, inlierDist, &qinfo);
    } else if (isGeo || isIcp) {
        if (isGeo) {
            pcdv::algo::GeoRunInfo info;
            st = pcdv::algo::runGeoTransformer(req, *out, maxIter, tol, voxelCm, &info);
            if (st == PCDV_ERR_NO_MODEL || st == PCDV_ERR_BACKEND_UNAVAILABLE) {
                usedFallback = true;
            } else if (st == PCDV_OK) {
                if (!info.usedBackend.empty()) backend = info.usedBackend;
                if (!info.usedDevice.empty()) device = info.usedDevice;
                hint = info.hint;
            }
        }
        if (isIcp || usedFallback) {
            pcdv::algo::freeOutput(*out);
            pcdv::algo::initOutput(*out);
            st = pcdv::algo::runIcp(req, *out, maxIter, tol);
        }
    }

    if (st != PCDV_OK) { pcdv::algo::freeOutput(*out); return st; }

    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    // GT 变换：secondary.scalar 在前 16 浮点携带（契约允许 secondary 为配准目标或 GT）。
    // 但目标点云自带 intensity 等标量场时，AlgoJobRunner 会把激活标量塞进 secondary.scalar，
    // 前 16 个浮点是强度值而非矩阵。不校验就会把它当 GT，实测出现 rre=5497°、rte=533mm。
    const float* gt = (req->secondary.scalar && req->secondary.count >= 16 &&
                       pcdv::algo::isRigidTransform4x4(req->secondary.scalar))
                          ? req->secondary.scalar
                          : nullptr;
    auto metrics = pcdv::algo::computeRegisterMetrics(
        req->input.xyz, req->input.count, req->secondary.xyz, req->secondary.count,
        out->transform, gt, 5.0);
    if (isQuality) {
        pcdv::algo::MetricEntry qs;
        qs.key = "quality_score"; qs.value = qinfo.qualityScore; qs.unit = ""; qs.higherIsBetter = true;
        metrics.entries.push_back(qs);
        pcdv::algo::MetricEntry ir;
        ir.key = "inlier_rmse"; ir.value = qinfo.inlierRmse; ir.unit = "mm"; ir.higherIsBetter = false;
        metrics.entries.push_back(ir);
    }
    pcdv::algo::MetricEntry el;
    el.key = "elapsed_ms"; el.value = static_cast<double>(ms); el.unit = "ms"; el.higherIsBetter = false;
    metrics.entries.push_back(el);
    const std::string deviceJson =
        "{\"backend\":\"" + backend + "\",\"device\":\"" + device + "\"}";
    const std::string dataJson = "{\"points_in\":" + std::to_string(req->input.count) +
                                 ",\"points_target\":" + std::to_string(req->secondary.count) + "}";
    const std::string mj = pcdv::algo::makeMetricsJson(
        req->algorithm_id, req->params_json, deviceJson, dataJson, metrics.entries);
    pcdv::algo::setCStr(out->metrics_json, mj);
    if (usedFallback) {
        if (!hint.empty()) hint += "；";
        hint += "深度配准模型/后端不可用，已回退 ICP 基线";
    }
    if (!hint.empty()) pcdv::algo::setCStr(out->log_text, hint);
    return PCDV_OK;
}

void pcdv_algo_free_output(PcdvAlgoOutput* out) {
    if (out) pcdv::algo::freeOutput(*out);
}

PcdvStatus pcdv_provider_selftest(const char* model_dir, char* report, size_t cap) {
    if (!report || cap == 0) return PCDV_ERR_INVALID_ARG;
    pcdv::algo::ensureModelsScanned(model_dir);  // selftest 同样需先扫本 DLL 注册表
    std::string text =
        "register provider: 3 algos (register.geotrans-icp, register.icp, register.quality-eval)\n";
    text += std::string("model_dir: ") + (model_dir ? model_dir : "(null)") + "\n";
    text += "ICP 基线 CPU 可用；GeoTransformer 需 models/register/geotrans-icp/ 权重\n";
    if (text.size() >= cap) text.resize(cap - 1);
    std::memcpy(report, text.c_str(), text.size());
    report[text.size()] = '\0';
    return PCDV_OK;
}

}  // extern "C"
