/** DepthImageIO.cpp — 16bit/8bit PNG·TIFF 读（OpenCV IMREAD_UNCHANGED）+ sidecar 标定。 */

#include "DepthImageIO.h"

#include "../common/Log.h"

#ifdef PCDV_HAVE_OPENCV
#include <opencv2/opencv.hpp>
#endif

#include <filesystem>
#include <fstream>

#include <rapidjson/document.h>

namespace pcdv {

namespace fs = std::filesystem;

bool depthImageSupported() {
#ifdef PCDV_HAVE_OPENCV
    return true;
#else
    return false;
#endif
}

#ifdef PCDV_HAVE_OPENCV

bool readDepthImage(const std::string& path, DepthImage& out, std::string& err) {
    cv::Mat img = cv::imread(path, cv::IMREAD_UNCHANGED);
    if (img.empty()) { err = "深度图读取失败（文件不存在或格式不受支持）: " + path; return false; }
    if (img.channels() != 1) {
        err = "深度图需为单通道（当前 " + std::to_string(img.channels()) + " 通道）: " + path;
        return false;
    }
    if (img.depth() != CV_16U && img.depth() != CV_8U) {
        err = "深度图需 16bit 或 8bit 无符号整数: " + path; return false;
    }
    const bool is16 = (img.depth() == CV_16U);
    out.allocate(static_cast<uint32_t>(img.cols), static_cast<uint32_t>(img.rows));
    auto& px = out.pixels();
    if (is16) {
        for (int r = 0; r < img.rows; ++r) {
            const uint16_t* row = img.ptr<uint16_t>(r);
            for (int c = 0; c < img.cols; ++c) {
                px[static_cast<size_t>(r) * img.cols + c] = row[c];
            }
        }
    } else {
        // 8bit 灰度按位深线性扩展到 0..65535（×257），避免按 uint16 错读内存。
        for (int r = 0; r < img.rows; ++r) {
            const uint8_t* row = img.ptr<uint8_t>(r);
            for (int c = 0; c < img.cols; ++c) {
                px[static_cast<size_t>(r) * img.cols + c] = static_cast<uint16_t>(row[c]) * 257u;
            }
        }
    }
    out.setSourcePath(path);
    out.setBitDepth(is16 ? 16 : 8);

    // 同名 .json sidecar 标定：{"scale":...,"offset":...}；无则 0,0（未标定）
    fs::path sidecar = fs::path(path);
    sidecar.replace_extension(".json");
    if (fs::exists(sidecar)) {
        std::ifstream f(sidecar);
        std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        rapidjson::Document d;
        if (!d.Parse(text.c_str()).HasParseError() && d.IsObject()) {
            float s = 0.0f, o = 0.0f;
            if (d.HasMember("scale") && d["scale"].IsNumber()) s = d["scale"].GetFloat();
            if (d.HasMember("offset") && d["offset"].IsNumber()) o = d["offset"].GetFloat();
            out.setCalibration(s, o);
        }
    }
    Log::info("DepthImageIO", "载入深度图 " + std::to_string(img.cols) + "x" +
                                  std::to_string(img.rows) + " " + (is16 ? "16bit " : "8bit ") + path);
    return true;
}

#else  // !PCDV_HAVE_OPENCV

bool readDepthImage(const std::string& path, DepthImage& out, std::string& err) {
    (void)path;
    (void)out;
    err = "深度图读入不可用：构建时未找到 OpenCV（需重新配置 PCDV_OPENCV_DIR）";
    return false;
}

#endif  // PCDV_HAVE_OPENCV

}  // namespace pcdv
