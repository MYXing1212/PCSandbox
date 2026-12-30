/** ImageIO.cpp — RGB/灰度/深度+RGB 图像读入（OpenCV 解码 + JSON 标定 sidecar）。 */

#include "ImageIO.h"

#include "../common/Log.h"

#ifdef PCDV_HAVE_OPENCV
#include <opencv2/opencv.hpp>
#endif

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>

#include <rapidjson/document.h>

namespace pcdv {

namespace fs = std::filesystem;

namespace {

constexpr int kMaxDim = 16384;
constexpr long long kMaxPixels = 64000000LL;

std::string lowerExt(const std::string& path) {
    std::string ext = fs::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

bool isImageExt(const std::string& path) {
    const std::string e = lowerExt(path);
    return e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".bmp" || e == ".tif" ||
           e == ".tiff";
}

#ifdef PCDV_HAVE_OPENCV

void readCalibration(const std::string& depthPath, bool& calibrated, float& scale, float& offset) {
    std::filesystem::path js = std::filesystem::path(depthPath);
    js.replace_extension(".json");
    std::error_code ec;
    if (!fs::exists(js, ec)) return;
    std::ifstream f(js);
    if (!f) return;
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    rapidjson::Document d;
    if (d.Parse(text.c_str()).HasParseError() || !d.IsObject()) return;
    float s = 0.0f, o = 0.0f;
    if (d.HasMember("scale") && d["scale"].IsNumber()) s = d["scale"].GetFloat();
    if (d.HasMember("offset") && d["offset"].IsNumber()) o = d["offset"].GetFloat();
    if (s == 0.0f && o == 0.0f) return;
    calibrated = true;
    scale = s;
    offset = o;
}

bool decodeColor(const std::string& path, ImageFrame& out, std::string& err, bool& usedGray) {
    cv::Mat img = cv::imread(path, cv::IMREAD_UNCHANGED);
    if (img.empty()) {
        err = "图像读取失败（文件不存在或格式不受支持）：" + path;
        return false;
    }
    if (img.cols <= 0 || img.rows <= 0 || img.cols > kMaxDim || img.rows > kMaxDim ||
        static_cast<long long>(img.cols) * img.rows > kMaxPixels) {
        err = "图像尺寸不合法或过大（上限 16384×16384 / 6400 万像素）：" + path;
        return false;
    }
    const int w = img.cols, h = img.rows;
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    out.clear();
    out.width = w;
    out.height = h;
    out.rgb.assign(n * 3, 0);
    out.sourcePath = path;
    usedGray = false;

    const int cn = img.channels();
    if (cn == 1) {
        usedGray = true;
        out.sourceGray = true;
        double mn = 0.0, mx = 255.0;
        if (img.depth() != CV_8U) cv::minMaxLoc(img, &mn, &mx);
        if (img.depth() == CV_8U) {
            out.sourceBitDepth = 8;
            for (int y = 0; y < h; ++y) {
                const uint8_t* row = img.ptr<uint8_t>(y);
                uint8_t* dst = out.rgb.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 3;
                for (int x = 0; x < w; ++x) {
                    const uint8_t v = row[x];
                    const size_t o = static_cast<size_t>(x) * 3;
                    dst[o] = v;
                    dst[o + 1] = v;
                    dst[o + 2] = v;
                }
            }
        } else if (img.depth() == CV_16U) {
            out.sourceBitDepth = 16;
            const double span = mx - mn;
            const double k = span > 1e-9 ? 255.0 / span : 0.0;
            for (int y = 0; y < h; ++y) {
                const uint16_t* row = img.ptr<uint16_t>(y);
                uint8_t* dst = out.rgb.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 3;
                for (int x = 0; x < w; ++x) {
                    const double t = span > 1e-9 ? (static_cast<double>(row[x]) - mn) * k : 0.0;
                    const uint8_t v = static_cast<uint8_t>(std::lround(std::clamp(t, 0.0, 255.0)));
                    const size_t o = static_cast<size_t>(x) * 3;
                    dst[o] = v;
                    dst[o + 1] = v;
                    dst[o + 2] = v;
                }
            }
        } else {
            // 32F 单通道按最小-最大归一化显示
            cv::Mat f32;
            img.convertTo(f32, CV_32F);
            cv::minMaxLoc(f32, &mn, &mx);
            out.sourceBitDepth = 32;
            const double span = mx - mn;
            for (int y = 0; y < h; ++y) {
                const float* row = f32.ptr<float>(y);
                uint8_t* dst = out.rgb.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 3;
                for (int x = 0; x < w; ++x) {
                    const double t = span > 1e-9 ? (static_cast<double>(row[x]) - mn) / span * 255.0 : 0.0;
                    const uint8_t v = static_cast<uint8_t>(std::lround(std::clamp(t, 0.0, 255.0)));
                    const size_t o = static_cast<size_t>(x) * 3;
                    dst[o] = v;
                    dst[o + 1] = v;
                    dst[o + 2] = v;
                }
            }
        }
        return true;
    }

    out.sourceGray = false;
    cv::Mat bgr;
    if (img.depth() == CV_8U) {
        out.sourceBitDepth = 8;
        if (cn == 3) bgr = img;
        else if (cn == 4) {
            // BGRA：去 alpha（工业相机彩色图常带透明通道，直接取 BGR）
            std::vector<cv::Mat> ch;
            cv::split(img, ch);
            cv::merge(std::vector<cv::Mat>{ch[0], ch[1], ch[2]}, bgr);
        } else {
            err = "不支持的彩色通道数：" + std::to_string(cn) + "（" + path + "）";
            return false;
        }
    } else if (img.depth() == CV_16U) {
        out.sourceBitDepth = 16;
        cv::Mat tmp;
        if (cn == 3) tmp = img;
        else if (cn == 4) {
            std::vector<cv::Mat> ch;
            cv::split(img, ch);
            cv::merge(std::vector<cv::Mat>{ch[0], ch[1], ch[2]}, tmp);
        } else {
            err = "不支持的彩色通道数：" + std::to_string(cn) + "（" + path + "）";
            return false;
        }
        tmp.convertTo(bgr, CV_8U, 1.0 / 257.0);
    } else if (img.depth() == CV_32F || img.depth() == CV_64F) {
        out.sourceBitDepth = 32;
        cv::Mat tmp;
        img.convertTo(tmp, CV_32F);
        double mn = 0.0, mx = 0.0;
        cv::minMaxLoc(tmp, &mn, &mx);
        const double span = mx - mn;
        cv::Mat bgr8(h, w, CV_8UC3, cv::Scalar(0, 0, 0));
        for (int y = 0; y < h; ++y) {
            const float* row = tmp.ptr<float>(y);
            uint8_t* dst = bgr8.ptr<uint8_t>(y);
            for (int x = 0; x < w; ++x) {
                for (int c = 0; c < 3 && c < cn; ++c) {
                    const double t = span > 1e-9 ? (static_cast<double>(row[x * cn + c]) - mn) / span * 255.0 : 0.0;
                    dst[3 * x + c] = static_cast<uint8_t>(std::lround(std::clamp(t, 0.0, 255.0)));
                }
            }
        }
        bgr = bgr8;
    } else {
        err = "不支持的图像位深（" + path + "）";
        return false;
    }

    cv::Mat rgb;
    cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
    cv::Mat merged;
    if (rgb.channels() == 3) merged = rgb;
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = merged.ptr<uint8_t>(y);
        std::copy(row, row + static_cast<size_t>(w) * 3,
                  out.rgb.data() + static_cast<size_t>(y) * w * 3);
    }
    return true;
}

bool decodeDepth(const std::string& path, ImageFrame& frame, std::string& err) {
    cv::Mat raw = cv::imread(path, cv::IMREAD_UNCHANGED);
    if (raw.empty()) {
        err = "深度图读取失败（文件不存在或格式不受支持）：" + path;
        return false;
    }
    if (raw.channels() != 1) {
        err = "深度图需为单通道图像（当前 " + std::to_string(raw.channels()) + " 通道）：" + path;
        return false;
    }
    if (raw.depth() != CV_8U && raw.depth() != CV_16U && raw.depth() != CV_32F &&
        raw.depth() != CV_64F) {
        err = "深度图需为 8bit / 16bit / 32F 单通道：" + path;
        return false;
    }
    if (raw.cols != frame.width || raw.rows != frame.height) {
        err = "深度图尺寸 " + std::to_string(raw.cols) + "×" + std::to_string(raw.rows) +
              " 与 RGB 图像 " + std::to_string(frame.width) + "×" + std::to_string(frame.height) +
              " 不一致（需同一相机视场/分辨率）：" + path;
        return false;
    }
    const int w = raw.cols, h = raw.rows;
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<float> vals(n, 0.0f);
    std::vector<uint8_t> finite(n, 0);
    size_t zeros = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t idx = static_cast<size_t>(y) * w + x;
            double v = 0.0;
            bool ok = true;
            switch (raw.depth()) {
                case CV_8U: v = raw.ptr<uint8_t>(y)[x]; break;
                case CV_16U: v = raw.ptr<uint16_t>(y)[x]; break;
                case CV_32F: {
                    const float f = raw.ptr<float>(y)[x];
                    ok = std::isfinite(f);
                    v = static_cast<double>(f);
                    break;
                }
                default: {
                    const double f = raw.ptr<double>(y)[x];
                    ok = std::isfinite(f);
                    v = f;
                    break;
                }
            }
            if (!ok || v <= 0.0) {
                if (v == 0.0) ++zeros;
                vals[idx] = 0.0f;
                finite[idx] = 0;
                continue;
            }
            vals[idx] = static_cast<float>(v);
            finite[idx] = 1;
        }
    }
    const bool zeroInvalid = zeros > 0;   // 存在 0 时视为无效像素（raw==0 = 无回波）
    float mn = std::numeric_limits<float>::max();
    float mx = std::numeric_limits<float>::lowest();
    int validCount = 0;
    for (size_t i = 0; i < n; ++i) {
        const bool ok = finite[i] && (!zeroInvalid || vals[i] > 0.0f) && vals[i] > 0.0f;
        if (!ok) {
            frame.depthValid[i] = 0;
            continue;
        }
        frame.depthValid[i] = 1;
        frame.depth[i] = vals[i];
        mn = std::min(mn, vals[i]);
        mx = std::max(mx, vals[i]);
        ++validCount;
    }
    if (validCount == 0) {
        err = "深度图没有有效像素（全为 0 或非有限值）：" + path;
        return false;
    }
    if (frame.sourceGray) frame.sourceGray = false;  // 有深度即按 深度+RGB 处理
    frame.depthPath = path;
    frame.depthMin = mn;
    frame.depthMax = mx;
    frame.validDepthCount = validCount;
    frame.depthBitDepth = raw.depth() == CV_8U ? 8 : (raw.depth() == CV_16U ? 16 : 32);
    bool calibrated = false;
    float scale = 0.0f, offset = 0.0f;
    readCalibration(path, calibrated, scale, offset);
    frame.depthCalibrated = calibrated;
    frame.depthScale = scale;
    frame.depthOffset = offset;
    Log::info("ImageIO", "载入深度图 " + std::to_string(w) + "x" + std::to_string(h) +
                             " raw=[" + std::to_string(mn) + "," + std::to_string(mx) + "] " +
                             (calibrated ? "已标定" : "未标定") + " " + path);
    return true;
}

#endif  // PCDV_HAVE_OPENCV

}  // namespace

bool segImageSupported() {
#ifdef PCDV_HAVE_OPENCV
    return true;
#else
    return false;
#endif
}

std::string findDepthSidecar(const std::string& rgbPath) {
    std::error_code ec;
    const fs::path p(rgbPath);
    const fs::path dir = p.parent_path();
    const std::string base = p.stem().string();
    std::vector<std::string> stems{base};
    // <base>_rgb.png / <base>_color.png 也允许与 <base>_depth.png 配对
    for (const char* suffix : {"_rgb", "_color", "_RGB", "_COLOR"}) {
        const std::string sfx(suffix);
        if (base.size() > sfx.size() && base.compare(base.size() - sfx.size(), sfx.size(), sfx) == 0)
            stems.push_back(base.substr(0, base.size() - sfx.size()));
    }
    const char* exts[] = {".png", ".tif", ".tiff", ".PNG", ".TIF", ".TIFF"};
    for (const std::string& stem : stems) {
        for (const char* ext : exts) {
            const fs::path cand = dir / (stem + "_depth" + ext);
            if (fs::exists(cand, ec) && fs::is_regular_file(cand, ec)) return cand.string();
            const fs::path cand2 = dir / (stem + ".depth" + ext);
            if (fs::exists(cand2, ec) && fs::is_regular_file(cand2, ec)) return cand2.string();
        }
    }
    return std::string();
}

#ifdef PCDV_HAVE_OPENCV

bool attachDepthMap(const std::string& depthPath, ImageFrame& frame, std::string& err) {
    if (!frame.hasImage()) {
        err = "尚未载入 RGB/灰度图像";
        return false;
    }
    ImageFrame tmp = frame;
    const size_t n = static_cast<size_t>(frame.width) * static_cast<size_t>(frame.height);
    tmp.depth.assign(n, 0.0f);
    tmp.depthValid.assign(n, 0);
    tmp.depthPath.clear();
    tmp.depthCalibrated = false;
    tmp.depthScale = tmp.depthOffset = 0.0f;
    tmp.depthMin = tmp.depthMax = 0.0f;
    tmp.validDepthCount = 0;
    tmp.depthBitDepth = 0;
    if (!decodeDepth(depthPath, tmp, err)) return false;
    frame = std::move(tmp);
    return true;
}

bool readSegImage(const std::string& rgbPath, ImageFrame& out, std::string& err) {
    if (!segImageSupported()) {
        err = "图像解码不可用：构建时未找到 OpenCV";
        return false;
    }
    if (!isImageExt(rgbPath)) {
        err = "不支持的图像格式（支持 PNG/JPG/BMP/TIFF）：" + rgbPath;
        return false;
    }
    ImageFrame frame;
    bool usedGray = false;
    if (!decodeColor(rgbPath, frame, err, usedGray)) return false;
    const std::string side = findDepthSidecar(rgbPath);
    if (!side.empty()) {
        std::string derr;
        if (attachDepthMap(side, frame, derr)) {
            Log::info("ImageIO", "自动配对深度图：" + side);
        } else {
            Log::warn("ImageIO", "附近找到深度图但未载入：" + derr);
        }
    }
    out = std::move(frame);
    return true;
}

bool readSegImageWithDepth(const std::string& rgbPath, const std::string& depthPath,
                           ImageFrame& out, std::string& err) {
    if (!segImageSupported()) {
        err = "图像解码不可用：构建时未找到 OpenCV";
        return false;
    }
    if (!isImageExt(rgbPath)) {
        err = "不支持的图像格式（支持 PNG/JPG/BMP/TIFF）：" + rgbPath;
        return false;
    }
    ImageFrame frame;
    bool usedGray = false;
    if (!decodeColor(rgbPath, frame, err, usedGray)) return false;
    const size_t n = static_cast<size_t>(frame.width) * static_cast<size_t>(frame.height);
    frame.depth.assign(n, 0.0f);
    frame.depthValid.assign(n, 0);
    if (!decodeDepth(depthPath, frame, err)) return false;
    out = std::move(frame);
    return true;
}

bool readImageAny(const std::string& path, ImageFrame& out, std::string& err) {
    return readSegImage(path, out, err);
}

#else  // !PCDV_HAVE_OPENCV

bool attachDepthMap(const std::string&, ImageFrame&, std::string& err) {
    err = "深度图读入不可用：构建时未找到 OpenCV";
    return false;
}
bool readSegImage(const std::string&, ImageFrame&, std::string& err) {
    err = "图像解码不可用：构建时未找到 OpenCV";
    return false;
}
bool readSegImageWithDepth(const std::string&, const std::string&, ImageFrame&, std::string& err) {
    err = "图像解码不可用：构建时未找到 OpenCV";
    return false;
}
bool readImageAny(const std::string&, ImageFrame&, std::string& err) {
    err = "图像解码不可用：构建时未找到 OpenCV";
    return false;
}

#endif  // PCDV_HAVE_OPENCV

}  // namespace pcdv
