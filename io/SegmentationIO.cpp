/** SegmentationIO.cpp — 分割结果导出实现（PNG 用 OpenCV 编码，JSON 用 rapidjson）。 */

#include "SegmentationIO.h"

#include "../common/Log.h"

#ifdef PCDV_HAVE_OPENCV
#include <opencv2/opencv.hpp>
#endif

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

#include <rapidjson/document.h>
#include <rapidjson/prettywriter.h>
#include <rapidjson/stringbuffer.h>

namespace pcdv::seg {

namespace fs = std::filesystem;

namespace {

#ifdef PCDV_HAVE_OPENCV
bool saveGray(const std::string& path, const std::vector<uint8_t>& data, int w, int h, std::string& err) {
    if (static_cast<int>(data.size()) != w * h) {
        err = "掩膜尺寸不符：" + path;
        return false;
    }
    cv::Mat m(h, w, CV_8UC1, const_cast<uint8_t*>(data.data()));
    if (!cv::imwrite(path, m)) {
        err = "掩膜写入失败：" + path;
        return false;
    }
    return true;
}
bool saveRgb(const std::string& path, const std::vector<uint8_t>& rgb, int w, int h, std::string& err) {
    if (static_cast<int>(rgb.size()) != w * h * 3) {
        err = "图像尺寸不符：" + path;
        return false;
    }
    cv::Mat m(h, w, CV_8UC3);
    for (int y = 0; y < h; ++y) {
        const auto rowBegin = static_cast<std::ptrdiff_t>(static_cast<size_t>(y) *
                                                           static_cast<size_t>(w) * 3);
        const auto rowEnd = static_cast<std::ptrdiff_t>(static_cast<size_t>(y + 1) *
                                                         static_cast<size_t>(w) * 3);
        std::copy(rgb.begin() + rowBegin, rgb.begin() + rowEnd, m.ptr<uint8_t>(y));
    }
    cv::Mat bgr;
    cv::cvtColor(m, bgr, cv::COLOR_RGB2BGR);
    if (!cv::imwrite(path, bgr)) {
        err = "叠加图写入失败：" + path;
        return false;
    }
    return true;
}
#endif

void addVec3(rapidjson::Value& arr, int x, int y, int z, rapidjson::Document::AllocatorType& alloc) {
    arr.SetArray();
    arr.PushBack(x, alloc);
    arr.PushBack(y, alloc);
    arr.PushBack(z, alloc);
}

}  // namespace

bool writeMaskPng(const SegResult& result, int label, const std::string& path, std::string& err) {
#ifndef PCDV_HAVE_OPENCV
    (void)result;
    (void)label;
    (void)path;
    err = "图像写入不可用：构建时未找到 OpenCV";
    return false;
#else
    const int w = result.width, h = result.height;
    if (!result.ok || static_cast<int>(result.labelMap.size()) != w * h) {
        err = "尚无有效分割结果，无法导出掩膜";
        return false;
    }
    std::vector<uint8_t> out(static_cast<size_t>(w) * h, 0);
    for (size_t i = 0; i < out.size(); ++i) {
        const int l = result.labelMap[i];
        if (label < 0) out[i] = static_cast<uint8_t>(std::min(l, 255));
        else if (label == 0) out[i] = (l == 1) ? 255 : 0;
        else out[i] = (l == label) ? 255 : 0;
    }
    return saveGray(path, out, w, h, err);
#endif
}

bool writeOverlayPng(const SegResult& result, const ImageFrame& frame, const std::string& path, std::string& err) {
#ifndef PCDV_HAVE_OPENCV
    (void)result;
    (void)frame;
    (void)path;
    err = "图像写入不可用：构建时未找到 OpenCV";
    return false;
#else
    if (!result.ok || !frame.valid() || result.width != frame.width || result.height != frame.height ||
        result.labelMap.size() != static_cast<size_t>(frame.width) * frame.height) {
        err = "分割结果与图像尺寸不一致，无法导出叠加图";
        return false;
    }
    const int w = frame.width, h = frame.height;
    std::vector<uint8_t> out(static_cast<size_t>(w) * h * 3, 0);
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        const uint8_t* p = frame.rgb.data() + i * 3;
        const int l = result.labelMap[i];
        if (l <= 0) {
            out[i * 3] = p[0];
            out[i * 3 + 1] = p[1];
            out[i * 3 + 2] = p[2];
            continue;
        }
        uint8_t c[3] = {0, 0, 0};
        instanceColor(l, c);
        for (int k = 0; k < 3; ++k)
            out[i * 3 + k] = static_cast<uint8_t>(std::lround(p[k] * 0.42 + c[k] * 0.58));
    }
    return saveRgb(path, out, w, h, err);
#endif
}

bool writeResultJson(const SegResult& result, const std::string& path, std::string& err,
                     const std::vector<std::string>& files) {
    rapidjson::Document d;
    d.SetObject();
    auto& A = d.GetAllocator();
    const auto S = [&](const char* k, const std::string& v) {
        rapidjson::Value key(k, A);
        rapidjson::Value val(v.c_str(), static_cast<rapidjson::SizeType>(v.size()), A);
        d.AddMember(key, val, A);
    };
    S("schema", "pcdv.seg.result/1");
    S("engine", result.engine);
    S("assist", result.assist);
    S("source_kind", result.sourceKind);
    S("note", result.note);
    d.AddMember("ok", result.ok, A);
    d.AddMember("dl_used", result.dlUsed, A);
    d.AddMember("auto_segmented", result.autoSegmented, A);
    d.AddMember("used_depth", result.usedDepth, A);
    d.AddMember("elapsed_ms", result.elapsedMs, A);
    {
        rapidjson::Value img(rapidjson::kObjectType);
        img.AddMember("width", result.width, A);
        img.AddMember("height", result.height, A);
        d.AddMember("image", img, A);
    }
    {
        rapidjson::Value opt(rapidjson::kObjectType);
        const std::string mid = mainModelId(result.options.model);
        rapidjson::Value mv(mid.c_str(), static_cast<rapidjson::SizeType>(mid.size()), A);
        opt.AddMember("model", mv, A);
        const std::string aid = assistId(result.options.assist);
        rapidjson::Value av(aid.c_str(), static_cast<rapidjson::SizeType>(aid.size()), A);
        opt.AddMember("assist", av, A);
        opt.AddMember("find_similar", result.options.findSimilar, A);
        opt.AddMember("similarity_threshold", result.options.similarityThreshold, A);
        opt.AddMember("depth_weight", result.options.depthWeight, A);
        opt.AddMember("min_area_ratio", result.options.minAreaRatio, A);
        d.AddMember("options", opt, A);
    }
    {
        rapidjson::Value pr(rapidjson::kObjectType);
        pr.AddMember("positive_points", result.prompts.positiveCount(), A);
        pr.AddMember("negative_points", result.prompts.negativeCount(), A);
        const std::string rk = result.prompts.region.kindText();
        rapidjson::Value rv(rk.c_str(), static_cast<rapidjson::SizeType>(rk.size()), A);
        pr.AddMember("region", rv, A);
        d.AddMember("prompts", pr, A);
    }
    {
        rapidjson::Value arr(rapidjson::kArrayType);
        for (const auto& in : result.instances) {
            rapidjson::Value o(rapidjson::kObjectType);
            o.AddMember("label", in.label, A);
            o.AddMember("primary", in.primary, A);
            o.AddMember("similarity", in.similarity, A);
            o.AddMember("area", in.area, A);
            o.AddMember("area_ratio", in.areaRatio, A);
            rapidjson::Value bbox(rapidjson::kArrayType), cen(rapidjson::kArrayType), rgb(rapidjson::kArrayType);
            bbox.PushBack(in.bx, A);
            bbox.PushBack(in.by, A);
            bbox.PushBack(in.bw, A);
            bbox.PushBack(in.bh, A);
            cen.PushBack(in.cx, A);
            cen.PushBack(in.cy, A);
            rgb.PushBack(in.meanRgb[0], A);
            rgb.PushBack(in.meanRgb[1], A);
            rgb.PushBack(in.meanRgb[2], A);
            o.AddMember("bbox_xywh", bbox, A);
            o.AddMember("centroid", cen, A);
            o.AddMember("mean_rgb", rgb, A);
            o.AddMember("has_depth", in.hasDepth, A);
            o.AddMember("mean_depth", in.meanDepth, A);
            arr.PushBack(o, A);
        }
        d.AddMember("instances", arr, A);
        d.AddMember("instance_count", static_cast<int>(result.instances.size()), A);
        d.AddMember("similar_count", result.similarCount(), A);
    }
    {
        rapidjson::Value arr(rapidjson::kArrayType);
        for (const auto& f : files) {
            rapidjson::Value v(f.c_str(), static_cast<rapidjson::SizeType>(f.size()), A);
            arr.PushBack(v, A);
        }
        d.AddMember("files", arr, A);
    }
    rapidjson::StringBuffer sb;
    rapidjson::PrettyWriter<rapidjson::StringBuffer> w(sb);
    w.SetIndent(' ', 2);
    d.Accept(w);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        err = "结果 JSON 写入失败：" + path;
        return false;
    }
    out.write(sb.GetString(), static_cast<std::streamsize>(sb.GetSize()));
    return out.good();
}

bool exportSegmentationPackage(const SegResult& result, const ImageFrame& frame, const std::string& dir,
                               std::string& err, std::vector<std::string>* written) {
    if (!result.ok || !frame.valid()) {
        err = "尚无有效分割结果，无法导出";
        return false;
    }
    std::error_code ec;
    fs::create_directories(fs::path(dir), ec);
    if (ec) {
        err = "创建导出目录失败：" + ec.message();
        return false;
    }
    const fs::path base(dir);
    std::vector<std::string> files;
    const auto push = [&](const fs::path& p) { files.push_back(p.string()); };
    const fs::path pMask = base / "mask_primary.png";
    if (!writeMaskPng(result, 0, pMask.string(), err)) return false;
    push(pMask);
    const fs::path pLabels = base / "mask_labels.png";
    if (!writeMaskPng(result, -1, pLabels.string(), err)) return false;
    push(pLabels);
    const fs::path pOverlay = base / "overlay.png";
    if (!writeOverlayPng(result, frame, pOverlay.string(), err)) return false;
    push(pOverlay);
    const fs::path pJson = base / "result.json";
    std::vector<std::string> names;
    names.reserve(files.size() + 1);
    for (const auto& f : files) names.push_back(fs::path(f).filename().string());
    names.push_back("result.json");
    if (!writeResultJson(result, pJson.string(), err, names)) return false;
    push(pJson);
    if (written) *written = files;
    Log::info("SegmentationIO", "导出分割结果包：" + dir + "（" + std::to_string(files.size()) + " 个文件）");
    return true;
}

}  // namespace pcdv::seg
