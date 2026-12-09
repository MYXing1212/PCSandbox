#pragma once

/**
 * Morton.h — 64 位 Morton 码（xyz 各 21 bit，架构 §3.2）。
 *
 * 用途：把点云按空间局部性重排，排序后天然形成八叉树叶序，实现免指针建树。
 * header-only，仅依赖标准库。
 */

#include <cstdint>

namespace pcdv::render {

/** 21 位交错（低位在偶数位）。坐标须先归一化到 [0, 2^21)。 */
constexpr uint64_t morton3(uint32_t x, uint32_t y, uint32_t z) {
    auto spread = [](uint32_t v) -> uint64_t {
        uint64_t r = v;
        r = (r | (r << 32)) & 0x1f00000000ffffULL;
        r = (r | (r << 16)) & 0x1f0000ff0000ffULL;
        r = (r | (r << 8))  & 0x100f00f00f00f00fULL;
        r = (r | (r << 4))  & 0x10c30c30c30c30c3ULL;
        r = (r | (r << 2))  & 0x1249249249249249ULL;
        return r;
    };
    return spread(x) | (spread(y) << 1) | (spread(z) << 2);
}

/** 浮点坐标 → 21 位整数（Aabb 归一化，输入须为 0..1）。 */
constexpr uint32_t quantize21(double unit) {
    if (unit <= 0.0) return 0;
    if (unit >= 1.0) return (1u << 21) - 1;
    return static_cast<uint32_t>(unit * static_cast<double>(1u << 21));
}

}  // namespace pcdv::render
