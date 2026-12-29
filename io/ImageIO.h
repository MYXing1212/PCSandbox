#pragma once

/**
 * ImageIO.h — 分割工作台图像读入（RGB / 灰度 / 深度+RGB 多通道）。
 *
 * 解码用 OpenCV（imread IMREAD_UNCHANGED）：
 *  - RGB / 灰度 : PNG/JPG/BMP/TIFF 的 8bit 1/3/4 通道；16bit 灰度按最小-最大归一化到 8bit 显示
 *  - 深度图     : 单通道 8bit / 16bit / 32F（TIFF），尺寸必须与 RGB 一致
 *  - 深度标定   : 同名 .json sidecar {"scale":..., "offset":...}（与 DepthImageIO 一致）；
 *                 raw==0 且图中存在非零像素时按无效像素处理（够用即可的工业惯例）
 *  - 自动配对   : 读 <base>.png 时会探测 <base>_depth.(png|tif|tiff) / <base>.depth.png，
 *                 尺寸合法则自动作为深度通道载入（→ 深度+RGB）
 *
 * 失败时返回 false 并给出中文 err；不抛异常。
 */

#include "../common/ImageFrame.h"

#include <string>

namespace pcdv {

/** 当前构建是否具备图像解码能力（依赖 OpenCV）。 */
bool segImageSupported();

/** 读入 RGB / 灰度图像；存在同名深度 sidecar 时自动附带深度。 */
bool readSegImage(const std::string& rgbPath, ImageFrame& out, std::string& err);

/** 读入 RGB/灰度 + 显式深度图（尺寸不一致直接失败，不缩放）。 */
bool readSegImageWithDepth(const std::string& rgbPath, const std::string& depthPath,
                           ImageFrame& out, std::string& err);

/** 只读深度图并挂到已载入 RGB 的 frame 上；校验尺寸一致。 */
bool attachDepthMap(const std::string& depthPath, ImageFrame& frame, std::string& err);

/** 查找与 RGB 文件配对的深度 sidecar（找不到返回空串）。 */
std::string findDepthSidecar(const std::string& rgbPath);

/** 自由函数：单张 RGB/灰度/深度 文件直接解码成 ImageFrame（供测试与工具使用）。 */
bool readImageAny(const std::string& path, ImageFrame& out, std::string& err);

}  // namespace pcdv
