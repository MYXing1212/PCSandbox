#pragma once

/**
 * DepthImageIO.h — 深度图读入（16bit PNG/TIFF，P0-F-04）。
 *
 * OpenCV imread(IMREAD_UNCHANGED)；元数据（尺寸/位深/数值范围）经 DepthImage
 * 携带，属性面板展示。scale/offset 从同名 .json sidecar 读（无则 0,0 = 未标定）。
 */

#include "../common/DepthImage.h"

#include <string>

namespace pcdv {

/** 读入深度图（16bit PNG/TIFF）。失败返回 false + err。 */
bool readDepthImage(const std::string& path, DepthImage& out, std::string& err);

}  // namespace pcdv
