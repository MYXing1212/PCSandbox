/**
 * DenoiseProvider.cpp — pcdv_denoise.dll 的 7 个 C ABI 导出（ALGO_SDK §8）。
 * 只做：握手 / 元信息 / 参数 schema / 分派 execute / free / selftest。逻辑下沉 Algo*。
 */

#define PCDV_BUILDING_DENOISE_DLL
#include "../../algo_sdk/PcdvAlgoApi.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../algo_common/AlgoModelScan.h"
#include "AlgoDmr.h"
#include "AlgoScoreDenoise.h"
#include "AlgoSor.h"
#include "AlgoUpsample.h"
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
  "metrics":["chamfer","p2p_mse","outlier_precision","outlier_recall","outlier_f1","point_ratio","elapsed_ms"]},
 {"id":"denoise.score-denoise","name":"ScoreDenoise（深度学习）","kind":"denoise","type":"dl",
  "description":"score 场引导去噪（1024点patch）；无权重时回退 ROR 半径离群剔除","backend":"ort","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"denoise.score-denoise/v1","model_dir":"denoise.score-denoise",
  "metrics":["chamfer","p2p_mse","outlier_precision","outlier_recall","outlier_f1","point_ratio","elapsed_ms"]},
 {"id":"denoise.upsample","name":"PU-Net 上采样/补全（深度学习）","kind":"denoise","type":"dl",
  "description":"学习型点云上采样补全；无权重时回退几何细分上采样","backend":"ort","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"denoise.upsample/v1","model_dir":"denoise.upsample",
  "metrics":["point_ratio","elapsed_ms"]},
 {"id":"denoise.sor","name":"统计离群点移除（SOR）","kind":"denoise","type":"classic",
  "description":"kNN 平均距高斯剔除离群点","backend":"open3d","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"denoise.sor/v1","model_dir":"",
  "metrics":["chamfer","p2p_mse","outlier_precision","outlier_recall","outlier_f1","point_ratio","elapsed_ms"]},
 {"id":"denoise.ror","name":"半径离群点剔除（ROR）","kind":"denoise","type":"classic",
  "description":"k 近邻距离超过 μ+kσ 的点判为离群并剔除","backend":"open3d","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"denoise.ror/v1","model_dir":"",
  "metrics":["chamfer","p2p_mse","outlier_precision","outlier_recall","outlier_f1","point_ratio","elapsed_ms"]}
])";

const char* kSchemaDmr = R"({"id":"denoise.dmrdenoise/v1","params":[
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数","unit":"point"},
 {"key":"device_mode","type":"enum","default":"auto","options":["auto","gpu","cpu"],"label":"设备"}
]})";
const char* kSchemaScore = R"({"id":"denoise.score-denoise/v1","params":[
 {"key":"knn","type":"int","default":8,"min":3,"max":64,"label":"ROR 邻域点数"},
 {"key":"radius_mul","type":"double","default":2.0,"min":0.1,"max":5.0,"label":"ROR 半径倍数"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数","unit":"point"}
]})";
const char* kSchemaUpsample = R"({"id":"denoise.upsample/v1","params":[
 {"key":"factor","type":"int","default":2,"min":2,"max":8,"label":"上采样倍数"},
 {"key":"knn","type":"int","default":6,"min":3,"max":16,"label":"邻域点数"},
 {"key":"smoothing","type":"double","default":0.3,"min":0.0,"max":1.0,"label":"切向平滑系数"}
]})";
const char* kSchemaSor = R"({"id":"denoise.sor/v1","params":[
 {"key":"knn","type":"int","default":20,"min":4,"max":200,"label":"邻域点数"},
 {"key":"std_mul","type":"double","default":2.0,"min":0.1,"max":5.0,"label":"标准差倍数"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
]})";
const char* kSchemaRor = R"({"id":"denoise.ror/v1","params":[
 {"key":"knn","type":"int","default":8,"min":3,"max":64,"label":"邻域点数"},
 {"key":"radius_mul","type":"double","default":2.0,"min":0.1,"max":5.0,"label":"半径倍数"},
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
    if (std::strcmp(algo_id, "denoise.score-denoise") == 0) return kSchemaScore;
    if (std::strcmp(algo_id, "denoise.upsample") == 0) return kSchemaUpsample;
    if (std::strcmp(algo_id, "denoise.sor") == 0) return kSchemaSor;
    if (std::strcmp(algo_id, "denoise.ror") == 0) return kSchemaRor;
    return "";
}

PcdvStatus pcdv_algo_execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out) {
    const PcdvStatus v = pcdv::algo::validateRequest(req, out);
    if (v != PCDV_OK) return v;
    pcdv::algo::ensureModelsScanned(req);  // 本 DLL 独立注册表：按 ctx.model_dir 扫描（幂等）
    pcdv::algo::initOutput(*out);
    const auto t0 = std::chrono::steady_clock::now();

    PcdvStatus st = PCDV_ERR_INVALID_ARG;
    // metrics_json 的 device/data 快照必须如实反映本次执行的路径（PRD §5.4 可复现）：
    // 经典基线 / 兜底走 CPU，深度学习走实际选中的后端与设备。
    std::string backend = "classic";
    std::string device = "cpu";
    const char* id = req->algorithm_id;
    if (std::strcmp(id, "denoise.sor") == 0) {
        st = pcdv::algo::runSor(req, *out,
                                static_cast<int>(paramNum(req->params_json, "knn", 20)),
                                paramNum(req->params_json, "std_mul", 2.0),
                                static_cast<uint64_t>(paramNum(req->params_json, "chunk_points", 250000)));
    } else if (std::strcmp(id, "denoise.ror") == 0) {
        st = pcdv::algo::runRor(req, *out,
                                static_cast<int>(paramNum(req->params_json, "knn", 8)),
                                paramNum(req->params_json, "radius_mul", 2.0),
                                static_cast<uint64_t>(paramNum(req->params_json, "chunk_points", 250000)));
    } else if (std::strcmp(id, "denoise.dmrdenoise") == 0) {
        std::string usedBe, usedDev;
        st = pcdv::algo::runDmr(req, *out, &usedBe, &usedDev);
        if (st == PCDV_ERR_NO_MODEL || st == PCDV_ERR_BACKEND_UNAVAILABLE) {
            // DMR 迁移验证失败由 SOR 兜底（Spec §11），Console 经 log_text 明示
            pcdv::algo::freeOutput(*out);
            pcdv::algo::initOutput(*out);
            st = pcdv::algo::runSor(req, *out, 20, 2.0, 250000);
            if (st == PCDV_OK)
                pcdv::algo::setCStr(out->log_text, "DMR-Denoise 模型/后端不可用，已回退 SOR 基线");
        } else if (st == PCDV_OK) {
            if (!usedBe.empty()) backend = usedBe;
            if (!usedDev.empty()) device = usedDev;
        }
    } else if (std::strcmp(id, "denoise.score-denoise") == 0) {
        std::string usedBe, usedDev;
        st = pcdv::algo::runScoreDenoise(req, *out, &usedBe, &usedDev);
        if (st == PCDV_ERR_NO_MODEL || st == PCDV_ERR_BACKEND_UNAVAILABLE) {
            pcdv::algo::freeOutput(*out);
            pcdv::algo::initOutput(*out);
            st = pcdv::algo::runRor(req, *out,
                                    static_cast<int>(paramNum(req->params_json, "knn", 8)),
                                    paramNum(req->params_json, "radius_mul", 2.0),
                                    static_cast<uint64_t>(paramNum(req->params_json, "chunk_points", 250000)));
            if (st == PCDV_OK)
                pcdv::algo::setCStr(out->log_text,
                                    "ScoreDenoise 模型/后端不可用，已回退 ROR 半径离群剔除基线");
        } else if (st == PCDV_OK) {
            if (!usedBe.empty()) backend = usedBe;
            if (!usedDev.empty()) device = usedDev;
        }
    } else if (std::strcmp(id, "denoise.upsample") == 0) {
        const int factor = static_cast<int>(paramNum(req->params_json, "factor", 2));
        std::string usedBe, usedDev;
        st = pcdv::algo::runUpsampleNet(req, *out, factor, &usedBe, &usedDev);
        if (st == PCDV_ERR_NO_MODEL || st == PCDV_ERR_BACKEND_UNAVAILABLE) {
            pcdv::algo::freeOutput(*out);
            pcdv::algo::initOutput(*out);
            st = pcdv::algo::runUpsample(
                req, *out, factor,
                static_cast<int>(paramNum(req->params_json, "knn", 6)),
                paramNum(req->params_json, "smoothing", 0.3),
                static_cast<uint64_t>(paramNum(req->params_json, "chunk_points", 250000)));
            if (st == PCDV_OK)
                pcdv::algo::setCStr(out->log_text,
                                    "上采样模型/后端不可用，已回退几何细分上采样");
        } else if (st == PCDV_OK) {
            if (!usedBe.empty()) backend = usedBe;
            if (!usedDev.empty()) device = usedDev;
        }
    }

    if (st != PCDV_OK) { pcdv::algo::freeOutput(*out); return st; }

    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    const auto metrics = pcdv::algo::computeDenoiseMetrics(
        out->out_xyz, out->out_count, req->secondary.xyz, req->secondary.count, req->input.count,
        req->input.xyz, req->input.count, req->secondary.labels);
    pcdv::algo::MetricEntry el;
    el.key = "elapsed_ms"; el.value = static_cast<double>(ms); el.unit = "ms"; el.higherIsBetter = false;
    auto all = metrics.entries;
    all.push_back(el);
    const std::string deviceJson =
        "{\"backend\":\"" + backend + "\",\"device\":\"" + device + "\"}";
    const std::string dataJson = "{\"points_in\":" + std::to_string(req->input.count) +
                                 ",\"points_out\":" + std::to_string(out->out_count) +
                                 ",\"has_gt\":" + (metrics.hasGt ? "true" : "false") +
                                 ",\"has_outlier_gt\":" + (metrics.hasOutlierGt ? "true" : "false") +
                                 "}";
    const std::string mj = pcdv::algo::makeMetricsJson(
        req->algorithm_id, req->params_json, deviceJson, dataJson, all);
    pcdv::algo::setCStr(out->metrics_json, mj);
    return PCDV_OK;
}

void pcdv_algo_free_output(PcdvAlgoOutput* out) {
    if (out) pcdv::algo::freeOutput(*out);
}

PcdvStatus pcdv_provider_selftest(const char* model_dir, char* report, size_t cap) {
    if (!report || cap == 0) return PCDV_ERR_INVALID_ARG;
    pcdv::algo::ensureModelsScanned(model_dir);  // selftest 同样需先扫本 DLL 注册表
    std::string text = "denoise provider: 5 algos (denoise.dmrdenoise, denoise.score-denoise, "
                       "denoise.upsample, denoise.sor, denoise.ror)\n";
    text += std::string("model_dir: ") + (model_dir ? model_dir : "(null)") + "\n";
    text += "ORT/LibTorch 依赖探测见 selftest 汇总；SOR/ROR/几何上采样基线 CPU 可用\n";
    if (text.size() >= cap) text.resize(cap - 1);
    std::memcpy(report, text.c_str(), text.size());
    report[text.size()] = '\0';
    return PCDV_OK;
}

}  // extern "C"
