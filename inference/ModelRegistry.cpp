/** ModelRegistry.cpp — model.json 解析与许可证门禁（schema 见 models/schema/model.schema.json）。 */

#include "ModelRegistry.h"

#include "../common/Log.h"

#include <algorithm>
#include <filesystem>
#include <set>

#include <rapidjson/document.h>

namespace pcdv {

namespace fs = std::filesystem;

namespace {

const std::set<std::string>& validAlgoIds() {
    static const std::set<std::string> ids = {
        "denoise.dmrdenoise", "denoise.score-denoise", "denoise.upsample", "denoise.sor",
        "denoise.ror", "denoise.dsnet", "register.geotrans-icp", "register.icp", "register.quality-eval",
        "defect.pointnet2-seg", "defect.ptv3-seg", "defect.anomaly-3d", "defect.normal-anomaly",
        "defect.surface-residual", "defect.instance-seg", "defect.multimodal-seg", "defect.text-prompt-seg",
        "measure.primitive-seg", "measure.dimensions", "measure.feature-extract", "measure.reverse-model"};
    return ids;
}

bool isVersion(const std::string& s) {
    if (s.empty()) return false;
    int dots = 0;
    for (char c : s) {
        if (c == '.') ++dots;
        else if (c < '0' || c > '9') return false;
    }
    return dots == 2;
}

std::string childPath(const std::string& dir, const rapidjson::Value& obj, const char* key) {
    if (!obj.IsObject() || !obj.HasMember(key) || !obj[key].IsString()) return {};
    return (fs::path(dir) / obj[key].GetString()).string();
}

}  // namespace

ModelRegistry& ModelRegistry::instance() {
    static ModelRegistry reg;
    return reg;
}

size_t ModelRegistry::scan(const std::string& modelDir) {
    m_root = modelDir;
    m_models.clear();
    std::error_code ec;
    if (!fs::exists(modelDir, ec)) {
        Log::warn("ModelRegistry", "模型目录不存在: " + modelDir);
        return 0;
    }
    for (const auto& algoEntry : fs::directory_iterator(modelDir, ec)) {
        if (!algoEntry.is_directory()) continue;  // schema/ 与 defect.classes.json 自动跳过
        const std::string algoId = algoEntry.path().filename().string();
        for (const auto& verEntry : fs::directory_iterator(algoEntry.path(), ec)) {
            if (!verEntry.is_directory()) continue;
            ModelSpec spec;
            if (parseManifest(verEntry.path().string(), algoId, verEntry.path().filename().string(), spec))
                m_models.push_back(std::move(spec));
        }
    }
    std::sort(m_models.begin(), m_models.end(), [](const ModelSpec& a, const ModelSpec& b) {
        if (a.algoId != b.algoId) return a.algoId < b.algoId;
        return a.version > b.version;  // 字典序对 MAJOR.MINOR.PATCH 多位数不严谨，MVP 够用
    });
    Log::info("ModelRegistry", "扫描 " + modelDir + "：" + std::to_string(m_models.size()) +
                                   " 个模型条目入库");
    return m_models.size();
}

bool ModelRegistry::parseManifest(const std::string& dir, const std::string& algoId,
                                  const std::string& version, ModelSpec& out) const {
    if (validAlgoIds().count(algoId) == 0) {
        Log::warn("ModelRegistry", algoId + " 不在已登记算法 id 列表（禁商用算法不得入库）");
        return false;
    }
    const fs::path manifest = fs::path(dir) / "model.json";
    if (!fs::exists(manifest)) return false;  // 经典基线可能无 model.json

    std::FILE* f = nullptr;
    if (fopen_s(&f, manifest.string().c_str(), "rb") != 0 || !f) return false;
    std::string text;
    char buf[8192];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    if (std::fclose(f) != 0) Log::warn("ModelRegistry", manifest.string() + " 关闭失败");

    rapidjson::Document d;
    if (d.Parse(text.c_str()).HasParseError() || !d.IsObject()) {
        Log::warn("ModelRegistry", algoId + "/" + version + " model.json 解析失败");
        return false;
    }

    out.algoId = algoId;
    out.version = version;
    if (d.HasMember("backend") && d["backend"].IsString()) out.backend = d["backend"].GetString();
    if (d.HasMember("description") && d["description"].IsString()) { /* 展示用，不入库字段 */ }

    // 许可证门禁：commercial_ok=false 拒绝入库（Spec §10）
    if (d.HasMember("license") && d["license"].IsObject()) {
        const auto& lic = d["license"];
        if (lic.HasMember("commercial_ok") && lic["commercial_ok"].IsBool())
            out.commercialOk = lic["commercial_ok"].GetBool();
    }
    if (!out.commercialOk) {
        Log::warn("ModelRegistry", algoId + "/" + version + " 许可证 commercial_ok=false，拒绝入库");
        return false;
    }

    // model_files：按 backend 解析主权重 + ONNX 源
    if (d.HasMember("model_files") && d["model_files"].IsObject()) {
        const auto& mf = d["model_files"];
        out.onnxPath = childPath(dir, mf, "onnx");
        out.torchscriptPath = childPath(dir, mf, "torchscript");
        out.enginePath = childPath(dir, mf, "engine");
        if (mf.HasMember("sha256") && mf["sha256"].IsString()) out.sha256 = mf["sha256"].GetString();
    }
    if (out.backend == "ort") out.weightPath = out.onnxPath;
    else if (out.backend == "torch") out.weightPath = out.torchscriptPath;
    else if (out.backend == "trt") out.weightPath = out.enginePath;

    // input_schema
    if (d.HasMember("input_schema") && d["input_schema"].IsObject()) {
        const auto& is = d["input_schema"];
        if (is.HasMember("max_points") && is["max_points"].IsUint64())
            out.maxPoints = static_cast<uint64_t>(is["max_points"].GetUint64());
        if (is.HasMember("needs_secondary") && is["needs_secondary"].IsBool())
            out.needsSecondary = is["needs_secondary"].GetBool();
        if (is.HasMember("normalize_voxel_cm") && is["normalize_voxel_cm"].IsNumber())
            out.normalizeVoxelCm = is["normalize_voxel_cm"].GetDouble();
        // 显式端口名（model.json 为事实源；缺省时 OrtBackend 从模型自身读取兜底）
        auto readNames = [&is](const char* key, std::vector<std::string>& dst) {
            if (!is.HasMember(key) || !is[key].IsArray()) return;
            for (const auto& n : is[key].GetArray())
                if (n.IsString()) dst.emplace_back(n.GetString());
        };
        readNames("input_names", out.inputNames);
        readNames("output_names", out.outputNames);
    }

    // metrics_def → metricsKeys
    if (d.HasMember("metrics_def") && d["metrics_def"].IsArray()) {
        for (const auto& md : d["metrics_def"].GetArray()) {
            if (md.IsObject() && md.HasMember("key") && md["key"].IsString())
                out.metricsKeys.push_back(md["key"].GetString());
        }
    }
    return true;
}

bool ModelRegistry::latestModel(const std::string& algoId, ModelSpec& out) const {
    for (const auto& m : m_models)
        if (m.algoId == algoId) { out = m; return true; }
    return false;
}

bool ModelRegistry::findModel(const std::string& algoId, const std::string& version, ModelSpec& out) const {
    for (const auto& m : m_models)
        if (m.algoId == algoId && m.version == version) { out = m; return true; }
    return false;
}

std::vector<std::string> ModelRegistry::versions(const std::string& algoId) const {
    std::vector<std::string> out;
    for (const auto& m : m_models)
        if (m.algoId == algoId) out.push_back(m.version);
    return out;
}

}  // namespace pcdv
