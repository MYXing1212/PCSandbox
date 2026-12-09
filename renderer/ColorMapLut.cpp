#include "ColorMapLut.h"

#include <algorithm>
#include <cmath>

namespace pcdv::render {
namespace {

using RGB = std::array<uint8_t, 3>;

// 科学色谱停靠点（十进制数据，非主题色）。均匀分布的锚点，线性插值。
constexpr RGB kViridis[] = {
    {68, 1, 84},   {72, 40, 120}, {62, 74, 137}, {49, 104, 142},
    {38, 130, 142}, {31, 158, 137}, {53, 183, 121}, {109, 205, 89},
    {180, 222, 44}, {253, 231, 37}
};
constexpr RGB kTurbo[] = {
    {48, 18, 59},   {65, 68, 135},  {62, 125, 181}, {54, 179, 186},
    {88, 214, 141}, {175, 240, 91}, {243, 224, 57}, {252, 163, 44},
    {229, 92, 20},  {122, 4, 3}
};
constexpr RGB kCoolwarm[] = {
    {59, 76, 192}, {101, 122, 224}, {159, 178, 240}, {220, 220, 220},
    {246, 197, 173}, {227, 137, 108}, {196, 78, 82}, {146, 0, 67}
};
constexpr RGB kQualitative8[] = {
    {42, 143, 189}, {76, 175, 109}, {229, 168, 59}, {224, 138, 60},
    {229, 96, 79},  {138, 111, 191}, {60, 191, 191}, {138, 111, 74}
};

template <size_t N>
RGB pick(const RGB (&stops)[N], double t) {
    const double clamped = std::clamp(t, 0.0, 1.0);
    const double pos = clamped * static_cast<double>(N - 1);
    const size_t lo = std::min(static_cast<size_t>(pos), N - 2);
    const double f = pos - static_cast<double>(lo);
    RGB out{};
    for (size_t c = 0; c < 3; ++c) {
        const double v = static_cast<double>(stops[lo][c]) * (1.0 - f) +
                         static_cast<double>(stops[lo + 1][c]) * f;
        out[c] = static_cast<uint8_t>(std::clamp(std::lround(v), 0L, 255L));
    }
    return out;
}

}  // namespace

ColorMapLut::ColorMapLut(ColorMap map) : m_map(map) {
    m_bytes.resize(static_cast<size_t>(kEntries) * 4);
    for (int i = 0; i < kEntries; ++i) {
        const RGB rgb = interpolate(map, static_cast<double>(i) / (kEntries - 1));
        const size_t base = static_cast<size_t>(i) * 4;
        m_bytes[base] = rgb[0];
        m_bytes[base + 1] = rgb[1];
        m_bytes[base + 2] = rgb[2];
        m_bytes[base + 3] = 255;
    }
}

std::array<uint8_t, 3> ColorMapLut::sample(double t) const {
    return interpolate(m_map, t);
}

std::array<uint8_t, 3> ColorMapLut::interpolate(ColorMap map, double t) {
    switch (map) {
        case ColorMap::Turbo:        return pick(kTurbo, t);
        case ColorMap::Coolwarm:     return pick(kCoolwarm, t);
        case ColorMap::Gray: {
            const uint8_t g = static_cast<uint8_t>(std::clamp(std::lround(t * 255.0), 0L, 255L));
            return {g, g, g};
        }
        case ColorMap::Qualitative8: {
            const size_t idx = std::min(static_cast<size_t>(t * 8.0), size_t{7});
            return kQualitative8[idx];
        }
        case ColorMap::Viridis:
        default:                     return pick(kViridis, t);
    }
}

}  // namespace pcdv::render
