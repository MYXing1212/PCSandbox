/** SegOnnxRunner.cpp — 分割页签 ONNX Runtime C++ 实现（CPU EP，按需加载缓存会话）。 */

#include "SegOnnxRunner.h"

#include "../common/Log.h"

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>

#include <rapidjson/document.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace pcdv::seg {

namespace fs = std::filesystem;

namespace {

struct DefaultModel {
    const char* id;
    const char* shortName;
    const char* display;
    const char* kind;
    const char* file;
    int channels;
    const char* desc;
};

const DefaultModel kDefaults[] = {
    {"prompt_unet", "PromptUNet", "PromptUNet（U-Net 交互分割）", "prompt", "prompt_unet.onnx", 7,
     "轻量 U-Net 编码-解码 + 跳跃连接：RGB/灰度 + 深度 + 正/负点 + 区域提示 → 前景概率。"},
    {"prompt_aspp", "PromptASPP", "PromptASPP（多尺度空洞卷积）", "prompt", "prompt_aspp.onnx", 7,
     "多尺度空洞卷积（rate 1/2/4/8 + 全局池化）+ 轻量解码：上下文更宽，适合小目标与多相似目标。"},
    {"saliency_net", "SaliencyNet", "SaliencyNet（无提示显著性）", "saliency", "saliency_net.onnx", 4,
     "FPN 无提示显著性分割（RGB+深度）：无提示时可自动分割主目标，有提示时按提示挑选。"},
    {"boundary_refiner", "DeepRefine", "DeepRefine（边界细化）", "refiner", "boundary_refiner.onnx", 5,
     "边界细化网络（RGB+粗掩膜+深度）：对任意主模型输出的掩膜做边缘贴合修正。"},
};

std::string exeDir() {
#ifdef _WIN32
    char buf[MAX_PATH] = {0};
    const DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return std::string();
    return fs::path(std::string(buf, n)).parent_path().string();
#else
    std::error_code ec;
    return fs::read_symlink("/proc/self/exe", ec).parent_path().string();
#endif
}

bool fileExists(const std::string& p) {
    std::error_code ec;
    return !p.empty() && fs::exists(p, ec) && fs::is_regular_file(p, ec);
}

bool dirHasRegistry(const fs::path& dir) {
    std::error_code ec;
    return fs::exists(dir / "seg_models.json", ec);
}

std::string argMaxMessage(const Ort::Exception& e) {
    const char* m = e.what();
    return m ? std::string(m) : std::string("ONNX Runtime 异常");
}

// ---------- 采样辅助 ----------

/** 双线性采样 RGB（源 frame → 目标 S×S，输出交错 RGB 0..1）。 */
void resizeRgb(const ImageFrame& f, int S, std::vector<float>& out) {
    out.assign(static_cast<size_t>(S) * S * 3, 0.0f);
    const double rx = static_cast<double>(f.width) / S;
    const double ry = static_cast<double>(f.height) / S;
    for (int y = 0; y < S; ++y) {
        double fy = (y + 0.5) * ry - 0.5;
        fy = std::clamp(fy, 0.0, static_cast<double>(f.height - 1));
        const int y0 = static_cast<int>(std::floor(fy));
        const int y1 = std::min(f.height - 1, y0 + 1);
        const float ty = static_cast<float>(fy - y0);
        for (int x = 0; x < S; ++x) {
            double fx = (x + 0.5) * rx - 0.5;
            fx = std::clamp(fx, 0.0, static_cast<double>(f.width - 1));
            const int x0 = static_cast<int>(std::floor(fx));
            const int x1 = std::min(f.width - 1, x0 + 1);
            const float tx = static_cast<float>(fx - x0);
            for (int c = 0; c < 3; ++c) {
                const auto px = [&](int xx, int yy) {
                    return static_cast<float>(f.rgb[(static_cast<size_t>(yy) * f.width + xx) * 3 + c]);
                };
                const float top = px(x0, y0) + (px(x1, y0) - px(x0, y0)) * tx;
                const float bot = px(x0, y1) + (px(x1, y1) - px(x0, y1)) * tx;
                out[(static_cast<size_t>(y) * S + x) * 3 + c] = (top + (bot - top) * ty) / 255.0f;
            }
        }
    }
}

/** 双线性采样归一化深度（无效像素=0；无深度则全 0）。 */
void resizeDepth(const ImageFrame& f, int S, std::vector<float>& out) {
    out.assign(static_cast<size_t>(S) * S, 0.0f);
    if (!f.hasDepth()) return;
    const float span = f.depthMax - f.depthMin;
    if (span <= 1e-6f) return;
    // 训练域深度约定：背景≈0.5、物体在 0.5±0.32 间偏移；推理端按“中位数深度=背景”中心化，
    // 避免极近物体把背景推到 0.9+ 造成分布外（实测会导致整图误判为前景）。
    std::vector<float> validVals;
    validVals.reserve(static_cast<size_t>(f.width) * f.height / 4 + 16);
    for (size_t i = 0; i < f.depth.size(); i += 3)
        if (f.depthValid[i]) validVals.push_back(f.depth[i]);
    float median = f.depthMin + 0.5f * span;
    if (!validVals.empty()) {
        const size_t mid = validVals.size() / 2;
        std::nth_element(validVals.begin(), validVals.begin() + static_cast<long long>(mid), validVals.end());
        median = validVals[mid];
    }
    const double rx = static_cast<double>(f.width) / S;
    const double ry = static_cast<double>(f.height) / S;
    for (int y = 0; y < S; ++y) {
        double fy = (y + 0.5) * ry - 0.5;
        fy = std::clamp(fy, 0.0, static_cast<double>(f.height - 1));
        const int y0 = static_cast<int>(std::floor(fy));
        const int y1 = std::min(f.height - 1, y0 + 1);
        const float ty = static_cast<float>(fy - y0);
        for (int x = 0; x < S; ++x) {
            double fx = (x + 0.5) * rx - 0.5;
            fx = std::clamp(fx, 0.0, static_cast<double>(f.width - 1));
            const int x0 = static_cast<int>(std::floor(fx));
            const int x1 = std::min(f.width - 1, x0 + 1);
            const float tx = static_cast<float>(fx - x0);
            const auto smp = [&](int xx, int yy, float& val) -> float {
                const size_t i = static_cast<size_t>(yy) * f.width + xx;
                if (!f.depthValid[i]) return 0.0f;
                val = f.depth[i];
                return 1.0f;
            };
            float v00 = 0, v10 = 0, v01 = 0, v11 = 0;
            const float w00 = smp(x0, y0, v00) * (1 - tx) * (1 - ty);
            const float w10 = smp(x1, y0, v10) * tx * (1 - ty);
            const float w01 = smp(x0, y1, v01) * (1 - tx) * ty;
            const float w11 = smp(x1, y1, v11) * tx * ty;
            const float wsum = w00 + w10 + w01 + w11;
            if (wsum > 1e-4f) {
                const float raw = (w00 * v00 + w10 * v10 + w01 * v01 + w11 * v11) / wsum;
                const float centered = 0.5f + 0.38f * (raw - median) / span;
                out[static_cast<size_t>(y) * S + x] = std::clamp(centered, 0.0f, 1.0f);
            }
        }
    }
}

bool regionHitLocal(const PromptRegion& r, float fx, float fy) {
    switch (r.kind) {
        case RegionKind::Rect: {
            const float x0 = std::min(r.x, r.x + r.w), x1 = std::max(r.x, r.x + r.w);
            const float y0 = std::min(r.y, r.y + r.h), y1 = std::max(r.y, r.y + r.h);
            return fx >= x0 && fx < x1 && fy >= y0 && fy < y1;
        }
        case RegionKind::Circle: {
            const float dx = fx - r.cx, dy = fy - r.cy;
            return dx * dx + dy * dy <= r.r * r.r;
        }
        case RegionKind::Lasso: {
            bool inside = false;
            const size_t n = r.polygon.size();
            if (n < 3) return false;
            for (size_t i = 0, j = n - 1; i < n; j = i++) {
                const float xi = r.polygon[i].first, yi = r.polygon[i].second;
                const float xj = r.polygon[j].first, yj = r.polygon[j].second;
                if (((yi > fy) != (yj > fy)) &&
                    (fx < (xj - xi) * (fy - yi) / (yj - yi + 1e-12f) + xi))
                    inside = !inside;
            }
            return inside;
        }
        default:
            return false;
    }
}

/** 在 S×S 提示图上绘制点/区域（坐标与训练一致）。 */
void buildPromptChannels(const ImageFrame& f, const PromptSet& ps, int S, std::vector<float>& pos,
                         std::vector<float>& neg, std::vector<float>& region) {
    pos.assign(static_cast<size_t>(S) * S, 0.0f);
    neg.assign(static_cast<size_t>(S) * S, 0.0f);
    region.assign(static_cast<size_t>(S) * S, 0.0f);
    const float scaleX = static_cast<float>(S) / static_cast<float>(f.width);
    const float scaleY = static_cast<float>(S) / static_cast<float>(f.height);
    const float rad = 2.6f;
    const float r2 = rad * rad;
    for (const auto& pt : ps.points) {
        const float cx = pt.x * scaleX, cy = pt.y * scaleY;
        const int x0 = std::max(0, static_cast<int>(std::floor(cx - rad)));
        const int x1 = std::min(S - 1, static_cast<int>(std::ceil(cx + rad)));
        const int y0 = std::max(0, static_cast<int>(std::floor(cy - rad)));
        const int y1 = std::min(S - 1, static_cast<int>(std::ceil(cy + rad)));
        auto& dst = pt.positive ? pos : neg;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const float dx = (x + 0.5f) - cx, dy = (y + 0.5f) - cy;
                if (dx * dx + dy * dy <= r2) dst[static_cast<size_t>(y) * S + x] = 1.0f;
            }
    }
    if (ps.region.kind != RegionKind::None && ps.region.valid()) {
        for (int y = 0; y < S; ++y) {
            const float fy = static_cast<float>((y + 0.5) * f.height / S);
            for (int x = 0; x < S; ++x) {
                const float fx = static_cast<float>((x + 0.5) * f.width / S);
                if (regionHitLocal(ps.region, fx, fy)) region[static_cast<size_t>(y) * S + x] = 1.0f;
            }
        }
    }
}

/** 双线性缩放概率图（S×S → outW×outH）。 */
void resizeProb(const float* src, int sw, int sh, int dw, int dh, std::vector<float>& dst) {
    dst.assign(static_cast<size_t>(dw) * dh, 0.0f);
    const double rx = static_cast<double>(sw) / dw;
    const double ry = static_cast<double>(sh) / dh;
    for (int y = 0; y < dh; ++y) {
        double fy = (y + 0.5) * ry - 0.5;
        fy = std::clamp(fy, 0.0, static_cast<double>(sh - 1));
        const int y0 = static_cast<int>(std::floor(fy));
        const int y1 = std::min(sh - 1, y0 + 1);
        const float ty = static_cast<float>(fy - y0);
        for (int x = 0; x < dw; ++x) {
            double fx = (x + 0.5) * rx - 0.5;
            fx = std::clamp(fx, 0.0, static_cast<double>(sw - 1));
            const int x0 = static_cast<int>(std::floor(fx));
            const int x1 = std::min(sw - 1, x0 + 1);
            const float tx = static_cast<float>(fx - x0);
            const float v00 = src[static_cast<size_t>(y0) * sw + x0];
            const float v10 = src[static_cast<size_t>(y0) * sw + x1];
            const float v01 = src[static_cast<size_t>(y1) * sw + x0];
            const float v11 = src[static_cast<size_t>(y1) * sw + x1];
            const float top = v00 + (v10 - v00) * tx;
            const float bot = v01 + (v11 - v01) * tx;
            dst[static_cast<size_t>(y) * dw + x] = std::clamp(top + (bot - top) * ty, 0.0f, 1.0f);
        }
    }
}

}  // namespace

struct SegOnnxRunner::Impl {
    mutable std::mutex mtx;
    std::string overrideDir;
    mutable std::string resolvedDir;
    mutable bool resolvedDone = false;
    mutable std::unique_ptr<Ort::Env> env;
    struct Loaded {
        SegModelEntry entry;
        std::shared_ptr<Ort::Session> session;
        bool tried = false;
        std::string error;
    };
    mutable std::unordered_map<std::string, Loaded> loaded;
    mutable std::string lastErr;

    std::string resolveDir() const {
        if (!overrideDir.empty()) return overrideDir;
        if (resolvedDone) return resolvedDir;
        resolvedDone = true;
        const auto tryDir = [&](const fs::path& d) -> bool {
            if (dirHasRegistry(d)) {
                resolvedDir = d.string();
                return true;
            }
            return false;
        };
        if (const char* e = std::getenv("PCDV_SEG_MODELS_DIR")) {
            if (e[0] && tryDir(fs::path(e))) return resolvedDir;
        }
        const std::string exe = exeDir();
        if (!exe.empty() && tryDir(fs::path(exe).parent_path() / "models" / "segmentation"))
            return resolvedDir;
        std::error_code ec;
        fs::path cwd = fs::current_path(ec);
        for (int up = 0; up < 5 && !cwd.empty(); ++up) {
            if (tryDir(cwd / "models" / "segmentation")) return resolvedDir;
            if (tryDir(cwd / "out" / "models" / "segmentation")) return resolvedDir;
            const fs::path parent = cwd.parent_path();
            if (parent == cwd) break;
            cwd = parent;
        }
        return resolvedDir;
    }

    void ensureRegistry() const {
        if (!loaded.empty()) return;
        const std::string dir = resolveDir();
        std::vector<SegModelEntry> entries;
        if (!dir.empty()) {
            std::ifstream f(fs::path(dir) / "seg_models.json");
            if (f) {
                std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
                rapidjson::Document d;
                if (!d.Parse(text.c_str()).HasParseError() && d.IsObject() && d.HasMember("models") &&
                    d["models"].IsArray()) {
                    for (const auto& m : d["models"].GetArray()) {
                        if (!m.IsObject() || !m.HasMember("id") || !m.HasMember("file")) continue;
                        SegModelEntry e;
                        e.id = m["id"].GetString();
                        e.file = m["file"].GetString();
                        e.kind = m.HasMember("kind") && m["kind"].IsString() ? m["kind"].GetString() : "prompt";
                        e.shortName = m.HasMember("short") && m["short"].IsString() ? m["short"].GetString() : e.id;
                        e.displayName = m.HasMember("display") && m["display"].IsString() ? m["display"].GetString() : e.shortName;
                        e.description = m.HasMember("description") && m["description"].IsString() ? m["description"].GetString() : "";
                        e.inputSize = m.HasMember("input_size") && m["input_size"].IsInt() ? m["input_size"].GetInt() : 160;
                        e.inChannels = m.HasMember("in_ch") && m["in_ch"].IsInt() ? m["in_ch"].GetInt() : 7;
                        entries.push_back(e);
                    }
                }
            }
        }
        if (entries.empty()) {
            for (const auto& dm : kDefaults) {
                SegModelEntry e;
                e.id = dm.id;
                e.shortName = dm.shortName;
                e.displayName = dm.display;
                e.kind = dm.kind;
                e.file = dm.file;
                e.inChannels = dm.channels;
                e.description = dm.desc;
                entries.push_back(e);
            }
        }
        for (const auto& e : entries) {
            Loaded l;
            l.entry = e;
            if (!dir.empty()) l.entry.path = (fs::path(dir) / e.file).string();
            l.entry.fileExists = fileExists(l.entry.path);
            loaded.emplace(e.id, l);
        }
    }

    Loaded* findLoaded(const std::string& id) const {
        ensureRegistry();
        auto it = loaded.find(id);
        return it == loaded.end() ? nullptr : &it->second;
    }

    bool ensureSession(Loaded& l, std::string* why) const {
        if (l.session) return true;
        if (!l.entry.fileExists || l.entry.path.empty()) {
            const std::string msg = "模型文件缺失：" + (l.entry.path.empty() ? l.entry.file : l.entry.path) +
                                    "（请确认 models/segmentation/ 已部署，或运行 tools/train/train_seg_models.py）";
            l.error = msg;
            if (why) *why = msg;
            return false;
        }
        if (l.tried) {
            if (why) *why = l.error;
            return false;
        }
        l.tried = true;
        try {
            if (!env) env = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "pcdv-seg");
            Ort::SessionOptions so;
            so.SetIntraOpNumThreads(4);
            so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
            const std::filesystem::path modelPath(l.entry.path);
            l.session = std::make_shared<Ort::Session>(*env, modelPath.c_str(), so);
            return true;
        } catch (const Ort::Exception& e) {
            l.error = std::string("ONNX Runtime 加载失败：") + argMaxMessage(e);
            if (why) *why = l.error;
            return false;
        } catch (const std::exception& e) {
            l.error = std::string("模型加载异常：") + e.what();
            if (why) *why = l.error;
            return false;
        }
    }

    bool run(const Loaded& l, std::vector<float>& input, int C, int S, std::vector<float>& outS) const {
        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const std::array<int64_t, 4> shape{1, C, S, S};
        Ort::Value in = Ort::Value::CreateTensor<float>(mem, input.data(), input.size(), shape.data(), shape.size());
        const char* inNames[] = {"image"};
        const char* outNames[] = {"prob"};
        auto outs = l.session->Run(Ort::RunOptions{nullptr}, inNames, &in, 1, outNames, 1);
        if (outs.empty() || !outs[0].IsTensor()) return false;
        const auto info = outs[0].GetTensorTypeAndShapeInfo();
        const size_t count = info.GetElementCount();
        const float* p = outs[0].GetTensorData<float>();
        outS.assign(p, p + count);
        return count == static_cast<size_t>(S) * S;
    }
};

SegOnnxRunner::SegOnnxRunner() : m_impl(std::make_shared<Impl>()) {}

SegOnnxRunner& SegOnnxRunner::instance() {
    static SegOnnxRunner inst;
    return inst;
}

void SegOnnxRunner::setModelDir(const std::string& dir) {
    std::lock_guard<std::mutex> lk(m_impl->mtx);
    m_impl->overrideDir = dir;
    m_impl->resolvedDone = false;
    m_impl->resolvedDir.clear();
    m_impl->loaded.clear();
}

std::string SegOnnxRunner::modelDir() const {
    std::lock_guard<std::mutex> lk(m_impl->mtx);
    return m_impl->resolveDir();
}

std::vector<SegModelEntry> SegOnnxRunner::models() const {
    std::lock_guard<std::mutex> lk(m_impl->mtx);
    m_impl->ensureRegistry();
    std::vector<SegModelEntry> out;
    for (const char* id : {"prompt_unet", "prompt_aspp", "saliency_net", "boundary_refiner"}) {
        auto it = m_impl->loaded.find(id);
        if (it != m_impl->loaded.end()) out.push_back(it->second.entry);
    }
    for (const auto& kv : m_impl->loaded) {
        bool seen = false;
        for (const auto& e : out)
            if (e.id == kv.first) seen = true;
        if (!seen) out.push_back(kv.second.entry);
    }
    return out;
}

bool SegOnnxRunner::available(const std::string& modelId, std::string* why) const {
    std::lock_guard<std::mutex> lk(m_impl->mtx);
    auto* l = m_impl->findLoaded(modelId);
    if (!l) {
        if (why) *why = "未注册的模型：" + modelId;
        return false;
    }
    return m_impl->ensureSession(*l, why);
}

std::string SegOnnxRunner::lastError() const {
    std::lock_guard<std::mutex> lk(m_impl->mtx);
    return m_impl->lastErr;
}

bool SegOnnxRunner::predict(const std::string& modelId, const ImageFrame& frame, const PromptSet& prompts,
                            int outW, int outH, std::vector<float>& prob, std::string& err) const {
    std::lock_guard<std::mutex> lk(m_impl->mtx);
    prob.clear();
    auto* l = m_impl->findLoaded(modelId);
    if (!l) {
        err = "未注册的模型：" + modelId;
        m_impl->lastErr = err;
        return false;
    }
    if (!m_impl->ensureSession(*l, &err)) {
        m_impl->lastErr = err;
        return false;
    }
    if (!frame.hasImage() || outW <= 0 || outH <= 0) {
        err = "无效输入图像或输出尺寸";
        return false;
    }
    const int S = l->entry.inputSize > 0 ? l->entry.inputSize : 160;
    const int C = l->entry.inChannels > 0 ? l->entry.inChannels : 7;
    std::vector<float> rgb;
    std::vector<float> depth;
    resizeRgb(frame, S, rgb);
    resizeDepth(frame, S, depth);
    std::vector<float> pos, neg, region;
    buildPromptChannels(frame, prompts, S, pos, neg, region);
    std::vector<float> input(static_cast<size_t>(C) * S * S, 0.0f);
    const auto put = [&](int c, const std::vector<float>& src) {
        if (c >= C) return;
        std::copy(src.begin(), src.end(), input.begin() + static_cast<size_t>(c) * S * S);
    };
    if (l->entry.kind == "saliency" || C == 4) {
        for (int c = 0; c < 3; ++c) {
            std::vector<float> ch(static_cast<size_t>(S) * S);
            for (size_t i = 0; i < ch.size(); ++i) ch[i] = rgb[i * 3 + c];
            put(c, ch);
        }
        put(3, depth);
    } else {
        for (int c = 0; c < 3; ++c) {
            std::vector<float> ch(static_cast<size_t>(S) * S);
            for (size_t i = 0; i < ch.size(); ++i) ch[i] = rgb[i * 3 + c];
            put(c, ch);
        }
        put(3, depth);
        put(4, pos);
        put(5, neg);
        put(6, region);
    }
    std::vector<float> outS;
    try {
        if (!m_impl->run(*l, input, C, S, outS)) {
            err = "模型输出张量尺寸不符（期望 1×1×" + std::to_string(S) + "×" + std::to_string(S) + "）";
            return false;
        }
    } catch (const Ort::Exception& e) {
        err = std::string("ONNX Runtime 推理失败：") + argMaxMessage(e);
        m_impl->lastErr = err;
        return false;
    } catch (const std::exception& e) {
        err = std::string("推理异常：") + e.what();
        return false;
    }
    resizeProb(outS.data(), S, S, outW, outH, prob);
    return true;
}

bool SegOnnxRunner::predictRefine(const std::string& modelId, const ImageFrame& frame,
                                  const std::vector<float>& coarse, int w, int h,
                                  std::vector<float>& refined, std::string& err) const {
    std::lock_guard<std::mutex> lk(m_impl->mtx);
    refined.clear();
    auto* l = m_impl->findLoaded(modelId);
    if (!l) {
        err = "未注册的模型：" + modelId;
        return false;
    }
    if (!m_impl->ensureSession(*l, &err)) return false;
    if (!frame.hasImage() || w <= 0 || h <= 0 || coarse.size() != static_cast<size_t>(w) * h) {
        err = "细化输入掩膜尺寸不符";
        return false;
    }
    const int S = l->entry.inputSize > 0 ? l->entry.inputSize : 160;
    std::vector<float> rgb, depth;
    resizeRgb(frame, S, rgb);
    resizeDepth(frame, S, depth);
    std::vector<float> coarseS;
    resizeProb(coarse.data(), w, h, S, S, coarseS);
    std::vector<float> input(static_cast<size_t>(5) * S * S, 0.0f);
    for (int c = 0; c < 3; ++c)
        for (size_t i = 0; i < static_cast<size_t>(S) * S; ++i)
            input[static_cast<size_t>(c) * S * S + i] = rgb[i * 3 + c];
    std::copy(coarseS.begin(), coarseS.end(), input.begin() + 3 * static_cast<size_t>(S) * S);
    std::copy(depth.begin(), depth.end(), input.begin() + 4 * static_cast<size_t>(S) * S);
    std::vector<float> outS;
    try {
        if (!m_impl->run(*l, input, 5, S, outS)) {
            err = "细化模型输出张量尺寸不符";
            return false;
        }
    } catch (const Ort::Exception& e) {
        err = std::string("ONNX Runtime 推理失败：") + argMaxMessage(e);
        return false;
    } catch (const std::exception& e) {
        err = std::string("推理异常：") + e.what();
        return false;
    }
    resizeProb(outS.data(), S, S, w, h, refined);
    return true;
}

}  // namespace pcdv::seg

