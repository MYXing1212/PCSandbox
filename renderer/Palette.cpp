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
            out[static_cast<size_t>(i)] = h < 0 ? 0.0f : static_cast<float>(h * 17) / 255.0f;
        }
        return out;
    }
    if (hex.size() < 6) return out;

    for (int i = 0; i < 3; ++i) {
        const size_t base = static_cast<size_t>(i) * 2;
        const int hi = nibble(hex[base]);
        const int lo = nibble(hex[base + 1]);
        if (hi < 0 || lo < 0) return out;
        out[static_cast<size_t>(i)] = static_cast<float>(hi * 16 + lo) / 255.0f;
    }
    return out;
}

}  // namespace pcdv::render
