#pragma once

/**
 * Palette.h — 渲染层配色入口（零硬编码颜色）。
 *
 * 渲染层不读取 app/ 的 ThemeManager（依赖只向下），由 app 在装配时把
 * design-tokens.json 的色值经 setFromToken() 注入。所有字段默认中性黑，
 * 未注入时不会“猜”出一个裸色值——这是 P0-2（禁硬编码颜色）的落地方式。
 */

#include <array>
#include <string_view>

namespace pcdv::render {

/** 0..1 的 sRGB 三通道，顺序 RGB。 */
using Rgb = std::array<float, 3>;

struct RendererPalette {
    Rgb viewportBg1{};   // --viewport-bg-1
    Rgb viewportBg2{};   // --viewport-bg-2
    Rgb gridLine{};      // --grid-line
    Rgb axisX{};         // --axis-x
    Rgb axisY{};         // --axis-y
    Rgb axisZ{};         // --axis-z
    Rgb normalLine{};    // --normal-line
    Rgb nanPoint{};      // --nan-point（AC-13 中灰）
    Rgb selection{};     // --selection-border
    Rgb defectOk{};      // --defect-ok
    Rgb defectNg{};      // --defect-ng

    /** 解析 '#RRGGBB' 或 '#RGB'。输入来自 Token，非法输入保持中性黑。 */
    static Rgb fromHex(std::string_view hex);
};

}  // namespace pcdv::render
