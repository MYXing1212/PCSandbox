/**
 * DefectProvider.cpp — pcdv_defect.dll 的 7 个 C ABI 导出。
 * PointNet++ 有监督分割（无模型/后端 → 法向异常兜底）+ 法向异常基线。
 * 缺陷类别表 models/defect.classes.json（可编辑，A8）。
 */

#define PCDV_BUILDING_DEFECT_DLL
#include "../../algo_sdk/PcdvAlgoApi.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../algo_common/AlgoModelScan.h"
#include "AlgoNormalAnomaly.h"
#include "AlgoPointNet2Seg.h"
#include "DefectMetrics.h"

#include <chrono>
#include <cstring>
#include <string>

namespace {

const char* kProviderId = "pcdv.defect";

const char* kAlgorithmsJson = R"([
 {"id":"defect.pointnet2-seg","name":"点云语义分割（深度学习）","kind":"defect","type":"dl",
  "description":"6类逐点语义分割，缺陷高亮；模型真推理","backend":"ort","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.pointnet2-seg/v1","model_dir":"defect.pointnet2-seg",
  "metrics":["recall_c1","false_positive_c1","auc","elapsed_ms"]},
 {"id":"defect.normal-anomaly","name":"法向量异常检测","kind":"defect","type":"classic",
  "description":"局部曲率异常分阈值判缺陷","backend":"open3d","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.normal-anomaly/v1","model_dir":"",
  "metrics":["recall_c1","false_positive_c1","auc","elapsed_ms"]}
])";

const char* kSchemaPn2 = R"({"id":"defect.pointnet2-seg/v1","params":[
 {"key":"num_classes","type":"int","default":6,"min":2,"max":32,"label":"类别数"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
]})";
const char* kSchemaNormal = R"({"id":"defect.normal-anomaly/v1","params":[
 {"key":"threshold","type":"double","default":0.02,"min":0.0001,"max":1.0,"label":"异常分阈值"},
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
    if (std::strcmp(algo_id, "defect.pointnet2-seg") == 0) return kSchemaPn2;
    if (std::strcmp(algo_id, "defect.normal-anomaly") == 0) return kSchemaNormal;
    return "";
}

PcdvStatus pcdv_algo_execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out) {
    const PcdvStatus v = pcdv::algo::validateRequest(req, out);
    if (v != PCDV_OK) return v;
    pcdv::algo::ensureModelsScanned(req);  // 本 DLL 独立注册表：按 ctx.model_dir 扫描（幂等）
    pcdv::algo::initOutput(*out);
    const auto t0 = std::chrono::steady_clock::now();

    const int numClasses = static_cast<int>(paramNum(req->params_json, "num_classes", 6));
    const uint64_t chunk = static_cast<uint64_t>(paramNum(req->params_json, "chunk_points", 250000));
    PcdvStatus st = PCDV_ERR_INVALID_ARG;
    bool pn2Fallback = false;

    if (std::strcmp(req->algorithm_id, "defect.normal-anomaly") == 0 ||
        std::strcmp(req->algorithm_id, "defect.pointnet2-seg") == 0) {
        if (std::strcmp(req->algorithm_id, "defect.pointnet2-seg") == 0) {
            st = pcdv::algo::runPointNet2Seg(req, *out);
            if (st == PCDV_ERR_NO_MODEL || st == PCDV_ERR_BACKEND_UNAVAILABLE) pn2Fallback = true;
        } else {
            pn2Fallback = true;
        }
        if (pn2Fallback) {
            pcdv::algo::freeOutput(*out);
            pcdv::algo::initOutput(*out);
            st = pcdv::algo::runNormalAnomaly(req, *out,
                paramNum(req->params_json, "threshold", 0.02), chunk);
        }
    }

    if (st != PCDV_OK) { pcdv::algo::freeOutput(*out); return st; }

    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    auto metrics = pcdv::algo::computeDefectMetrics(
        out->out_labels, req->secondary.labels, out->out_scalar, out->out_count, numClasses);
    pcdv::algo::MetricEntry el;
    el.key = "elapsed_ms"; el.value = static_cast<double>(ms); el.unit = "ms"; el.higherIsBetter = false;
    metrics.entries.push_back(el);
    const std::string mj = pcdv::algo::makeMetricsJson(
        req->algorithm_id, req->params_json, R"({"backend":"open3d","device":"cpu"})",
        R"({"points_in":0})", metrics.entries);
    pcdv::algo::setCStr(out->metrics_json, mj);
    if (pn2Fallback) pcdv::algo::setCStr(out->log_text,
        "语义分割模型/后端不可用，已回退法向异常基线（类别表 models/defect.classes.json）");
    return PCDV_OK;
}

void pcdv_algo_free_output(PcdvAlgoOutput* out) {
    if (out) pcdv::algo::freeOutput(*out);
}

PcdvStatus pcdv_provider_selftest(const char* model_dir, char* report, size_t cap) {
    if (!report || cap == 0) return PCDV_ERR_INVALID_ARG;
    pcdv::algo::ensureModelsScanned(model_dir);  // selftest 同样需先扫本 DLL 注册表
    std::string text = "defect provider: 2 algos (defect.pointnet2-seg, defect.normal-anomaly)\n";
    text += std::string("model_dir: ") + (model_dir ? model_dir : "(null)") + "\n";
    text += "法向异常基线 CPU 可用；PointNet++ 需 models/defect.pointnet2-seg/ 权重\n";
    if (text.size() >= cap) text.resize(cap - 1);
    std::memcpy(report, text.c_str(), text.size());
    report[text.size()] = '\0';
    return PCDV_OK;
}

}  // extern "C"
