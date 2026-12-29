#pragma once

/**
 * ImageFrame.h — 分割工作台图像帧（RGB / 灰度 / 深度+RGB）。
 *
 * 与业务无关的纯数据容器：
 *  - rgb    : 始终是 w*h*3 的 8bit RGB（灰度图三通道复制，供渲染与导出统一消费）
 *  - depth  : 可选，w*h 的原始深度值（uint8/uint16/float 解码后的 float），空 = 无深度
 *  - valid  : 与 depth 等长，1=有效；读入时 raw==0 在存在非零像素时视为无效
 *  - 标定   : depth_mm = raw * scale + offset（scale=offset=0 表示未标定）
 *
 * 解码（OpenCV）在 io/ImageIO.cpp；本文件不依赖 OpenCV/Qt，可被单测直接构造。
 */

#include <cstdint>
#include <string>
#include <vector>

namespace pcdv {

struct ImageFrame {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgb;            // w*h*3 RGB888
    std::vector<float> depth;            // w*h raw depth（可空）
    std::vector<uint8_t> depthValid;     // w*h 0/1（与 depth 等长）
    bool sourceGray = false;             // 源图单通道（灰度图）
    int sourceBitDepth = 8;              // 源图位深 8/16/32
    std::string sourcePath;
    std::string depthPath;
    bool depthCalibrated = false;
    float depthScale = 0.0f;
    float depthOffset = 0.0f;
    float depthMin = 0.0f;               // 有效深度原始值范围
    float depthMax = 0.0f;
    int depthBitDepth = 0;               // 0 = 无深度
    int validDepthCount = 0;

    bool hasDepth() const {
        const size_t n = static_cast<size_t>(width) * static_cast<size_t>(height);
        return width > 0 && height > 0 && depth.size() == n && depthValid.size() == n;
    }
    bool hasImage() const {
        return width > 0 && height > 0 &&
               rgb.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 3u;
    }
    bool valid() const { return hasImage(); }
    void clear() { *this = ImageFrame(); }

    /** 类型文案：RGB / 灰度 / 深度+RGB（缺失深度时退回 RGB / 灰度）。 */
    std::string kindText() const;
    /** 是否有效深度像素（越界或越界坐标返回 false）。 */
    bool depthOk(int x, int y) const;
    /** 像素深度换算 mm（未标定返回原始值）。 */
    float depthMm(float raw) const { return raw * depthScale + depthOffset; }
    /** 标定量测值：已标定 → mm；未标定 → 原始值。 */
    float depthValue(float raw) const { return depthCalibrated ? depthMm(raw) : raw; }
};

}  // namespace pcdv
