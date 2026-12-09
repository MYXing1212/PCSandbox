#include "Palette.h"

namespace pcdv::render {

Rgb RendererPalette::fromHex(std::string_view hex) {
    Rgb out{};  // 中性黑兜底：调用方注入的一定是 Token 值
    if (hex.size() < 4 || hex.front() != '#') return out;
    hex.remove_prefix(1);

    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };

    if (hex.size() == 3) {
        for (int i = 0; i < 3; ++i) {
            const int h = nibble(hex[static_cast<size_t>(i)]);
            out[static_cast<size_t>(i)] = h < 0 ? 0.0f : (h * 17) / 255.0f;
        }
        return out;
    }
    if (hex.size() < 6) return out;

    for (int i = 0; i < 3; ++i) {
        const int hi = nibble(hex[static_cast<size_t>(2 * i)]);
        const int lo = nibble(hex[static_cast<size_t>(2 * i + 1)]);
        if (hi < 0 || lo < 0) return out;
        out[static_cast<size_t>(i)] = (hi * 16 + lo) / 255.0f;
    }
    return out;
}

}  // namespace pcdv::render
