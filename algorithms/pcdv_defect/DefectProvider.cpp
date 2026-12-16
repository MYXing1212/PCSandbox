/**
 * DefectProvider.cpp — pcdv_defect.dll 的 7 个 C ABI 导出。
 * 有监督语义分割（PointNet++ / PTv3）、3D 无监督异常、法向异常基线、实例分割、
 * 多模态（点云+深度图）缺陷检测、文本提示分割；缺陷类别表 models/defect.classes.json（A8）。
 * DL 算法无模型/后端不可用时按既有回退链落到确定性经典基线，并经 log_text 明示。
 */

#define PCDV_BUILDING_DEFECT_DLL
#include "../../algo_sdk/PcdvAlgoApi.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../algo_common/AlgoModelScan.h"
#include "AlgoAnomaly3D.h"
#include "AlgoInstanceSeg.h"
#include "AlgoMultimodalSeg.h"
#include "AlgoNormalAnomaly.h"
#include "AlgoPointNet2Seg.h"
#include "AlgoPtv3Seg.h"
#include "AlgoTextPromptSeg.h"
#include "DefectAlgoCommon.h"
#include "DefectMetrics.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <string>

namespace {

const char* kProviderId = "pcdv.defect";

const char* kAlgorithmsJson = R"([
 {"id":"defect.pointnet2-seg","name":"点云语义分割（PointNet++）","kind":"defect","type":"dl",
  "description":"6类逐点语义分割，缺陷高亮；模型真推理","backend":"ort","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.pointnet2-seg/v1","model_dir":"defect.pointnet2-seg",
  "metrics":["recall_c1","false_positive_c1","auc","elapsed_ms"]},
 {"id":"defect.ptv3-seg","name":"PointTransformer V3 语义分割（深度学习）","kind":"defect","type":"dl",
  "description":"Transformer 逐点语义分割，长程上下文建模；无权重时回退法向异常基线","backend":"ort","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.ptv3-seg/v1","model_dir":"defect.ptv3-seg",
  "metrics":["recall_c1","false_positive_c1","auc","elapsed_ms"]},
 {"id":"defect.anomaly-3d","name":"3D 无监督异常检测（深度学习）","kind":"defect","type":"dl",
  "description":"仅正常样本训练的逐点异常分数；无权重时回退局部平面残差基线","backend":"ort","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.anomaly-3d/v1","model_dir":"defect.anomaly-3d",
  "metrics":["auc","elapsed_ms"]},
 {"id":"defect.normal-anomaly","name":"法向量异常检测","kind":"defect","type":"classic",
  "description":"局部曲率异常分阈值判缺陷","backend":"open3d","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.normal-anomaly/v1","model_dir":"",
  "metrics":["recall_c1","false_positive_c1","auc","elapsed_ms"]},
 {"id":"defect.instance-seg","name":"3D 实例分割","kind":"defect","type":"classic",
  "description":"前景提取 + 半径邻域连通分量聚类，逐点实例编号","backend":"open3d","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.instance-seg/v1","model_dir":"",
  "metrics":["instances","elapsed_ms"]},
 {"id":"defect.multimodal-seg","name":"多模态缺陷检测（点云+深度图）","kind":"defect","type":"dl",
  "description":"融合点云几何与深度图梯度；无权重时回退深度融合曲率基线","backend":"ort","input_kinds":["pointcloud","depth"],
  "needs_secondary":false,"param_schema_ref":"defect.multimodal-seg/v1","model_dir":"defect.multimodal-seg",
  "metrics":["recall_c1","false_positive_c1","auc","elapsed_ms"]},
 {"id":"defect.text-prompt-seg","name":"文本提示分割（深度学习）","kind":"defect","type":"dl",
  "description":"自然语言提示指定缺陷类别，输出该类逐点分割；无权重时回退关键词+曲率基线","backend":"ort","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.text-prompt-seg/v1","model_dir":"defect.text-prompt-seg",
  "metrics":["recall_c1","false_positive_c1","auc","elapsed_ms"]}
])";

const char* kSchemaPn2 = R"({"id":"defect.pointnet2-seg/v1","params":[
 {"key":"num_classes","type":"int","default":6,"min":2,"max":6,"label":"类别数（模型固定 6 类）"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
]})";
const char* kSchemaPtv3 = R"({"id":"defect.ptv3-seg/v1","params":[
 {"key":"threshold","type":"double","default":0.02,"min":0.0001,"max":1.0,"label":"回退基线曲率阈值"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
]})";
const char* kSchemaAnomaly3D = R"({"id":"defect.anomaly-3d/v1","params":[
 {"key":"contamination","type":"double","default":0.02,"min":0.0001,"max":0.5,"label":"异常比例（回退基线分位数）"},
 {"key":"threshold","type":"double","default":0.0,"min":0.0,"max":1000.0,"label":"绝对阈值（0=按比例）"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
]})";
const char* kSchemaNormal = R"({"id":"defect.normal-anomaly/v1","params":[
 {"key":"threshold","type":"double","default":0.02,"min":0.0001,"max":1.0,"label":"异常分阈值"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
]})";
const char* kSchemaInstance = R"({"id":"defect.instance-seg/v1","params":[
 {"key":"radius","type":"double","default":0.0,"min":0.0,"max":10000.0,"label":"聚类半径（0=自动估计）","unit":"mm"},
 {"key":"min_points","type":"int","default":5,"min":1,"max":10000,"label":"最小簇点数"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
]})";
const char* kSchemaMulti = R"({"id":"defect.multimodal-seg/v1","params":[
 {"key":"threshold","type":"double","default":0.02,"min":0.0001,"max":1.0,"label":"回退基线曲率阈值"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
]})";
const char* kSchemaText = R"({"id":"defect.text-prompt-seg/v1","params":[
 {"key":"prompt","type":"string","default":"凹坑","label":"文本提示（如 凹坑/划痕/气泡/异物/边缘缺损）"},
 {"key":"threshold","type":"double","default":0.02,"min":0.0001,"max":1.0,"label":"回退基线曲率阈值"},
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
    if (std::strcmp(algo_id, "defect.ptv3-seg") == 0) return kSchemaPtv3;
    if (std::strcmp(algo_id, "defect.anomaly-3d") == 0) return kSchemaAnomaly3D;
    if (std::strcmp(algo_id, "defect.normal-anomaly") == 0) return kSchemaNormal;
    if (std::strcmp(algo_id, "defect.instance-seg") == 0) return kSchemaInstance;
    if (std::strcmp(algo_id, "defect.multimodal-seg") == 0) return kSchemaMulti;
    if (std::strcmp(algo_id, "defect.text-prompt-seg") == 0) return kSchemaText;
    return "";
}

PcdvStatus pcdv_algo_execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out) {
    const PcdvStatus v = pcdv::algo::validateRequest(req, out);
    if (v != PCDV_OK) return v;
    pcdv::algo::ensureModelsScanned(req);  // 本 DLL 独立注册表：按 ctx.model_dir 扫描（幂等）
    pcdv::algo::initOutput(*out);
    const auto t0 = std::chrono::steady_clock::now();

    const std::string id = req->algorithm_id;
    // 类别数与输出头一致（固定 6 类：0=OK + 5 类缺陷）；越界夹紧避免指标越界。
    int numClasses = std::min(std::max(static_cast<int>(paramNum(req->params_json, "num_classes", 6)), 2), 6);
    const uint64_t chunk = static_cast<uint64_t>(paramNum(req->params_json, "chunk_points", 250000));
    const double threshold = paramNum(req->params_json, "threshold", 0.02);
    PcdvStatus st = PCDV_ERR_INVALID_ARG;
    bool usedFallback = false;   // 仅表示深度算法真回退；显式选经典基线不算降级
    std::string backend = "classic";
    std::string device = "cpu";
    std::string logText;
    int instances = 0;

    if (id == "defect.normal-anomaly") {
        numClasses = 2;
        st = pcdv::algo::runNormalAnomaly(req, *out, threshold, chunk);
    } else if (id == "defect.pointnet2-seg") {
        std::string usedBe, usedDev;
        st = pcdv::algo::runPointNet2Seg(req, *out, &usedBe, &usedDev);
        if (st == PCDV_ERR_NO_MODEL || st == PCDV_ERR_BACKEND_UNAVAILABLE) {
            usedFallback = true;
            pcdv::algo::freeOutput(*out);
            pcdv::algo::initOutput(*out);
            st = pcdv::algo::runNormalAnomaly(req, *out, threshold, chunk);
        } else if (st == PCDV_OK) {
            if (!usedBe.empty()) backend = usedBe;
            if (!usedDev.empty()) device = usedDev;
        }
    } else if (id == "defect.ptv3-seg") {
        std::string usedBe, usedDev;
        st = pcdv::algo::runPtv3SegNet(req, *out, &usedBe, &usedDev);
        if (st == PCDV_ERR_NO_MODEL || st == PCDV_ERR_BACKEND_UNAVAILABLE) {
            usedFallback = true;
            pcdv::algo::freeOutput(*out);
            pcdv::algo::initOutput(*out);
            st = pcdv::algo::runNormalAnomaly(req, *out, threshold, chunk);
        } else if (st == PCDV_OK) {
            if (!usedBe.empty()) backend = usedBe;
            if (!usedDev.empty()) device = usedDev;
        }
    } else if (id == "defect.anomaly-3d") {
        numClasses = 2;
        std::string usedBe, usedDev;
        st = pcdv::algo::runAnomaly3DNet(req, *out, threshold, &usedBe, &usedDev);
        if (st == PCDV_ERR_NO_MODEL || st == PCDV_ERR_BACKEND_UNAVAILABLE) {
            usedFallback = true;
            pcdv::algo::freeOutput(*out);
            pcdv::algo::initOutput(*out);
            st = pcdv::algo::runAnomaly3D(req, *out,
                                          paramNum(req->params_json, "contamination", 0.02),
                                          threshold, chunk);
        } else if (st == PCDV_OK) {
            if (!usedBe.empty()) backend = usedBe;
            if (!usedDev.empty()) device = usedDev;
        }
    } else if (id == "defect.instance-seg") {
        numClasses = 2;
        st = pcdv::algo::runInstanceSeg(req, *out,
                                        paramNum(req->params_json, "radius", 0.0),
                                        static_cast<int>(paramNum(req->params_json, "min_points", 5)),
                                        chunk, &instances);
    } else if (id == "defect.multimodal-seg") {
        std::string usedBe, usedDev;
        st = pcdv::algo::runMultimodalSegNet(req, *out, &usedBe, &usedDev);
        if (st == PCDV_ERR_NO_MODEL || st == PCDV_ERR_BACKEND_UNAVAILABLE) {
            usedFallback = true;
            pcdv::algo::freeOutput(*out);
            pcdv::algo::initOutput(*out);
            st = pcdv::algo::runMultimodalSeg(req, *out, threshold, chunk, &logText);
        } else if (st == PCDV_OK) {
            if (!usedBe.empty()) backend = usedBe;
            if (!usedDev.empty()) device = usedDev;
        }
    } else if (id == "defect.text-prompt-seg") {
        const std::string prompt =
            pcdv::algo::paramString(req->params_json, "prompt", "凹坑");
        std::string usedBe, usedDev;
        st = pcdv::algo::runTextPromptSegNet(req, *out, prompt, &usedBe, &usedDev);
        if (st == PCDV_ERR_NO_MODEL || st == PCDV_ERR_BACKEND_UNAVAILABLE) {
            usedFallback = true;
            pcdv::algo::freeOutput(*out);
            pcdv::algo::initOutput(*out);
            st = pcdv::algo::runTextPromptSeg(req, *out, prompt, threshold, chunk, &logText);
        } else if (st == PCDV_OK) {
            if (!usedBe.empty()) backend = usedBe;
            if (!usedDev.empty()) device = usedDev;
        }
    }

    if (st != PCDV_OK) { pcdv::algo::freeOutput(*out); return st; }

    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    auto metrics = pcdv::algo::computeDefectMetrics(
        out->out_labels, req->secondary.labels, out->out_scalar, out->out_count, numClasses);
    if (id == "defect.instance-seg") {
        pcdv::algo::MetricEntry inst;
        inst.key = "instances";
        inst.value = static_cast<double>(instances);
        inst.unit = "count";
        inst.higherIsBetter = false;
        metrics.entries.push_back(inst);
    }
    pcdv::algo::MetricEntry el;
    el.key = "elapsed_ms"; el.value = static_cast<double>(ms); el.unit = "ms"; el.higherIsBetter = false;
    metrics.entries.push_back(el);
    const std::string deviceJson =
        "{\"backend\":\"" + backend + "\",\"device\":\"" + device + "\"}";
    std::string dataJson = "{\"points_in\":" + std::to_string(req->input.count) +
                           ",\"points_out\":" + std::to_string(out->out_count) +
                           ",\"has_gt\":" + (metrics.hasGt ? "true" : "false");
    if (id == "defect.instance-seg") dataJson += ",\"instances\":" + std::to_string(instances);
    if (id == "defect.multimodal-seg")
        dataJson += std::string(",\"has_depth\":") +
                    ((req->depth.depth && req->depth.w > 0 && req->depth.h > 0) ? "true" : "false");
    dataJson += "}";
    const std::string mj = pcdv::algo::makeMetricsJson(
        req->algorithm_id, req->params_json, deviceJson, dataJson, metrics.entries);
    pcdv::algo::setCStr(out->metrics_json, mj);
    if (usedFallback) {
        if (logText.empty()) {
            if (id == "defect.pointnet2-seg" || id == "defect.ptv3-seg")
                logText = "语义分割模型/后端不可用，已回退法向异常基线（类别表 models/defect.classes.json）";
            else if (id == "defect.anomaly-3d")
                logText = "3D 异常检测模型/后端不可用，已回退局部平面残差基线";
        }
        pcdv::algo::setCStr(out->log_text, logText);
    }
    return PCDV_OK;
}

void pcdv_algo_free_output(PcdvAlgoOutput* out) {
    if (out) pcdv::algo::freeOutput(*out);
}

PcdvStatus pcdv_provider_selftest(const char* model_dir, char* report, size_t cap) {
    if (!report || cap == 0) return PCDV_ERR_INVALID_ARG;
    pcdv::algo::ensureModelsScanned(model_dir);  // selftest 同样需先扫本 DLL 注册表
    std::string text = "defect provider: 7 algos (defect.pointnet2-seg, defect.ptv3-seg, "
                       "defect.anomaly-3d, defect.normal-anomaly, defect.instance-seg, "
                       "defect.multimodal-seg, defect.text-prompt-seg)\n";
    text += std::string("model_dir: ") + (model_dir ? model_dir : "(null)") + "\n";
    text += "法向异常/实例分割/融合回退基线 CPU 可用；DL 算法需 models/defect.<algo>/ 权重\n";
    if (text.size() >= cap) text.resize(cap - 1);
    std::memcpy(report, text.c_str(), text.size());
    report[text.size()] = '\0';
    return PCDV_OK;
}

}  // extern "C"
