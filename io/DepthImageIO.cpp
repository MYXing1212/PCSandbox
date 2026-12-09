/** DepthImageIO.cpp — 16bit PNG/TIFF 读（OpenCV IMREAD_UNCHANGED）+ sidecar 标定。 */

#include "DepthImageIO.h"

#include "../common/Log.h"

#include <opencv2/opencv.hpp>

#include <filesystem>
#include <fstream>

#include <rapidjson/document.h>

namespace pcdv {

namespace fs = std::filesystem;

bool readDepthImage(const std::string& path, DepthImage& out, std::string& err) {
    cv::Mat img = cv::imread(path, cv::IMREAD_UNCHANGED);
    if (img.empty()) { err = "深度图读取失败: " + path; return false; }
    if (img.depth() != CV_16U && img.depth() != CV_8U) {
        err = "深度图需 16bit（或 8bit）单通道: " + path; return false;
    }
    out.allocate(static_cast<uint32_t>(img.cols), static_cast<uint32_t>(img.rows));
    auto& px = out.pixels();
    for (int r = 0; r < img.rows; ++r) {
        for (int c = 0; c < img.cols; ++c) {
            px[static_cast<size_t>(r) * img.cols + c] =
                img.at<uint16_t>(r, c);  // CV_16U 直接取；CV_8U 低位扩展由 Mat 类型保证
        }
    }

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
                                  std::to_string(img.rows) + " " + path);
    return true;
}

}  // namespace pcdv
