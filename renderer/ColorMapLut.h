#pragma once

/**
 * ColorMapLut.h — 256×1 RGBA LUT（单一数据源）。
 *
 * 3D 点着色与视口右缘色卡共用本类生成的同一份字节数组（UIUX §7 / 架构 §3.3）。
 * NaN / 越界点不写进 LUT——由 shader 用注入的 --nan-point Token 直接判定，
 * 保证 AC-13「NaN 显示中灰」永远不被 LUT 采样覆盖。
 *
 * 颜色停靠点是科学色谱的公开数值数据（viridis/turbo/coolwarm），不是主题色，
 * 因此以十进制 RGB 字节表达；主题色仍全部来自 design-tokens.json。
 */

#include "../common/PcdvTypes.h"

#include <array>
#include <cstdint>
#include <vector>

namespace pcdv::render {

class ColorMapLut {
public:
    static constexpr int kEntries = 256;

    /** 生成 LUT；colormap 由 PcdvTypes.h 的 ColorMap 枚举指定。 */
    explicit ColorMapLut(ColorMap map = ColorMap::Viridis);

    ColorMap map() const { return m_map; }
    const std::vector<uint8_t>& bytes() const { return m_bytes; }  // 256*4 RGBA
    const uint8_t* data() const { return m_bytes.data(); }

    /** 供 CPU 侧色卡/图例采样（t 截断到 0..1），返回 [r,g,b] 0..255。 */
    std::array<uint8_t, 3> sample(double t) const;

private:
    static std::array<uint8_t, 3> interpolate(ColorMap map, double t);

    ColorMap m_map;
    std::vector<uint8_t> m_bytes;
};

}  // namespace pcdv::render
