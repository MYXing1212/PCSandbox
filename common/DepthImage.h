#pragma once

/**
 * DepthImage.h — 16bit 深度图实体（P0-F-04）。
 *
 * 物理量约定（§11.4）：depth_mm = raw * scale + offset；
 * scale=offset=0 表示未标定（消费方按 [0,1] 归一化并在指标中标注）。
 */

#include <cstdint>
#include <utility>
#include <vector>

namespace pcdv {

class DepthImage {
public:
    DepthImage() = default;

    uint32_t width() const { return m_w; }
    uint32_t height() const { return m_h; }
    float scale() const { return m_scale; }
    float offset() const { return m_offset; }
    void setCalibration(float s, float o) { m_scale = s; m_offset = o; }

    void allocate(uint32_t w, uint32_t h) {
        m_w = w;
        m_h = h;
        m_pixels.assign(static_cast<size_t>(w) * h, 0);
    }

    const std::vector<uint16_t>& pixels() const { return m_pixels; }
    std::vector<uint16_t>& pixels() { return m_pixels; }

    /** 归一化到 [0,1]（0=最小值，1=最大值），供伪彩渲染与 CNN 预处理。 */
    void normalized(std::vector<float>& out) const;

    /** 换算物理深度（mm）。 */
    inline float depthMm(uint16_t raw) const { return static_cast<float>(raw) * m_scale + m_offset; }

    /** 原始值域（0 处与 NaN 无关，uint16 恒有值域）。 */
    std::pair<uint16_t, uint16_t> rawRange() const;

private:
    std::vector<uint16_t> m_pixels;
    uint32_t m_w = 0;
    uint32_t m_h = 0;
    float m_scale = 0.0f;
    float m_offset = 0.0f;
};

}  // namespace pcdv
