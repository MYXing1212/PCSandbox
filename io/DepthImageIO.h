#pragma once

/**
 * DepthImageIO.h — 深度图读入（16bit/8bit PNG·TIFF，P0-F-04）。
 *
 * 有 OpenCV 时用 imread(IMREAD_UNCHANGED) 读取；未找到 OpenCV 的构建会编译成
 * 伪实现（depthImageSupported()==false），主程序据此提示用户而非链接失败。
 * 元数据（尺寸/位深/数值范围）经 DepthImage 携带，属性面板展示。
 * scale/offset 从同名 .json sidecar 读（无则 0,0 = 未标定）。
 */

#include "../common/DepthImage.h"

#include <string>

namespace pcdv {

/** 当前构建是否具备深度图解码能力（依赖 OpenCV）。 */
bool depthImageSupported();

/** 读入深度图（16bit/8bit 单通道 PNG/TIFF）。失败返回 false + err。 */
bool readDepthImage(const std::string& path, DepthImage& out, std::string& err);

}  // namespace pcdv
