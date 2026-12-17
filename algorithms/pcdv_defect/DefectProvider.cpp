/**
 * DefectProvider.cpp — pcdv_defect.dll 的 8 个 C ABI 导出。
 * 有监督语义分割（PointNet++ / PTv3）、3D 无监督异常、法向异常基线、实例分割、
 * 多模态（点云+深度图）缺陷检测、文本提示分割、曲面残差缺陷检测（基元模型经典基线）；
 * 缺陷类别表 models/defect.classes.json（A8）。DL 算法无模型/后端不可用时按既有回退链
 * 落到确定性经典基线，并经 log_text 明示。
 * 评测（UX-02）：绑定 GT 标签实体（secondary.labels）后输出每类 recall/FP、缺陷二值
 * P/R/F1/IoU、实例级 IoU/Recall 与 AUROC。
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
#include "AlgoSurfaceResidual.h"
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
  "description":"6类逐点语义分割（训练域为程序化合成缺陷，见 models/defect.classes.json）；真实工业件需微调/重训，绑定GT后按缺陷二值P/R/F1+实例IoU评测","backend":"ort","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.pointnet2-seg/v1","model_dir":"defect.pointnet2-seg",
  "metrics":["recall_c1","recall_c2","false_positive_c1","false_positive_c2","precision","recall","f1","iou","instance_iou","instance_recall","auc","elapsed_ms"]},
 {"id":"defect.ptv3-seg","name":"PointTransformer V3 语义分割（深度学习）","kind":"defect","type":"dl",
  "description":"Transformer 逐点语义分割，长程上下文建模；无权重时回退法向异常基线（仅敏感尖锐离群/毛刺，不保证浅坑/划痕召回）","backend":"ort","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.ptv3-seg/v1","model_dir":"defect.ptv3-seg",
  "metrics":["recall_c1","false_positive_c1","precision","recall","f1","auc","elapsed_ms"]},
 {"id":"defect.anomaly-3d","name":"3D 无监督异常检测（深度学习）","kind":"defect","type":"dl",
  "description":"仅正常样本训练的逐点异常分数；无权重时回退局部平面残差基线（仅敏感尖锐离群/毛刺，不保证浅坑/划痕召回）","backend":"ort","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.anomaly-3d/v1","model_dir":"defect.anomaly-3d",
  "metrics":["precision","recall","f1","auc","elapsed_ms"]},
 {"id":"defect.normal-anomaly","name":"法向量异常检测","kind":"defect","type":"classic",
  "description":"局部曲率异常分阈值判缺陷；仅检测尖锐离群/毛刺，不保证浅坑/划痕召回（浅表缺陷请用曲面残差缺陷检测）","backend":"open3d","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.normal-anomaly/v1","model_dir":"",
  "metrics":["recall_c1","false_positive_c1","precision","recall","f1","auc","elapsed_ms"]},
 {"id":"defect.surface-residual","name":"曲面残差缺陷检测（基元模型，经典基线）","kind":"defect","type":"classic",
  "description":"RANSAC 平面/圆柱/球基元 + 外法向负残差（凹陷）+ 法向一致性连通簇；区分凹坑/划痕，无需训练数据；绑定GT后按二值P/R/F1与实例IoU评测","backend":"open3d","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.surface-residual/v1","model_dir":"",
  "metrics":["recall_c1","recall_c2","false_positive_c1","false_positive_c2","precision","recall","f1","iou","instance_iou","instance_recall","elapsed_ms"]},
 {"id":"defect.instance-seg","name":"3D 实例分割","kind":"defect","type":"classic",
  "description":"前景提取 + 半径邻域连通分量聚类，逐点实例编号","backend":"open3d","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.instance-seg/v1","model_dir":"",
  "metrics":["instances","precision","recall","f1","elapsed_ms"]},
 {"id":"defect.multimodal-seg","name":"多模态缺陷检测（点云+深度图）","kind":"defect","type":"dl",
  "description":"融合点云几何与深度图梯度；无权重时回退深度融合曲率基线（仅敏感尖锐离群/毛刺，不保证浅坑/划痕召回）","backend":"ort","input_kinds":["pointcloud","depth"],
  "needs_secondary":false,"param_schema_ref":"defect.multimodal-seg/v1","model_dir":"defect.multimodal-seg",
  "metrics":["recall_c1","false_positive_c1","precision","recall","f1","auc","elapsed_ms"]},
 {"id":"defect.text-prompt-seg","name":"文本提示分割（深度学习）","kind":"defect","type":"dl",
  "description":"自然语言提示指定缺陷类别，输出该类逐点分割；无权重时回退关键词+曲率基线（仅敏感尖锐离群/毛刺，不保证浅坑/划痕召回）","backend":"ort","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"defect.text-prompt-seg/v1","model_dir":"defect.text-prompt-seg",
  "metrics":["recall_c1","false_positive_c1","precision","recall","f1","auc","elapsed_ms"]}
])";

// 参数面板提示（schema 顶层 notice，由 AlgorithmParamForm 渲染为 #formNotice）。
// 注意：提示文本只含中文弯引号，不含 ASCII 双引号/反斜杠，可直接拼入 JSON 字符串。
const char* kNoticePn2 =
    "训练域：程序化合成缺陷，6 类映射 0=OK、1=凹坑、2=划痕、3=气泡、4=异物、5=边缘缺损"
    "（models/defect.classes.json）。合成域与真实扫描存在域差距，工业实件上线前须用真实标注样本"
    "微调/重训；评测口径统一为缺陷二值 P/R/F1 + 实例级 IoU（另报每类 recall）。";
const char* kNoticeFallback =
    "模型无权重/后端不可用时回退局部曲率/平面残差基线：仅检测尖锐离群/毛刺，不保证浅坑/划痕召回；"
    "浅表缺陷检测请选用“曲面残差缺陷检测（基元模型，经典基线）”。";
const char* kNoticeCurvature =
    "经典曲率基线：仅检测尖锐离群/毛刺，不保证浅坑/划痕召回；浅表缺陷检测请选用“曲面残差缺陷检测"
    "（基元模型，经典基线）”。";
const char* kNoticeSurface =
    "经典基线（无需训练数据）：共享基元模型（平面/圆柱/球）+ 外法向负残差（凹陷）+ 法向一致性连通簇，"
    "按切平面长宽比区分 1=凹坑、2=划痕（0=OK）。适用带明确基元几何的机加工/钣金件；绑定 GT 标签实体后"
    "输出每类 recall、缺陷二值 P/R/F1 与实例级 IoU。";

const char* kParamsPn2 = R"([
 {"key":"num_classes","type":"int","default":6,"min":2,"max":6,"label":"类别数（模型固定 6 类）"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
])";
const char* kParamsPtv3 = R"([
 {"key":"threshold","type":"double","default":0.02,"min":0.0001,"max":1.0,"label":"回退基线曲率阈值"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
])";
const char* kParamsAnomaly3D = R"([
 {"key":"contamination","type":"double","default":0.02,"min":0.0001,"max":0.5,"label":"异常比例（回退基线分位数）"},
 {"key":"threshold","type":"double","default":0.0,"min":0.0,"max":1000.0,"label":"绝对阈值（0=按比例）"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
])";
const char* kParamsNormal = R"([
 {"key":"threshold","type":"double","default":0.02,"min":0.0001,"max":1.0,"label":"异常分阈值"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
])";
const char* kParamsSurface = R"([
 {"key":"defect_depth","type":"double","default":0.15,"min":0.01,"max":10.0,"label":"种子最小凹陷深度","unit":"mm"},
 {"key":"capture_radius","type":"double","default":2.5,"min":0.05,"max":50.0,"label":"点到基元最大归属距离","unit":"mm"},
 {"key":"normal_angle_deg","type":"double","default":50.0,"min":0.0,"max":90.0,"label":"局部法线与基元外法向最大夹角","unit":"deg"},
 {"key":"distance_threshold","type":"double","default":0.05,"min":0.0001,"max":5.0,"label":"基元 RANSAC 内点阈值","unit":"mm"},
 {"key":"max_planes","type":"int","default":4,"min":1,"max":16,"label":"最大平面基元数"},
 {"key":"max_cylinders","type":"int","default":4,"min":0,"max":16,"label":"最大圆柱基元数"},
 {"key":"max_spheres","type":"int","default":1,"min":0,"max":2,"label":"最大球面基元数"},
 {"key":"min_inliers","type":"int","default":60,"min":10,"max":100000,"label":"基元最小内点数"},
 {"key":"iterations","type":"int","default":120,"min":10,"max":5000,"label":"RANSAC 迭代次数"},
 {"key":"min_cluster_points","type":"int","default":4,"min":1,"max":1000,"label":"最小缺陷簇点数"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
])";
const char* kParamsInstance = R"([
 {"key":"radius","type":"double","default":0.0,"min":0.0,"max":10000.0,"label":"聚类半径（0=自动估计）","unit":"mm"},
 {"key":"min_points","type":"int","default":5,"min":1,"max":10000,"label":"最小簇点数"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
])";
const char* kParamsMulti = R"([
 {"key":"threshold","type":"double","default":0.02,"min":0.0001,"max":1.0,"label":"回退基线曲率阈值"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
])";
const char* kParamsText = R"([
 {"key":"prompt","type":"string","default":"凹坑","label":"文本提示（如 凹坑/划痕/气泡/异物/边缘缺损）"},
 {"key":"threshold","type":"double","default":0.02,"min":0.0001,"max":1.0,"label":"回退基线曲率阈值"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
])";

std::string buildSchema(const char* id, const char* notice, const char* params) {
    std::string s = "{\"id\":\"";
    s += id;
    s += "\",\"notice\":\"";
    s += notice;
    s += "\",\"params\":";
    s += params;
    s += "}";
    return s;
}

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
    static const std::string sPn2 = buildSchema("defect.pointnet2-seg/v1", kNoticePn2, kParamsPn2);
    static const std::string sPtv3 = buildSchema("defect.ptv3-seg/v1", kNoticeFallback, kParamsPtv3);
    static const std::string sAno = buildSchema("defect.anomaly-3d/v1", kNoticeFallback, kParamsAnomaly3D);
    static const std::string sNor = buildSchema("defect.normal-anomaly/v1", kNoticeCurvature, kParamsNormal);
    static const std::string sSur = buildSchema("defect.surface-residual/v1", kNoticeSurface, kParamsSurface);
    static const std::string sIns = buildSchema("defect.instance-seg/v1",
                                                "前景+连通分量聚类给出实例编号；浅表缺陷检测请选用曲面残差缺陷检测。",
                                                kParamsInstance);
    static const std::string sMul = buildSchema("defect.multimodal-seg/v1", kNoticeFallback, kParamsMulti);
    static const std::string sTxt = buildSchema("defect.text-prompt-seg/v1", kNoticeCurvature, kParamsText);
    if (std::strcmp(algo_id, "defect.pointnet2-seg") == 0) return sPn2.c_str();
    if (std::strcmp(algo_id, "defect.ptv3-seg") == 0) return sPtv3.c_str();
    if (std::strcmp(algo_id, "defect.anomaly-3d") == 0) return sAno.c_str();
    if (std::strcmp(algo_id, "defect.normal-anomaly") == 0) return sNor.c_str();
    if (std::strcmp(algo_id, "defect.surface-residual") == 0) return sSur.c_str();
    if (std::strcmp(algo_id, "defect.instance-seg") == 0) return sIns.c_str();
    if (std::strcmp(algo_id, "defect.multimodal-seg") == 0) return sMul.c_str();
    if (std::strcmp(algo_id, "defect.text-prompt-seg") == 0) return sTxt.c_str();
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
    pcdv::algo::SurfaceResidualInfo surfaceInfo;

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
    } else if (id == "defect.surface-residual") {
        numClasses = 6;
        pcdv::algo::SurfaceResidualParams sp;
        sp.defectDepth = paramNum(req->params_json, "defect_depth", 0.15);
        sp.captureRadius = paramNum(req->params_json, "capture_radius", 2.5);
        sp.normalAngleDeg = paramNum(req->params_json, "normal_angle_deg", 50.0);
        sp.distanceThreshold = paramNum(req->params_json, "distance_threshold", 0.05);
        sp.maxPlanes = static_cast<int>(paramNum(req->params_json, "max_planes", 4));
        sp.maxCylinders = static_cast<int>(paramNum(req->params_json, "max_cylinders", 4));
        sp.maxSpheres = static_cast<int>(paramNum(req->params_json, "max_spheres", 1));
        sp.minInliers = static_cast<int>(paramNum(req->params_json, "min_inliers", 60));
        sp.iterations = static_cast<int>(paramNum(req->params_json, "iterations", 120));
        sp.minClusterPoints = static_cast<int>(paramNum(req->params_json, "min_cluster_points", 4));
        sp.chunkPoints = chunk;
        st = pcdv::algo::runSurfaceResidual(req, *out, sp, &surfaceInfo);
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
    // GT 通道（UX-02）：secondary 为带标签 GT 实体时同时提供 pred/gt 坐标以计算实例级 IoU。
    auto metrics = pcdv::algo::computeDefectMetrics(
        out->out_labels, req->secondary.labels, out->out_scalar, out->out_count, numClasses,
        req->secondary.count, out->out_xyz, req->secondary.xyz);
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
    if (id == "defect.surface-residual") {
        dataJson += ",\"planes\":" + std::to_string(surfaceInfo.planes) +
                    ",\"cylinders\":" + std::to_string(surfaceInfo.cylinders) +
                    ",\"spheres\":" + std::to_string(surfaceInfo.spheres) +
                    ",\"defect_clusters\":" + std::to_string(surfaceInfo.clusters) +
                    ",\"defect_points\":" + std::to_string(surfaceInfo.defectPoints);
    }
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
    std::string text = "defect provider: 8 algos (defect.pointnet2-seg, defect.ptv3-seg, "
                       "defect.anomaly-3d, defect.normal-anomaly, defect.surface-residual, "
                       "defect.instance-seg, defect.multimodal-seg, defect.text-prompt-seg)\n";
    text += std::string("model_dir: ") + (model_dir ? model_dir : "(null)") + "\n";
    text += "法向异常/曲面残差/实例分割/融合回退基线 CPU 可用；DL 算法需 models/defect.<algo>/ 权重\n";
    if (text.size() >= cap) text.resize(cap - 1);
    std::memcpy(report, text.c_str(), text.size());
    report[text.size()] = '\0';
    return PCDV_OK;
}

}  // extern "C"
