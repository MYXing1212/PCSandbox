#pragma once

/**
 * Point.h — SoA 布局约定（ARCHITECTURE §4.2 / §7）。
 *
 * 全平台点云内存形态统一为 SoA 交错：
 *   xyz     : std::vector<float>，长度 3N，x,y,z 交错（与 PcdvPointBuffer.xyz 同构）
 *   normals : std::vector<float>，长度 3N（可空）
 *   rgb     : std::vector<uint8_t>，长度 3N（可空）
 *   labels  : std::vector<uint8_t>，长度 N（可空）
 *
 * 标量场走 ScalarField（名称+数据），PointCloud 持有多个。
 */

#include <cstdint>
#include <vector>

namespace pcdv {

/** SoA xyz 数组的元素索引：第 i 点的 x/y/z。 */
inline constexpr size_t xyzIndex(size_t i) noexcept { return 3 * i; }

/** SoA xyz 数组的分量索引：第 i 点的第 c 分量（c ∈ {0,1,2}）。 */
inline constexpr size_t xyzIndex(size_t i, int c) noexcept { return 3 * i + static_cast<size_t>(c); }

}  // namespace pcdv
