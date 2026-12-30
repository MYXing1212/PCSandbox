/** SegOnnxRunner.cpp — 分割页签 ONNX Runtime C++ 实现（CPU 默认，PCDV_SEG_CUDA=1 时尝试 CUDA EP）。
 *
 * 后端：
 *   dense（自训 PromptUNet / PromptASPP / SaliencyNet / DeepRefine）
 *   sam1（SlimSAM / MobileSAM：编码器 + 提示编码/掩码解码，一次编码多次点选）
 *   sam2（SAM 2.1 Hiera-Tiny：编码器 3 级 FPN 嵌入 + 点/框提示解码）
 *   dino_proto（DINOv3 ViT-S/16 冻结补丁特征 + 正负原型余弦匹配，免训练）
 *   pico（PicoSAM3：1.37M 纯 CNN，ROI 框提示 → 96×96 推理 → 双线性回填）
 */

#include "SegOnnxRunner.h"

#include "../common/Log.h"

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <utility>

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

constexpr int kSamSize = 1024;
constexpr int kSamEmbed = 64;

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

std::string errText(const Ort::Exception& e) {
    const char* m = e.what();
    return m ? std::string(m) : std::string("ONNX Runtime 异常");
}

bool cudaRequested() {
    const char* e = std::getenv("PCDV_SEG_CUDA");
    return e && e[0] && std::strcmp(e, "1") == 0;
}

float sigmoidf(float x) { return 1.0f / (1.0f + std::exp(-x)); }

// ---------- 采样辅助（自训稠密模型 160×160 路径，保持原约定） ----------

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
                const float dx = (static_cast<float>(x) + 0.5f) - cx,
                            dy = (static_cast<float>(y) + 0.5f) - cy;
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

/** 双线性缩放概率图（S×S → outW×outH），结果 clamp 到 0..1。 */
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

/** 双线性缩放任意浮点图（logits / 分数，不做 clamp）。 */
void bilinearRaw(const float* src, int sw, int sh, std::vector<float>& dst, int dw, int dh) {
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
            dst[static_cast<size_t>(y) * dw + x] = top + (bot - top) * ty;
        }
    }
}

// ---------- SAM / DINOv3 预处理与提示扩展 ----------

/** SAM 编码器输入：长边缩到 S、右下补零的 letterbox。
 *  imagenet=true → ImageNet 归一化 + NCHW（SlimSAM / SAM 2）；false → 0..255 + NHWC（MobileSAM）。 */
void prepSamInput(const ImageFrame& f, int S, bool imagenet, bool nchw, std::vector<float>& out,
                  int& nw, int& nh, float& scale) {
    scale = static_cast<float>(S) / static_cast<float>(std::max(f.width, f.height));
    nw = std::clamp(static_cast<int>(std::lround(static_cast<float>(f.width) * scale)), 1, S);
    nh = std::clamp(static_cast<int>(std::lround(static_cast<float>(f.height) * scale)), 1, S);
    out.assign(static_cast<size_t>(3) * S * S, 0.0f);
    const float mean[3] = {0.485f, 0.456f, 0.406f};
    const float sd[3] = {0.229f, 0.224f, 0.225f};
    const double rx = static_cast<double>(f.width) / nw;
    const double ry = static_cast<double>(f.height) / nh;
    for (int y = 0; y < nh; ++y) {
        double fy = (y + 0.5) * ry - 0.5;
        fy = std::clamp(fy, 0.0, static_cast<double>(f.height - 1));
        const int y0 = static_cast<int>(std::floor(fy));
        const int y1 = std::min(f.height - 1, y0 + 1);
        const float ty = static_cast<float>(fy - y0);
        for (int x = 0; x < nw; ++x) {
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
                float v = top + (bot - top) * ty;
                if (imagenet) v = (v / 255.0f - mean[c]) / sd[c];
                if (nchw) out[static_cast<size_t>(c) * S * S + static_cast<size_t>(y) * S + x] = v;
                else out[(static_cast<size_t>(y) * S + x) * 3 + c] = v;
            }
        }
    }
}

struct SamPoint {
    float x = 0.0f;
    float y = 0.0f;
    int label = 1;  // 1 正点，0 负点
};

/** 区域提示信息转成 SAM 可用的点/框提示。
 *  boxMode=true（SAM 2）：输出区域包围盒 + 一个内部正点（用户点保留）；
 *  boxMode=false（SlimSAM / MobileSAM）：输出区域内正点网格/环 + 区域外负点环。 */
void appendRegionPoints(const PromptSet& ps, const ImageFrame& f, bool boxMode,
                        std::vector<SamPoint>& pts, bool& useBox, float box[4]) {
    useBox = false;
    const PromptRegion& r = ps.region;
    if (r.kind == RegionKind::None || !r.valid()) return;
    const float W = static_cast<float>(f.width), H = static_cast<float>(f.height);
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    switch (r.kind) {
        case RegionKind::Rect:
            x0 = std::min(r.x, r.x + r.w); x1 = std::max(r.x, r.x + r.w);
            y0 = std::min(r.y, r.y + r.h); y1 = std::max(r.y, r.y + r.h);
            break;
        case RegionKind::Circle:
            x0 = r.cx - r.r; x1 = r.cx + r.r; y0 = r.cy - r.r; y1 = r.cy + r.r;
            break;
        case RegionKind::Lasso: {
            if (r.polygon.empty()) return;
            x0 = x1 = r.polygon[0].first; y0 = y1 = r.polygon[0].second;
            for (const auto& p : r.polygon) {
                x0 = std::min(x0, p.first); x1 = std::max(x1, p.first);
                y0 = std::min(y0, p.second); y1 = std::max(y1, p.second);
            }
            break;
        }
        default:
            return;
    }
    const float bw = x1 - x0, bh = y1 - y0;
    if (bw < 1.0f || bh < 1.0f) return;
    const auto add = [&](float x, float y, int label) {
        if (x < 0.0f || y < 0.0f || x >= W || y >= H) return;
        pts.push_back({x, y, label});
    };
    if (boxMode) {
        useBox = true;
        box[0] = std::clamp(x0, 0.0f, W - 1.0f);
        box[1] = std::clamp(y0, 0.0f, H - 1.0f);
        box[2] = std::clamp(x1, 0.0f, W - 1.0f);
        box[3] = std::clamp(y1, 0.0f, H - 1.0f);
        if (!pts.empty()) return;  // 用户已给点：框 + 用户点
        // 保证解码器至少有 1 个点：取区域内部采样点（套索沿质心→首顶点 55% 处，避开圆环中心孔）
        if (r.kind == RegionKind::Lasso && r.polygon.size() >= 3) {
            float cx = 0.0f, cy = 0.0f;
            for (const auto& p : r.polygon) { cx += p.first; cy += p.second; }
            cx /= static_cast<float>(r.polygon.size());
            cy /= static_cast<float>(r.polygon.size());
            add(cx + 0.55f * (r.polygon[0].first - cx), cy + 0.55f * (r.polygon[0].second - cy), 1);
            if (pts.empty()) add(cx, cy, 1);
        } else {
            add(0.5f * (x0 + x1), 0.5f * (y0 + y1), 1);
        }
        return;
    }
    if (r.kind == RegionKind::Rect) {
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i)
                add(x0 + bw * (0.2f + 0.3f * static_cast<float>(i)),
                    y0 + bh * (0.2f + 0.3f * static_cast<float>(j)), 1);
        const float mx = 0.10f * bw, my = 0.10f * bh;
        for (int k = 0; k < 3; ++k) {
            const float fx = static_cast<float>(k) * 0.5f;
            add(x0 + bw * fx, y0 - my, 0);
            add(x0 + bw * fx, y1 + my, 0);
        }
        add(x0 - mx, y0 + bh * 0.33f, 0); add(x0 - mx, y0 + bh * 0.67f, 0);
        add(x1 + mx, y0 + bh * 0.33f, 0); add(x1 + mx, y0 + bh * 0.67f, 0);
    } else if (r.kind == RegionKind::Circle) {
        add(r.cx, r.cy, 1);
        for (int k = 0; k < 6; ++k) {
            const float t = 6.2831853f * static_cast<float>(k) / 6.0f;
            add(r.cx + 0.55f * r.r * std::cos(t), r.cy + 0.55f * r.r * std::sin(t), 1);
        }
        for (int k = 0; k < 8; ++k) {
            const float t = 6.2831853f * (static_cast<float>(k) + 0.5f) / 8.0f;
            add(r.cx + 1.18f * r.r * std::cos(t), r.cy + 1.18f * r.r * std::sin(t), 0);
        }
    } else if (r.kind == RegionKind::Lasso && r.polygon.size() >= 3) {
        const size_t n = r.polygon.size();
        float cx = 0.0f, cy = 0.0f;
        for (const auto& p : r.polygon) { cx += p.first; cy += p.second; }
        cx /= static_cast<float>(n);
        cy /= static_cast<float>(n);
        const int k = std::min<int>(6, static_cast<int>(n));
        for (int i = 0; i < k; ++i) {
            const size_t vi = (static_cast<size_t>(i) * n / static_cast<size_t>(k)) % n;
            add(cx + 0.55f * (r.polygon[vi].first - cx), cy + 0.55f * (r.polygon[vi].second - cy), 1);
        }
        for (int i = 0; i < 8; ++i) {
            const float t = 6.2831853f * (static_cast<float>(i) + 0.5f) / 8.0f;
            add(0.5f * (x0 + x1) + 0.62f * bw * std::cos(t), 0.5f * (y0 + y1) + 0.62f * bh * std::sin(t), 0);
        }
    }
}

/** 用户点 + 区域派生点 → 最终点列（正点优先，最多 32 个）。 */
std::vector<SamPoint> buildSamPoints(const PromptSet& ps, const ImageFrame& f, bool boxMode,
                                     bool& useBox, float box[4]) {
    std::vector<SamPoint> all;
    for (const auto& p : ps.points) {
        if (p.x < 0.0f || p.y < 0.0f || p.x >= static_cast<float>(f.width) ||
            p.y >= static_cast<float>(f.height))
            continue;
        all.push_back({p.x, p.y, p.positive ? 1 : 0});
    }
    appendRegionPoints(ps, f, boxMode, all, useBox, box);
    std::vector<SamPoint> sel;
    for (const auto& p : all)
        if (p.label > 0) sel.push_back(p);
    for (const auto& p : all)
        if (p.label <= 0) sel.push_back(p);
    if (sel.size() > 32) sel.resize(32);
    return sel;
}

uint64_t frameSig(const ImageFrame& f) {
    uint64_t h = 1469598103934665603ull;
    const auto mix = [&h](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(static_cast<uint64_t>(f.width));
    mix(static_cast<uint64_t>(f.height));
    if (!f.rgb.empty()) {
        mix(f.rgb.size());
        mix(f.rgb.front());
        mix(f.rgb[f.rgb.size() / 2]);
        mix(f.rgb[f.rgb.size() / 3]);
        mix(f.rgb.back());
    }
    if (!f.depth.empty()) {
        mix(f.depth.size());
        mix(static_cast<uint64_t>(f.depth.front() * 1000.0f));
        mix(static_cast<uint64_t>(f.depth[f.depth.size() / 2] * 1000.0f));
    }
    return h;
}

float dotf(const float* a, const float* b, int n) {
    float s = 0.0f;
    for (int i = 0; i < n; ++i) s += a[i] * b[i];
    return s;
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
        std::string dataPath, decoderDataPath;
        std::shared_ptr<Ort::Session> session;
        bool tried = false;
        std::string error;
        std::shared_ptr<Ort::Session> decoder;
        bool decTried = false;
        std::string decError;
    };
    mutable std::unordered_map<std::string, Loaded> loaded;
    mutable std::vector<std::string> order;
    mutable std::string lastErr;
    struct Embedding {
        const ImageFrame* frame = nullptr;
        int w = 0, h = 0;
        uint64_t sig = 0;
        float scale = 1.0f;
        int nw = 0, nh = 0;
        std::vector<float> a, b, c;
    };
    mutable std::unordered_map<std::string, Embedding> cache;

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
                    const auto str = [](const rapidjson::Value& m, const char* key, const char* def) -> std::string {
                        return m.HasMember(key) && m[key].IsString() ? m[key].GetString() : def;
                    };
                    for (const auto& m : d["models"].GetArray()) {
                        if (!m.IsObject() || !m.HasMember("id") || !m.HasMember("file")) continue;
                        SegModelEntry e;
                        e.id = m["id"].GetString();
                        e.file = m["file"].GetString();
                        e.kind = str(m, "kind", "prompt");
                        e.shortName = str(m, "short", e.id.c_str());
                        e.displayName = str(m, "display", e.shortName.c_str());
                        e.description = str(m, "description", "");
                        e.decoderFile = str(m, "decoder_file", "");
                        e.dataFile = str(m, "data_file", "");
                        e.decoderDataFile = str(m, "decoder_data_file", "");
                        e.prep = str(m, "prep", "");
                        e.license = str(m, "license", "");
                        e.origin = str(m, "origin", "");
                        e.inputSize = m.HasMember("input_size") && m["input_size"].IsInt() ? m["input_size"].GetInt() : 160;
                        e.inChannels = m.HasMember("in_ch") && m["in_ch"].IsInt() ? m["in_ch"].GetInt() : 7;
                        e.paramsM = m.HasMember("params_m") && m["params_m"].IsNumber() ? m["params_m"].GetDouble() : 0.0;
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
            if (!dir.empty()) {
                l.entry.path = (fs::path(dir) / e.file).string();
                if (!e.decoderFile.empty()) l.entry.decoderPath = (fs::path(dir) / e.decoderFile).string();
                if (!e.dataFile.empty()) l.dataPath = (fs::path(dir) / e.dataFile).string();
                if (!e.decoderDataFile.empty()) l.decoderDataPath = (fs::path(dir) / e.decoderDataFile).string();
            }
            l.entry.fileExists = fileExists(l.entry.path);
            loaded.emplace(e.id, l);
            order.push_back(e.id);
        }
    }

    Loaded* findLoaded(const std::string& id) const {
        ensureRegistry();
        auto it = loaded.find(id);
        return it == loaded.end() ? nullptr : &it->second;
    }

    std::shared_ptr<Ort::Session> openSession(const std::string& path, std::string& err) const {
        if (!env) env = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "pcdv-seg");
        const fs::path modelPath(path);
        const bool wantCuda = cudaRequested();
        const auto build = [&](bool cuda) -> std::shared_ptr<Ort::Session> {
            Ort::SessionOptions so;
            so.SetIntraOpNumThreads(4);
            so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
            if (cuda) {
                std::unordered_map<std::string, std::string> opt{{"device_id", "0"}};
                so.AppendExecutionProvider("CUDA", opt);
            }
            return std::make_shared<Ort::Session>(*env, modelPath.c_str(), so);
        };
        try {
            return build(wantCuda);
        } catch (const Ort::Exception& e) {
            if (wantCuda) {
                try {
                    return build(false);
                } catch (const Ort::Exception& e2) {
                    err = std::string("ONNX Runtime 加载失败：") + errText(e2);
                    return nullptr;
                }
            }
            err = std::string("ONNX Runtime 加载失败：") + errText(e);
            return nullptr;
        } catch (const std::exception& e) {
            err = std::string("模型加载异常：") + e.what();
            return nullptr;
        }
    }

    bool ensureSession(Loaded& l, std::string* why) const {
        if (l.session) return true;
        if (!l.entry.fileExists || l.entry.path.empty()) {
            const std::string msg = "模型文件缺失：" + (l.entry.path.empty() ? l.entry.file : l.entry.path) +
                                    "（请确认 models/segmentation/ 已部署；开源 SOTA 权重可运行 tools/fetch/fetch_seg_sota.py 获取）";
            l.error = msg;
            if (why) *why = msg;
            return false;
        }
        if (!l.dataPath.empty() && !fileExists(l.dataPath)) {
            l.error = "模型外置权重缺失：" + l.dataPath;
            if (why) *why = l.error;
            return false;
        }
        if (l.tried) {
            if (why) *why = l.error;
            return false;
        }
        l.tried = true;
        std::string err;
        auto s = openSession(l.entry.path, err);
        if (!s) {
            l.error = err;
            if (why) *why = l.error;
            return false;
        }
        l.session = std::move(s);
        return true;
    }

    bool ensureDecoder(Loaded& l, std::string* why) const {
        if (l.decoder) return true;
        if (l.decTried) {
            if (why) *why = l.decError;
            return false;
        }
        l.decTried = true;
        if (l.entry.decoderPath.empty() || !fileExists(l.entry.decoderPath)) {
            l.decError = "模型解码器文件缺失：" + (l.entry.decoderPath.empty() ? l.entry.decoderFile : l.entry.decoderPath);
            if (why) *why = l.decError;
            return false;
        }
        if (!l.decoderDataPath.empty() && !fileExists(l.decoderDataPath)) {
            l.decError = "模型解码器外置权重缺失：" + l.decoderDataPath;
            if (why) *why = l.decError;
            return false;
        }
        std::string err;
        auto s = openSession(l.entry.decoderPath, err);
        if (!s) {
            l.decError = err;
            if (why) *why = l.decError;
            return false;
        }
        l.decoder = std::move(s);
        return true;
    }

    /** 取（或计算并缓存）SAM 编码器嵌入；同一图像多次点选复用。 */
    Embedding* getEmbedding(Loaded& l, const ImageFrame& frame, std::string& err) const {
        const uint64_t sig = frameSig(frame);
        auto it = cache.find(l.entry.id);
        if (it != cache.end() && it->second.w == frame.width && it->second.h == frame.height &&
            it->second.sig == sig) {
            it->second.frame = &frame;
            return &it->second;
        }
        Embedding e;
        e.frame = &frame;
        e.w = frame.width;
        e.h = frame.height;
        e.sig = sig;
        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        if (l.entry.kind == "sam1") {
            const bool slim = l.entry.prep != "mobilesam";
            std::vector<float> inp;
            prepSamInput(frame, kSamSize, /*imagenet=*/slim, /*nchw=*/slim, inp, e.nw, e.nh, e.scale);
            const char* inName = slim ? "pixel_values" : "input_image";
            std::vector<const char*> outNames;
            if (slim) outNames = {"image_embeddings", "image_positional_embeddings"};
            else outNames = {"image_embeddings"};
            std::vector<Ort::Value> outs;
            try {
                if (slim) {
                    const int64_t shape[4] = {1, 3, kSamSize, kSamSize};
                    Ort::Value in = Ort::Value::CreateTensor<float>(mem, inp.data(), inp.size(), shape, 4);
                    const char* inNames[] = {inName};
                    outs = l.session->Run(Ort::RunOptions{nullptr}, inNames, &in, 1, outNames.data(), 2);
                } else {
                    const int64_t shape[3] = {kSamSize, kSamSize, 3};
                    Ort::Value in = Ort::Value::CreateTensor<float>(mem, inp.data(), inp.size(), shape, 3);
                    const char* inNames[] = {inName};
                    outs = l.session->Run(Ort::RunOptions{nullptr}, inNames, &in, 1, outNames.data(), 1);
                }
            } catch (const Ort::Exception& ex) {
                err = std::string("SAM 编码器推理失败：") + errText(ex);
                return nullptr;
            }
            const auto copyTensor = [](const Ort::Value& v, std::vector<float>& dst) {
                const auto info = v.GetTensorTypeAndShapeInfo();
                const float* p = v.GetTensorData<float>();
                dst.assign(p, p + info.GetElementCount());
            };
            copyTensor(outs[0], e.a);
            if (slim) {
                if (outs.size() < 2) {
                    err = "SlimSAM 编码器输出数量不足";
                    return nullptr;
                }
                copyTensor(outs[1], e.b);
            }
        } else if (l.entry.kind == "sam2") {
            std::vector<float> inp;
            prepSamInput(frame, kSamSize, /*imagenet=*/true, /*nchw=*/true, inp, e.nw, e.nh, e.scale);
            const int64_t shape[4] = {1, 3, kSamSize, kSamSize};
            Ort::Value in = Ort::Value::CreateTensor<float>(mem, inp.data(), inp.size(), shape, 4);
            const char* inNames[] = {"pixel_values"};
            const char* outNames[] = {"image_embeddings.0", "image_embeddings.1", "image_embeddings.2"};
            std::vector<Ort::Value> outs;
            try {
                outs = l.session->Run(Ort::RunOptions{nullptr}, inNames, &in, 1, outNames, 3);
            } catch (const Ort::Exception& ex) {
                err = std::string("SAM 2 编码器推理失败：") + errText(ex);
                return nullptr;
            }
            const auto copyTensor = [](const Ort::Value& v, std::vector<float>& dst) {
                const auto info = v.GetTensorTypeAndShapeInfo();
                const float* p = v.GetTensorData<float>();
                dst.assign(p, p + info.GetElementCount());
            };
            copyTensor(outs[0], e.a);
            copyTensor(outs[1], e.b);
            copyTensor(outs[2], e.c);
        } else {
            err = "非嵌入类模型不支持嵌入缓存";
            return nullptr;
        }
        auto& slot = cache[l.entry.id];
        slot = std::move(e);
        return &slot;
    }

    bool predictSam1(Loaded& l, const ImageFrame& frame, const PromptSet& ps, int outW, int outH,
                     std::vector<float>& prob, std::string& err) const {
        const bool slim = l.entry.prep != "mobilesam";
        Embedding* emb = getEmbedding(l, frame, err);
        if (!emb) return false;
        bool useBox = false;
        float box[4] = {0, 0, 0, 0};
        const std::vector<SamPoint> sel = buildSamPoints(ps, frame, /*boxMode=*/false, useBox, box);
        if (sel.empty()) {
            err = "SAM 模型需要点或区域提示";
            return false;
        }
        const int N = static_cast<int>(sel.size());
        std::vector<float> coords(static_cast<size_t>(N) * 2);
        std::vector<int64_t> labels(static_cast<size_t>(N));
        for (int i = 0; i < N; ++i) {
            coords[static_cast<size_t>(i) * 2] = sel[static_cast<size_t>(i)].x * emb->scale;
            coords[static_cast<size_t>(i) * 2 + 1] = sel[static_cast<size_t>(i)].y * emb->scale;
            labels[static_cast<size_t>(i)] = sel[static_cast<size_t>(i)].label;
        }
        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const int64_t embShape[4] = {1, 256, kSamEmbed, kSamEmbed};
        if (slim) {
            const int64_t pshape[4] = {1, 1, N, 2};
            const int64_t lshape[3] = {1, 1, N};
            std::vector<Ort::Value> ins;
            ins.push_back(Ort::Value::CreateTensor<float>(mem, coords.data(), coords.size(), pshape, 4));
            ins.push_back(Ort::Value::CreateTensor<int64_t>(mem, labels.data(), labels.size(), lshape, 3));
            ins.push_back(Ort::Value::CreateTensor<float>(mem, emb->a.data(), emb->a.size(), embShape, 4));
            ins.push_back(Ort::Value::CreateTensor<float>(mem, emb->b.data(), emb->b.size(), embShape, 4));
            const char* inNames[] = {"input_points", "input_labels", "image_embeddings", "image_positional_embeddings"};
            const char* outNames[] = {"iou_scores", "pred_masks"};
            std::vector<Ort::Value> outs;
            try {
                outs = l.decoder->Run(Ort::RunOptions{nullptr}, inNames, ins.data(), 4, outNames, 2);
            } catch (const Ort::Exception& ex) {
                err = std::string("SlimSAM 解码器推理失败：") + errText(ex);
                return false;
            }
            const auto iouInfo = outs[0].GetTensorTypeAndShapeInfo();
            const float* iou = outs[0].GetTensorData<float>();
            const int cnt = static_cast<int>(iouInfo.GetElementCount());
            int best = 0;
            for (int i = 1; i < cnt; ++i)
                if (iou[i] > iou[best]) best = i;
            const auto mInfo = outs[1].GetTensorTypeAndShapeInfo();
            const auto mShape = mInfo.GetShape();  // [1,1,3,256,256]
            if (mShape.size() != 5) {
                err = "SlimSAM 掩膜输出形状异常";
                return false;
            }
            const int srcH = static_cast<int>(mShape[3]), srcW = static_cast<int>(mShape[4]);
            const int chan = static_cast<int>(mShape[2]);
            if (best >= chan) best = 0;
            const float* mp = outs[1].GetTensorData<float>() + static_cast<size_t>(best) * srcW * srcH;
            int cw = static_cast<int>(std::lround(emb->nw * static_cast<double>(srcW) / kSamSize));
            int ch = static_cast<int>(std::lround(emb->nh * static_cast<double>(srcH) / kSamSize));
            cw = std::clamp(cw, 1, srcW);
            ch = std::clamp(ch, 1, srcH);
            std::vector<float> crop(static_cast<size_t>(cw) * ch);
            for (int y = 0; y < ch; ++y)
                std::memcpy(&crop[static_cast<size_t>(y) * cw], mp + static_cast<size_t>(y) * srcW,
                            static_cast<size_t>(cw) * sizeof(float));
            bilinearRaw(crop.data(), cw, ch, prob, outW, outH);
            for (float& v : prob) v = sigmoidf(v);
            return true;
        }
        // MobileSAM：NHWC 0..255 + 单掩膜解码器（输出已 resize 到 1024 框）
        const int64_t cshape[3] = {1, N, 2};
        const int64_t lshape2[2] = {1, N};
        std::vector<float> plabels(static_cast<size_t>(N));
        for (int i = 0; i < N; ++i) plabels[static_cast<size_t>(i)] = static_cast<float>(labels[static_cast<size_t>(i)]);
        std::vector<float> zeroMask(static_cast<size_t>(256) * 256, 0.0f);
        float hasMask = 0.0f;
        float origSize[2] = {static_cast<float>(kSamSize), static_cast<float>(kSamSize)};
        const int64_t mshape[4] = {1, 1, 256, 256};
        const int64_t s1[1] = {1};
        const int64_t s2[1] = {2};
        std::vector<Ort::Value> ins;
        ins.push_back(Ort::Value::CreateTensor<float>(mem, emb->a.data(), emb->a.size(), embShape, 4));
        ins.push_back(Ort::Value::CreateTensor<float>(mem, coords.data(), coords.size(), cshape, 3));
        ins.push_back(Ort::Value::CreateTensor<float>(mem, plabels.data(), plabels.size(), lshape2, 2));
        ins.push_back(Ort::Value::CreateTensor<float>(mem, zeroMask.data(), zeroMask.size(), mshape, 4));
        ins.push_back(Ort::Value::CreateTensor<float>(mem, &hasMask, 1, s1, 1));
        ins.push_back(Ort::Value::CreateTensor<float>(mem, origSize, 2, s2, 1));
        const char* inNames[] = {"image_embeddings", "point_coords", "point_labels",
                                 "mask_input", "has_mask_input", "orig_im_size"};
        const char* outNames[] = {"masks", "iou_predictions"};
        std::vector<Ort::Value> outs;
        try {
            outs = l.decoder->Run(Ort::RunOptions{nullptr}, inNames, ins.data(), 6, outNames, 2);
        } catch (const Ort::Exception& ex) {
            err = std::string("MobileSAM 解码器推理失败：") + errText(ex);
            return false;
        }
        const auto mInfo = outs[0].GetTensorTypeAndShapeInfo();
        const auto mShape = mInfo.GetShape();
        if (mShape.size() != 4) {
            err = "MobileSAM 掩膜输出形状异常";
            return false;
        }
        const int srcH = static_cast<int>(mShape[2]), srcW = static_cast<int>(mShape[3]);
        const float* mp = outs[0].GetTensorData<float>();
        const int cw = std::clamp(emb->nw, 1, srcW);
        const int ch = std::clamp(emb->nh, 1, srcH);
        std::vector<float> crop(static_cast<size_t>(cw) * ch);
        for (int y = 0; y < ch; ++y)
            std::memcpy(&crop[static_cast<size_t>(y) * cw], mp + static_cast<size_t>(y) * srcW,
                        static_cast<size_t>(cw) * sizeof(float));
        bilinearRaw(crop.data(), cw, ch, prob, outW, outH);
        for (float& v : prob) v = sigmoidf(v);
        return true;
    }

    bool predictSam2(Loaded& l, const ImageFrame& frame, const PromptSet& ps, int outW, int outH,
                     std::vector<float>& prob, std::string& err) const {
        Embedding* emb = getEmbedding(l, frame, err);
        if (!emb) return false;
        bool useBox = false;
        float box[4] = {0, 0, 0, 0};
        const std::vector<SamPoint> sel = buildSamPoints(ps, frame, /*boxMode=*/true, useBox, box);
        if (sel.empty() && !useBox) {
            err = "SAM 2 模型需要点或区域提示";
            return false;
        }
        int N = static_cast<int>(sel.size());
        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        std::vector<float> coords(static_cast<size_t>(std::max(1, N)) * 2, 0.0f);
        std::vector<int64_t> labels(static_cast<size_t>(std::max(1, N)), 1);
        for (int i = 0; i < N; ++i) {
            coords[static_cast<size_t>(i) * 2] = sel[static_cast<size_t>(i)].x * emb->scale;
            coords[static_cast<size_t>(i) * 2 + 1] = sel[static_cast<size_t>(i)].y * emb->scale;
            labels[static_cast<size_t>(i)] = sel[static_cast<size_t>(i)].label;
        }
        if (N < 1) N = 1;  // box 模式至少补 1 个内点；此处仅防御
        std::vector<float> boxes;
        const int64_t B = useBox ? 1 : 0;
        if (useBox) {
            boxes.resize(4);
            for (int i = 0; i < 4; ++i) boxes[static_cast<size_t>(i)] = box[i] * emb->scale;
        }
        const int64_t pshape[4] = {1, 1, N, 2};
        const int64_t lshape[3] = {1, 1, N};
        const int64_t bshape[3] = {1, B, 4};
        const int64_t s0[4] = {1, 32, 256, 256};
        const int64_t s1[4] = {1, 64, 128, 128};
        const int64_t s2[4] = {1, 256, 64, 64};
        std::vector<Ort::Value> ins;
        ins.push_back(Ort::Value::CreateTensor<float>(mem, coords.data(), coords.size(), pshape, 4));
        ins.push_back(Ort::Value::CreateTensor<int64_t>(mem, labels.data(), labels.size(), lshape, 3));
        if (useBox) {
            ins.push_back(Ort::Value::CreateTensor<float>(mem, boxes.data(), boxes.size(), bshape, 3));
        } else {
            ins.push_back(Ort::Value::CreateTensor<float>(mem, nullptr, 0, bshape, 3));
        }
        ins.push_back(Ort::Value::CreateTensor<float>(mem, emb->a.data(), emb->a.size(), s0, 4));
        ins.push_back(Ort::Value::CreateTensor<float>(mem, emb->b.data(), emb->b.size(), s1, 4));
        ins.push_back(Ort::Value::CreateTensor<float>(mem, emb->c.data(), emb->c.size(), s2, 4));
        const char* inNames[] = {"input_points", "input_labels", "input_boxes",
                                 "image_embeddings.0", "image_embeddings.1", "image_embeddings.2"};
        const char* outNames[] = {"iou_scores", "pred_masks"};
        std::vector<Ort::Value> outs;
        try {
            outs = l.decoder->Run(Ort::RunOptions{nullptr}, inNames, ins.data(), 6, outNames, 2);
        } catch (const Ort::Exception& ex) {
            err = std::string("SAM 2 解码器推理失败：") + errText(ex);
            return false;
        }
        const auto iouInfo = outs[0].GetTensorTypeAndShapeInfo();
        const float* iou = outs[0].GetTensorData<float>();
        const int cnt = static_cast<int>(iouInfo.GetElementCount());
        int best = 0;
        for (int i = 1; i < cnt; ++i)
            if (iou[i] > iou[best]) best = i;
        const auto mInfo = outs[1].GetTensorTypeAndShapeInfo();
        const auto mShape = mInfo.GetShape();  // [1,Q,3,Hm,Wm]
        if (mShape.size() != 5) {
            err = "SAM 2 掩膜输出形状异常";
            return false;
        }
        const int srcH = static_cast<int>(mShape[3]), srcW = static_cast<int>(mShape[4]);
        const int chan = static_cast<int>(mShape[2]);
        if (best >= chan) best = 0;
        const float* mp = outs[1].GetTensorData<float>() + static_cast<size_t>(best) * srcW * srcH;
        int cw = static_cast<int>(std::lround(emb->nw * static_cast<double>(srcW) / kSamSize));
        int ch = static_cast<int>(std::lround(emb->nh * static_cast<double>(srcH) / kSamSize));
        cw = std::clamp(cw, 1, srcW);
        ch = std::clamp(ch, 1, srcH);
        std::vector<float> crop(static_cast<size_t>(cw) * ch);
        for (int y = 0; y < ch; ++y)
            std::memcpy(&crop[static_cast<size_t>(y) * cw], mp + static_cast<size_t>(y) * srcW,
                        static_cast<size_t>(cw) * sizeof(float));
        bilinearRaw(crop.data(), cw, ch, prob, outW, outH);
        for (float& v : prob) v = sigmoidf(v);
        return true;
    }

    /** DINOv3-Proto：冻结补丁特征 + 正/负提示原型（图像均值中心化后）余弦匹配。 */
    bool predictDino(Loaded& l, const ImageFrame& frame, const PromptSet& ps, int outW, int outH,
                     std::vector<float>& prob, std::string& err) const {
        const int S = l.entry.inputSize > 0 ? l.entry.inputSize : 336;
        const int g = S / 16;
        std::vector<float> rgb;
        resizeRgb(frame, S, rgb);  // 0..1 交错
        std::vector<float> inp(static_cast<size_t>(3) * S * S);
        const float mean[3] = {0.485f, 0.456f, 0.406f};
        const float sd[3] = {0.229f, 0.224f, 0.225f};
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < S * S; ++i)
                inp[static_cast<size_t>(c) * S * S + i] = (rgb[static_cast<size_t>(i) * 3 + c] - mean[c]) / sd[c];
        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const int64_t shape[4] = {1, 3, S, S};
        Ort::Value in = Ort::Value::CreateTensor<float>(mem, inp.data(), inp.size(), shape, 4);
        const char* inNames[] = {"pixel_values"};
        const char* outNames[] = {"last_hidden_state"};
        std::vector<Ort::Value> outs;
        try {
            outs = l.session->Run(Ort::RunOptions{nullptr}, inNames, &in, 1, outNames, 1);
        } catch (const Ort::Exception& ex) {
            err = std::string("DINOv3 推理失败：") + errText(ex);
            return false;
        }
        const auto info = outs[0].GetTensorTypeAndShapeInfo();
        const auto tShape = info.GetShape();
        if (tShape.size() != 3) {
            err = "DINOv3 输出形状异常";
            return false;
        }
        const int T = static_cast<int>(tShape[1]);
        const int D = static_cast<int>(tShape[2]);
        if (D <= 0 || D > 4096 || T <= 0) {
            err = "DINOv3 输出维度异常";
            return false;
        }
        const int patches = g * g;
        const int prefix = T - patches;
        if (prefix < 0 || prefix > 8) {
            err = "DINOv3 输出 token 数与输入分辨率不匹配";
            return false;
        }
        const float* raw = outs[0].GetTensorData<float>() + static_cast<size_t>(prefix) * D;
        std::vector<float> feat(static_cast<size_t>(patches) * D);
        std::memcpy(feat.data(), raw, feat.size() * sizeof(float));
        // 图像均值中心化（DINOv3 特征各向异性强，中心化后余弦区分度显著提升）
        std::vector<float> meanFeat(static_cast<size_t>(D), 0.0f);
        for (int i = 0; i < patches; ++i)
            for (int d = 0; d < D; ++d) meanFeat[static_cast<size_t>(d)] += feat[static_cast<size_t>(i) * D + d];
        for (int d = 0; d < D; ++d) meanFeat[static_cast<size_t>(d)] /= static_cast<float>(patches);
        for (int i = 0; i < patches; ++i) {
            float* row = &feat[static_cast<size_t>(i) * D];
            float norm = 0.0f;
            for (int d = 0; d < D; ++d) {
                row[d] -= meanFeat[static_cast<size_t>(d)];
                norm += row[d] * row[d];
            }
            norm = 1.0f / (std::sqrt(norm) + 1e-9f);
            for (int d = 0; d < D; ++d) row[d] *= norm;
        }
        const auto patchOf = [&](float x, float y) {
            const int px = std::clamp(
                static_cast<int>(x * static_cast<float>(g) / static_cast<float>(frame.width)), 0, g - 1);
            const int py = std::clamp(
                static_cast<int>(y * static_cast<float>(g) / static_cast<float>(frame.height)), 0, g - 1);
            return py * g + px;
        };
        std::vector<float> protoPos(static_cast<size_t>(D), 0.0f);
        int posCount = 0;
        const auto addPatch = [&](std::vector<float>& proto, int idx, int& cnt) {
            const float* row = &feat[static_cast<size_t>(idx) * D];
            for (int d = 0; d < D; ++d) proto[static_cast<size_t>(d)] += row[d];
            ++cnt;
        };
        for (const auto& p : ps.points)
            if (p.positive) addPatch(protoPos, patchOf(p.x, p.y), posCount);
        if (ps.region.kind != RegionKind::None && ps.region.valid()) {
            for (int py = 0; py < g; ++py)
                for (int px = 0; px < g; ++px) {
                    const float cx = (static_cast<float>(px) + 0.5f) *
                                     static_cast<float>(frame.width) / static_cast<float>(g);
                    const float cy = (static_cast<float>(py) + 0.5f) *
                                     static_cast<float>(frame.height) / static_cast<float>(g);
                    if (regionHitLocal(ps.region, cx, cy)) addPatch(protoPos, py * g + px, posCount);
                }
        }
        if (posCount == 0) {
            err = "DINOv3-Proto 需要正点或区域提示（无提示自动分割请用 SaliencyNet）";
            return false;
        }
        {
            float norm = 0.0f;
            for (float v : protoPos) norm += v * v;
            norm = 1.0f / (std::sqrt(norm) + 1e-9f);
            for (float& v : protoPos) v *= norm;
        }
        std::vector<float> protoNeg(static_cast<size_t>(D), 0.0f);
        int negCount = 0;
        for (const auto& p : ps.points)
            if (!p.positive) addPatch(protoNeg, patchOf(p.x, p.y), negCount);
        if (negCount > 0) {
            float norm = 0.0f;
            for (float v : protoNeg) norm += v * v;
            norm = 1.0f / (std::sqrt(norm) + 1e-9f);
            for (float& v : protoNeg) v *= norm;
        }
        // 负原型只做「高置信惩罚」（相似度 > 0.85 才扣分，最多扣 0.25×(sim-0.85)）：
        // 同类物体原型之间本就有强正相关，重度扣分或正交投影会把正目标一起压到阈值以下
        // （实测负点选另一类圆盘时正交投影使 IoU 0.87→0.01）；负点的精确排除交给引擎的
        // 种子硬约束 + 图割辅助完成。
        std::vector<float> grid(static_cast<size_t>(patches), 0.0f);
        for (int i = 0; i < patches; ++i) {
            const float* row = &feat[static_cast<size_t>(i) * D];
            float s = dotf(row, protoPos.data(), D);
            if (negCount > 0) {
                const float sn = dotf(row, protoNeg.data(), D);
                s -= 0.25f * std::max(0.0f, sn - 0.85f);
            }
            grid[static_cast<size_t>(i)] = sigmoidf((s - 0.62f) / 0.06f);
        }
        bilinearRaw(grid.data(), g, g, prob, outW, outH);
        for (float& v : prob) v = std::clamp(v, 0.0f, 1.0f);
        return true;
    }

    /** PicoSAM3（1.37M 纯 CNN）：ROI 框提示分割。
     *  上游推理协议（pbonazzi/picosam3 demo_picosam3.py）：
     *    提示框外扩 10% → 取最大边为边长的正方形（越界裁剪、不整体平移）→ 裁剪 ROI →
     *    双线性缩放到 96×96（ImageNet 均值/方差）→ 前向 → sigmoid → 双线性回填 ROI。
     *  提示映射：矩形/圆/套索 → 直接取包围盒；仅正点 → 以点为中心 0.2×短边首框，
     *    再用首遍掩膜包围盒做第二遍自收敛（见 docs/segmentation.md §6.4）。 */
    bool predictPico(Loaded& l, const ImageFrame& frame, const PromptSet& ps, int outW, int outH,
                     std::vector<float>& prob, std::string& err) const {
        const int S = l.entry.inputSize > 0 ? l.entry.inputSize : 96;
        const float W = static_cast<float>(frame.width), H = static_cast<float>(frame.height);

        // 1. 提示 → ROI 框（图像像素坐标）
        float bx0 = 0.0f, by0 = 0.0f, bx1 = 0.0f, by1 = 0.0f;
        bool haveBox = false;
        const PromptRegion& r = ps.region;
        if (r.kind != RegionKind::None && r.valid()) {
            if (r.kind == RegionKind::Rect) {
                bx0 = r.x; by0 = r.y; bx1 = r.x + r.w; by1 = r.y + r.h;
            } else if (r.kind == RegionKind::Circle) {
                bx0 = r.cx - r.r; by0 = r.cy - r.r; bx1 = r.cx + r.r; by1 = r.cy + r.r;
            } else if (r.kind == RegionKind::Lasso && r.polygon.size() >= 3) {
                bx0 = bx1 = r.polygon[0].first;
                by0 = by1 = r.polygon[0].second;
                for (const auto& q : r.polygon) {
                    bx0 = std::min(bx0, q.first); bx1 = std::max(bx1, q.first);
                    by0 = std::min(by0, q.second); by1 = std::max(by1, q.second);
                }
            }
            haveBox = bx1 - bx0 >= 2.0f && by1 - by0 >= 2.0f;
        }
        bool pointDerived = false;
        if (!haveBox) {
            float px0 = 1e30f, py0 = 1e30f, px1 = -1e30f, py1 = -1e30f;
            int nPos = 0;
            for (const auto& p : ps.points) {
                if (!p.positive) continue;
                px0 = std::min(px0, p.x); px1 = std::max(px1, p.x);
                py0 = std::min(py0, p.y); py1 = std::max(py1, p.y);
                ++nPos;
            }
            if (nPos == 0) {
                err = "PicoSAM3 仅支持框提示：请用矩形/圆/套索框选目标，或点选前景点（无提示自动分割请用 SaliencyNet）";
                return false;
            }
            if (nPos == 1) {
                const float side = 0.2f * std::min(W, H);
                bx0 = px0 - side * 0.5f; bx1 = px0 + side * 0.5f;
                by0 = py0 - side * 0.5f; by1 = py0 + side * 0.5f;
            } else {
                const float pad = 0.2f * std::max(px1 - px0, py1 - py0) + 4.0f;
                bx0 = px0 - pad; bx1 = px1 + pad;
                by0 = py0 - pad; by1 = py1 + pad;
            }
            pointDerived = true;
        }

        // 2. 上游 pad_bbox_to_square：外扩 10% → 方形 → 越界裁剪（整型 ROI）
        const auto roiOf = [&](float ax0, float ay0, float ax1, float ay1, int& x1, int& y1, int& x2, int& y2) {
            float w = ax1 - ax0, h = ay1 - ay0;
            if (w < 1.0f || h < 1.0f) return false;
            const float padW = w * 0.1f, padH = h * 0.1f;
            ax0 -= padW; ay0 -= padH;
            w += 2.0f * padW; h += 2.0f * padH;
            const float size = std::max(w, h);
            const float cx = ax0 + w * 0.5f, cy = ay0 + h * 0.5f;
            x1 = static_cast<int>(std::max(0.0f, cx - size * 0.5f));
            y1 = static_cast<int>(std::max(0.0f, cy - size * 0.5f));
            x2 = static_cast<int>(std::min(W, cx + size * 0.5f));
            y2 = static_cast<int>(std::min(H, cy + size * 0.5f));
            return (x2 - x1) >= 2 && (y2 - y1) >= 2;
        };

        // 3. 裁剪 ROI（全分辨率）→ 96×96 双线性 + ImageNet 归一化 → 推理 → sigmoid 概率网格
        const float mean[3] = {0.485f, 0.456f, 0.406f};
        const float sd[3] = {0.229f, 0.224f, 0.225f};
        const auto inferRoi = [&](int x1, int y1, int x2, int y2, std::vector<float>& grid,
                                  std::string& e) -> bool {
            const int rw = x2 - x1, rh = y2 - y1;
            std::vector<float> inp(static_cast<size_t>(3) * S * S);
            const double sx = static_cast<double>(rw) / S, sy = static_cast<double>(rh) / S;
            for (int oy = 0; oy < S; ++oy) {
                double fy = y1 + (oy + 0.5) * sy - 0.5;
                fy = std::clamp(fy, static_cast<double>(y1), static_cast<double>(y2 - 1));
                const int ry0 = static_cast<int>(std::floor(fy));
                const int ry1 = std::min(y2 - 1, ry0 + 1);
                const float ty = static_cast<float>(fy - ry0);
                for (int ox = 0; ox < S; ++ox) {
                    double fx = x1 + (ox + 0.5) * sx - 0.5;
                    fx = std::clamp(fx, static_cast<double>(x1), static_cast<double>(x2 - 1));
                    const int rx0 = static_cast<int>(std::floor(fx));
                    const int rx1 = std::min(x2 - 1, rx0 + 1);
                    const float tx = static_cast<float>(fx - rx0);
                    for (int c = 0; c < 3; ++c) {
                        const auto px = [&](int xx, int yy) {
                            return static_cast<float>(
                                frame.rgb[(static_cast<size_t>(yy) * frame.width + xx) * 3 + c]);
                        };
                        const float top = px(rx0, ry0) + (px(rx1, ry0) - px(rx0, ry0)) * tx;
                        const float bot = px(rx0, ry1) + (px(rx1, ry1) - px(rx0, ry1)) * tx;
                        const float v = (top + (bot - top) * ty) / 255.0f;
                        inp[static_cast<size_t>(c) * S * S + static_cast<size_t>(oy) * S + ox] =
                            (v - mean[c]) / sd[c];
                    }
                }
            }
            Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
            const int64_t shape[4] = {1, 3, S, S};
            Ort::Value in = Ort::Value::CreateTensor<float>(mem, inp.data(), inp.size(), shape, 4);
            const char* inNames[] = {"image"};
            const char* outNames[] = {"logits"};
            std::vector<Ort::Value> outs =
                l.session->Run(Ort::RunOptions{nullptr}, inNames, &in, 1, outNames, 1);
            if (outs.empty() || !outs[0].IsTensor()) {
                e = "PicoSAM3 无输出张量";
                return false;
            }
            const size_t count = outs[0].GetTensorTypeAndShapeInfo().GetElementCount();
            if (count != static_cast<size_t>(S) * S) {
                e = "PicoSAM3 输出张量尺寸不符（期望 1×1×" + std::to_string(S) + "×" +
                    std::to_string(S) + "）";
                return false;
            }
            const float* p = outs[0].GetTensorData<float>();
            grid.resize(count);
            for (size_t i = 0; i < count; ++i) grid[i] = sigmoidf(p[i]);
            return true;
        };

        int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        if (!roiOf(bx0, by0, bx1, by1, x1, y1, x2, y2)) {
            err = "PicoSAM3 ROI 框过小或无效：请框选更大区域";
            return false;
        }
        std::vector<float> grid;
        if (!inferRoi(x1, y1, x2, y2, grid, err)) return false;

        // 4. 纯点提示：以首遍掩膜包围盒做第二遍自收敛（框提示直接用首遍结果）
        if (pointDerived) {
            int mx0 = x2, my0 = y2, mx1 = x1, my1 = y1;
            const double gx = static_cast<double>(x2 - x1) / S, gy = static_cast<double>(y2 - y1) / S;
            const auto areaFrac = [](const std::vector<float>& g) {
                int n = 0;
                for (float v : g) n += v > 0.5f ? 1 : 0;
                return static_cast<double>(n) / static_cast<double>(g.size());
            };
            for (int oy = 0; oy < S; ++oy)
                for (int ox = 0; ox < S; ++ox) {
                    if (grid[static_cast<size_t>(oy) * S + ox] <= 0.5f) continue;
                    mx0 = std::min(mx0, x1 + static_cast<int>(std::lround(ox * gx)));
                    my0 = std::min(my0, y1 + static_cast<int>(std::lround(oy * gy)));
                    mx1 = std::max(mx1, x1 + static_cast<int>(std::lround((ox + 1) * gx)));
                    my1 = std::max(my1, y1 + static_cast<int>(std::lround((oy + 1) * gy)));
                }
            if (mx1 - mx0 >= 4 && my1 - my0 >= 4) {
                int nx1 = 0, ny1 = 0, nx2 = 0, ny2 = 0;
                const float fx0 = static_cast<float>(mx0), fy0 = static_cast<float>(my0);
                const float fx1 = static_cast<float>(mx1), fy1 = static_cast<float>(my1);
                if (roiOf(fx0, fy0, fx1, fy1, nx1, ny1, nx2, ny2) &&
                    (std::abs(nx1 - x1) > 2 || std::abs(ny1 - y1) > 2 || std::abs(nx2 - x2) > 2 ||
                     std::abs(ny2 - y2) > 2)) {
                    std::vector<float> grid2;
                    std::string e2;
                    if (inferRoi(nx1, ny1, nx2, ny2, grid2, e2) && areaFrac(grid2) >= 0.25 * areaFrac(grid)) {
                        x1 = nx1; y1 = ny1; x2 = nx2; y2 = ny2;
                        grid.swap(grid2);
                    }
                }
            }
        }

        // 5. 概率回填：ROI 内双线性采样自 S×S 网格，ROI 外为 0（与其它后端一致，全图 outW×outH）
        prob.assign(static_cast<size_t>(outW) * outH, 0.0f);
        const double rx = static_cast<double>(frame.width) / outW;
        const double ry = static_cast<double>(frame.height) / outH;
        const double gxs = static_cast<double>(S) / (x2 - x1);
        const double gys = static_cast<double>(S) / (y2 - y1);
        for (int oy = 0; oy < outH; ++oy) {
            const double fy = (oy + 0.5) * ry - 0.5;
            if (fy < y1 || fy >= y2) continue;
            double v = (fy - y1 + 0.5) * gys - 0.5;
            v = std::clamp(v, 0.0, static_cast<double>(S - 1));
            const int vy0 = static_cast<int>(std::floor(v));
            const int vy1 = std::min(S - 1, vy0 + 1);
            const float ty = static_cast<float>(v - vy0);
            for (int ox = 0; ox < outW; ++ox) {
                const double fx = (ox + 0.5) * rx - 0.5;
                if (fx < x1 || fx >= x2) continue;
                double u = (fx - x1 + 0.5) * gxs - 0.5;
                u = std::clamp(u, 0.0, static_cast<double>(S - 1));
                const int ux0 = static_cast<int>(std::floor(u));
                const int ux1 = std::min(S - 1, ux0 + 1);
                const float tx = static_cast<float>(u - ux0);
                const float g00 = grid[static_cast<size_t>(vy0) * S + ux0];
                const float g10 = grid[static_cast<size_t>(vy0) * S + ux1];
                const float g01 = grid[static_cast<size_t>(vy1) * S + ux0];
                const float g11 = grid[static_cast<size_t>(vy1) * S + ux1];
                const float top = g00 + (g10 - g00) * tx;
                const float bot = g01 + (g11 - g01) * tx;
                prob[static_cast<size_t>(oy) * outW + ox] = top + (bot - top) * ty;
            }
        }
        return true;
    }

    /** 自训稠密模型（7 通道 / 4 通道）前向。 */
    bool runDense(Loaded& l, const ImageFrame& frame, const PromptSet& prompts, int outW, int outH,
                  std::vector<float>& prob, std::string& err) const {
        const int S = l.entry.inputSize > 0 ? l.entry.inputSize : 160;
        const int C = l.entry.inChannels > 0 ? l.entry.inChannels : 7;
        std::vector<float> rgb;
        std::vector<float> depth;
        resizeRgb(frame, S, rgb);
        resizeDepth(frame, S, depth);
        std::vector<float> pos, neg, region;
        buildPromptChannels(frame, prompts, S, pos, neg, region);
        std::vector<float> input(static_cast<size_t>(C) * S * S, 0.0f);
        const auto put = [&](int c, const std::vector<float>& src) {
            if (c >= C) return;
            std::copy(src.begin(), src.end(),
                      input.begin() + static_cast<std::ptrdiff_t>(
                                          static_cast<size_t>(c) * static_cast<size_t>(S) *
                                          static_cast<size_t>(S)));
        };
        for (int c = 0; c < 3; ++c) {
            std::vector<float> ch(static_cast<size_t>(S) * S);
            for (size_t i = 0; i < ch.size(); ++i) ch[i] = rgb[i * 3 + c];
            put(c, ch);
        }
        put(3, depth);
        if (l.entry.kind != "saliency" && C != 4) {
            put(4, pos);
            put(5, neg);
            put(6, region);
        }
        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const int64_t shape[4] = {1, C, S, S};
        Ort::Value in = Ort::Value::CreateTensor<float>(mem, input.data(), input.size(), shape, 4);
        const char* inNames[] = {"image"};
        const char* outNames[] = {"prob"};
        std::vector<Ort::Value> outs = l.session->Run(Ort::RunOptions{nullptr}, inNames, &in, 1, outNames, 1);
        if (outs.empty() || !outs[0].IsTensor()) {
            err = "稠密模型无输出张量";
            return false;
        }
        const auto info = outs[0].GetTensorTypeAndShapeInfo();
        const size_t count = info.GetElementCount();
        if (count != static_cast<size_t>(S) * S) {
            err = "模型输出张量尺寸不符（期望 1×1×" + std::to_string(S) + "×" + std::to_string(S) + "）";
            return false;
        }
        const float* p = outs[0].GetTensorData<float>();
        std::vector<float> outS(p, p + count);
        resizeProb(outS.data(), S, S, outW, outH, prob);
        return true;
    }

    bool runRefine(Loaded& l, const ImageFrame& frame, const std::vector<float>& coarse, int w, int h,
                   std::vector<float>& refined, std::string& err) const {
        const int S = l.entry.inputSize > 0 ? l.entry.inputSize : 160;
        std::vector<float> rgb, depth;
        resizeRgb(frame, S, rgb);
        resizeDepth(frame, S, depth);
        std::vector<float> coarseS;
        resizeProb(coarse.data(), w, h, S, S, coarseS);
        std::vector<float> input(static_cast<size_t>(5) * S * S, 0.0f);
        for (int c = 0; c < 3; ++c)
            for (size_t i = 0; i < static_cast<size_t>(S) * S; ++i)
                input[static_cast<size_t>(c) * S * S + i] = rgb[i * 3 + c];
        std::copy(coarseS.begin(), coarseS.end(),
                  input.begin() + static_cast<std::ptrdiff_t>(
                                      static_cast<size_t>(3) * static_cast<size_t>(S) *
                                      static_cast<size_t>(S)));
        std::copy(depth.begin(), depth.end(),
                  input.begin() + static_cast<std::ptrdiff_t>(
                                      static_cast<size_t>(4) * static_cast<size_t>(S) *
                                      static_cast<size_t>(S)));
        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const int64_t shape[4] = {1, 5, S, S};
        Ort::Value in = Ort::Value::CreateTensor<float>(mem, input.data(), input.size(), shape, 4);
        const char* inNames[] = {"image"};
        const char* outNames[] = {"prob"};
        std::vector<Ort::Value> outs = l.session->Run(Ort::RunOptions{nullptr}, inNames, &in, 1, outNames, 1);
        if (outs.empty() || !outs[0].IsTensor()) {
            err = "细化模型无输出张量";
            return false;
        }
        const auto info = outs[0].GetTensorTypeAndShapeInfo();
        const size_t count = info.GetElementCount();
        if (count != static_cast<size_t>(S) * S) {
            err = "细化模型输出张量尺寸不符";
            return false;
        }
        const float* p = outs[0].GetTensorData<float>();
        std::vector<float> outS(p, p + count);
        resizeProb(outS.data(), S, S, w, h, refined);
        return true;
    }

    void releaseSessions(const std::string& id) const {
        auto it = loaded.find(id);
        if (it == loaded.end()) return;
        it->second.session.reset();
        it->second.decoder.reset();
        it->second.tried = false;
        it->second.decTried = false;
        it->second.error.clear();
        it->second.decError.clear();
        cache.erase(id);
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
    m_impl->order.clear();
    m_impl->cache.clear();
}

std::string SegOnnxRunner::modelDir() const {
    std::lock_guard<std::mutex> lk(m_impl->mtx);
    return m_impl->resolveDir();
}

std::vector<SegModelEntry> SegOnnxRunner::models() const {
    std::lock_guard<std::mutex> lk(m_impl->mtx);
    m_impl->ensureRegistry();
    std::vector<SegModelEntry> out;
    for (const auto& id : m_impl->order) {
        auto it = m_impl->loaded.find(id);
        if (it != m_impl->loaded.end()) out.push_back(it->second.entry);
    }
    return out;
}

bool SegOnnxRunner::entry(const std::string& modelId, SegModelEntry* out) const {
    std::lock_guard<std::mutex> lk(m_impl->mtx);
    auto* l = m_impl->findLoaded(modelId);
    if (!l) return false;
    if (out) *out = l->entry;
    return true;
}

bool SegOnnxRunner::filesReady(const std::string& modelId, std::string* why) const {
    std::lock_guard<std::mutex> lk(m_impl->mtx);
    auto* l = m_impl->findLoaded(modelId);
    if (!l) {
        if (why) *why = "未注册的模型：" + modelId;
        return false;
    }
    if (!l->entry.fileExists) {
        if (why)
            *why = "模型文件缺失：" + (l->entry.path.empty() ? l->entry.file : l->entry.path) +
                   "（开源 SOTA 权重可运行 tools/fetch/fetch_seg_sota.py 获取）";
        return false;
    }
    if (!l->dataPath.empty() && !fileExists(l->dataPath)) {
        if (why) *why = "模型外置权重缺失：" + l->dataPath;
        return false;
    }
    if ((l->entry.kind == "sam1" || l->entry.kind == "sam2") &&
        (l->entry.decoderPath.empty() || !fileExists(l->entry.decoderPath))) {
        if (why)
            *why = "模型解码器文件缺失：" + (l->entry.decoderPath.empty() ? l->entry.decoderFile : l->entry.decoderPath);
        return false;
    }
    if (!l->decoderDataPath.empty() && !fileExists(l->decoderDataPath)) {
        if (why) *why = "模型解码器外置权重缺失：" + l->decoderDataPath;
        return false;
    }
    return true;
}

bool SegOnnxRunner::available(const std::string& modelId, std::string* why) const {
    std::lock_guard<std::mutex> lk(m_impl->mtx);
    auto* l = m_impl->findLoaded(modelId);
    if (!l) {
        if (why) *why = "未注册的模型：" + modelId;
        return false;
    }
    if (!m_impl->ensureSession(*l, why)) return false;
    if (l->entry.kind == "sam1" || l->entry.kind == "sam2") {
        if (!m_impl->ensureDecoder(*l, why)) return false;
    }
    return true;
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
    const std::string kind = l->entry.kind;
    try {
        if (kind == "sam1" || kind == "sam2") {
            if (!m_impl->ensureDecoder(*l, &err)) {
                m_impl->lastErr = err;
                return false;
            }
            const bool ok = kind == "sam1" ? m_impl->predictSam1(*l, frame, prompts, outW, outH, prob, err)
                                           : m_impl->predictSam2(*l, frame, prompts, outW, outH, prob, err);
            if (!ok) m_impl->lastErr = err;
            return ok;
        }
        if (kind == "dino_proto") {
            const bool ok = m_impl->predictDino(*l, frame, prompts, outW, outH, prob, err);
            if (!ok) m_impl->lastErr = err;
            return ok;
        }
        if (kind == "pico") {
            const bool ok = m_impl->predictPico(*l, frame, prompts, outW, outH, prob, err);
            if (!ok) m_impl->lastErr = err;
            return ok;
        }
        if (kind == "refiner") {
            err = "细化模型不支持 predict，请使用 predictRefine";
            return false;
        }
        return m_impl->runDense(*l, frame, prompts, outW, outH, prob, err);
    } catch (const Ort::Exception& e) {
        err = std::string("ONNX Runtime 推理失败：") + errText(e);
        m_impl->lastErr = err;
        return false;
    } catch (const std::exception& e) {
        err = std::string("推理异常：") + e.what();
        m_impl->lastErr = err;
        return false;
    }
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
    try {
        return m_impl->runRefine(*l, frame, coarse, w, h, refined, err);
    } catch (const Ort::Exception& e) {
        err = std::string("ONNX Runtime 推理失败：") + errText(e);
        return false;
    } catch (const std::exception& e) {
        err = std::string("推理异常：") + e.what();
        return false;
    }
}

}  // namespace pcdv::seg
