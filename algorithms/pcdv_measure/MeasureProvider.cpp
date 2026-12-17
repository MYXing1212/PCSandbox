/**
 * MeasureProvider.cpp — pcdv_measure.dll 的 7 个 C ABI 导出。
 * 测量算法：基元分割（RANSAC 平面 + 最小二乘球拟合）与尺寸测量（PCA 定向包围盒/厚度/平面度）。
 */

#define PCDV_BUILDING_MEASURE_DLL
#include "../../algo_sdk/PcdvAlgoApi.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "AlgoDimensions.h"
#include "AlgoPrimitiveSeg.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

const char* kProviderId = "pcdv.measure";

const char* kAlgorithmsJson = R"([
 {"id":"measure.primitive-seg","name":"基元分割（平面/圆柱孔/球面）","kind":"measure","type":"classic",
  "description":"RANSAC 平面 + 法向引导圆柱/圆孔 + 最小二乘球拟合，逐点基元标签与残差，区分孔特征","backend":"open3d","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"measure.primitive-seg/v1","model_dir":"",
  "metrics":["planes","cylinders","holes","spheres","inlier_ratio","elapsed_ms"]},
 {"id":"measure.dimensions","name":"尺寸测量（定向包围盒）","kind":"measure","type":"classic",
  "description":"PCA 主轴定向包围盒尺寸、AABB 三向尺寸、厚度与平面度","backend":"open3d","input_kinds":["pointcloud"],
  "needs_secondary":false,"param_schema_ref":"measure.dimensions/v1","model_dir":"",
  "metrics":["extent_x","extent_y","extent_z","thickness","flatness","elapsed_ms"]}
])";

const char* kSchemaPrimitive = R"({"id":"measure.primitive-seg/v1","params":[
 {"key":"max_planes","type":"int","default":3,"min":1,"max":16,"label":"最大平面数"},
 {"key":"max_cylinders","type":"int","default":6,"min":0,"max":16,"label":"最大圆柱/孔数","desc":"法向引导三点 RANSAC 圆柱拟合；覆盖外圆柱、内孔与螺栓孔，0=不拟合圆柱"},
 {"key":"distance_threshold","type":"double","default":0.05,"min":0.00001,"max":100.0,"label":"内点距离阈值","unit":"mm"},
 {"key":"min_inliers","type":"int","default":50,"min":3,"max":100000,"label":"最小内点数"},
 {"key":"iterations","type":"int","default":200,"min":1,"max":5000,"label":"RANSAC 迭代次数"},
 {"key":"chunk_points","type":"int","default":250000,"min":32768,"max":1000000,"label":"单块点数"}
]})";
const char* kSchemaDimensions = R"({"id":"measure.dimensions/v1","params":[
 {"key":"nominal_x","type":"double","default":0.0,"min":0.0,"max":100000.0,"label":"名义长度 X","unit":"mm","desc":"0 表示不启用公差判定；非零时与 AABB 外廓尺寸比对"},
 {"key":"nominal_y","type":"double","default":0.0,"min":0.0,"max":100000.0,"label":"名义长度 Y","unit":"mm","desc":"0 表示不启用公差判定；非零时与 AABB 外廓尺寸比对"},
 {"key":"nominal_z","type":"double","default":0.0,"min":0.0,"max":100000.0,"label":"名义长度 Z","unit":"mm","desc":"0 表示不启用公差判定；非零时与 AABB 外廓尺寸比对"},
 {"key":"tol_plus","type":"double","default":0.5,"min":0.0,"max":10000.0,"label":"上偏差","unit":"mm","desc":"实测 − 名义 ≤ +上偏差"},
 {"key":"tol_minus","type":"double","default":0.5,"min":0.0,"max":10000.0,"label":"下偏差","unit":"mm","desc":"实测 − 名义 ≥ −下偏差"},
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
    if (std::strcmp(algo_id, "measure.primitive-seg") == 0) return kSchemaPrimitive;
    if (std::strcmp(algo_id, "measure.dimensions") == 0) return kSchemaDimensions;
    return "";
}

PcdvStatus pcdv_algo_execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out) {
    const PcdvStatus v = pcdv::algo::validateRequest(req, out);
    if (v != PCDV_OK) return v;
    pcdv::algo::initOutput(*out);
    const auto t0 = std::chrono::steady_clock::now();

    const std::string id = req->algorithm_id;
    const uint64_t chunk = static_cast<uint64_t>(paramNum(req->params_json, "chunk_points", 250000));
    PcdvStatus st = PCDV_ERR_INVALID_ARG;
    pcdv::algo::PrimitiveInfo pinfo;
    pcdv::algo::DimensionInfo dinfo;

    if (id == "measure.primitive-seg") {
        st = pcdv::algo::runPrimitiveSeg(
            req, *out,
            static_cast<int>(paramNum(req->params_json, "max_planes", 3)),
            paramNum(req->params_json, "distance_threshold", 0.05),
            static_cast<int>(paramNum(req->params_json, "min_inliers", 50)),
            static_cast<int>(paramNum(req->params_json, "iterations", 200)),
            chunk, &pinfo,
            static_cast<int>(paramNum(req->params_json, "max_cylinders", 6)));
    } else if (id == "measure.dimensions") {
        st = pcdv::algo::runDimensions(req, *out, chunk, &dinfo);
    }

    if (st != PCDV_OK) { pcdv::algo::freeOutput(*out); return st; }

    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    std::vector<pcdv::algo::MetricEntry> entries;
    auto add = [&entries](const char* key, double value, const char* unit, bool higher) {
        pcdv::algo::MetricEntry e;
        e.key = key;
        e.value = value;
        e.unit = unit;
        e.higherIsBetter = higher;
        entries.push_back(e);
    };
    if (id == "measure.primitive-seg") {
        add("planes", pinfo.planes, "count", false);
        add("cylinders", pinfo.cylinders, "count", false);
        add("holes", pinfo.holes, "count", false);
        add("spheres", pinfo.spheres, "count", false);
        add("inlier_ratio", pinfo.inlierRatio, "ratio", true);
    } else if (id == "measure.dimensions") {
        add("extent_x", dinfo.extent[0], "mm", false);
        add("extent_y", dinfo.extent[1], "mm", false);
        add("extent_z", dinfo.extent[2], "mm", false);
        add("aabb_x", dinfo.aabb[0], "mm", false);
        add("aabb_y", dinfo.aabb[1], "mm", false);
        add("aabb_z", dinfo.aabb[2], "mm", false);
        add("thickness", dinfo.thickness, "mm", false);
        add("flatness", dinfo.flatness, "ratio", false);
        // 名义尺寸/公差判定（UX-08）：按 AABB 外廓尺寸逐轴给出偏差与合格判定；
        // nominal_* = 0 表示该轴未启用，仅在启用时追加偏差指标，超差由面板标红。
        const double nominal[3] = {paramNum(req->params_json, "nominal_x", 0.0),
                                   paramNum(req->params_json, "nominal_y", 0.0),
                                   paramNum(req->params_json, "nominal_z", 0.0)};
        const double tolPlus = paramNum(req->params_json, "tol_plus", 0.5);
        const double tolMinus = paramNum(req->params_json, "tol_minus", 0.5);
        static const char* kDevKeys[3] = {"aabb_x_dev", "aabb_y_dev", "aabb_z_dev"};
        for (int a = 0; a < 3; ++a) {
            if (nominal[a] <= 0.0) continue;
            const double dev = dinfo.aabb[a] - nominal[a];
            pcdv::algo::MetricEntry e;
            e.key = kDevKeys[a];
            e.value = dev;
            e.unit = "mm";
            e.higherIsBetter = false;
            e.hasPass = true;
            e.pass = (dev <= tolPlus + 1e-9) && (dev >= -tolMinus - 1e-9);
            entries.push_back(e);
        }
    }
    add("elapsed_ms", static_cast<double>(ms), "ms", false);

    const std::string deviceJson = "{\"backend\":\"classic\",\"device\":\"cpu\"}";
    std::string dataJson = "{\"points_in\":" + std::to_string(req->input.count) +
                           ",\"points_out\":" + std::to_string(out->out_count);
    if (id == "measure.primitive-seg") {
        dataJson += ",\"planes\":" + std::to_string(pinfo.planes) +
                    ",\"cylinders\":" + std::to_string(pinfo.cylinders) +
                    ",\"holes\":" + std::to_string(pinfo.holes) +
                    ",\"spheres\":" + std::to_string(pinfo.spheres);
        auto appendArray = [&dataJson](const char* name, const std::vector<double>& vals) {
            dataJson += std::string(",\"") + name + "\":[";
            for (size_t i = 0; i < vals.size(); ++i) {
                if (i > 0) dataJson += ",";
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%.3f", vals[i]);
                dataJson += buf;
            }
            dataJson += "]";
        };
        appendArray("cylinder_radii", pinfo.cylinderRadii);
        appendArray("hole_radii", pinfo.holeRadii);
    }
    dataJson += "}";
    const std::string mj = pcdv::algo::makeMetricsJson(
        req->algorithm_id, req->params_json, deviceJson, dataJson, entries);
    pcdv::algo::setCStr(out->metrics_json, mj);
    return PCDV_OK;
}

void pcdv_algo_free_output(PcdvAlgoOutput* out) {
    if (out) pcdv::algo::freeOutput(*out);
}

PcdvStatus pcdv_provider_selftest(const char* model_dir, char* report, size_t cap) {
    if (!report || cap == 0) return PCDV_ERR_INVALID_ARG;
    std::string text =
        "measure provider: 2 algos (measure.primitive-seg, measure.dimensions)\n";
    text += std::string("model_dir: ") + (model_dir ? model_dir : "(null)") + "\n";
    text += "基元分割（平面/圆柱孔/球面）与尺寸测量基线 CPU 可用（无模型依赖）\n";
    if (text.size() >= cap) text.resize(cap - 1);
    std::memcpy(report, text.c_str(), text.size());
    report[text.size()] = '\0';
    return PCDV_OK;
}

}  // extern "C"
