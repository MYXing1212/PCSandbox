#pragma once

/**
 * PcdvTypes.h — 全局版本宏与跨模块通用枚举。
 *
 * 注意：算法 DLL 的 ABI 错误码（PcdvStatus）与 POD 契约在
 * algo_sdk/PcdvAlgoTypes.h（纯 C，主程序与 DLL 共用），此处只放
 * 平台内部通用类型，避免两处定义漂移。
 *
 * 单位约定（ARCHITECTURE §11.4）：
 *   几何量一律毫米（mm）；角度用度；变换矩阵 4x4 行主序，目标 = source × T；
 *   深度图 depth_mm = raw * scale + offset；耗时 ms。
 */

#include <cstdint>

#define PCDV_VERSION_MAJOR 0
#define PCDV_VERSION_MINOR 1
#define PCDV_VERSION_PATCH 0

#define PCDV_VERSION_STRING "0.1.0"
#define PCDV_PRODUCT_NAME_CN "鉴云 CloudSentry"
#define PCDV_PROJECT_CODE "PCDV"

namespace pcdv {

/** 三态判定（指标达标判定用：true/false/无参考）。 */
enum class TriState : int8_t {
    Unknown = -1,  ///< 无参考阈值（报告值）
    False   = 0,   ///< 超标（danger）
    True    = 1    ///< 达标（success）
};

/** 日志级别（与 spdlog 级别对齐，Console 分级着色数据源）。 */
enum class LogLevel : int {
    Debug = 0,
    Info  = 1,
    Warn  = 2,
    Error = 3
};

/** 视口背景档位（UIUX §2 双档）。 */
enum class ViewportBackground : int {
    Default = 0,  // token: viewport-bg-1
    Neutral = 1   // token: viewport-bg-2
};

/** 着色模式（P0-E-03）。 */
enum class ShadingMode : int {
    Rgb       = 0,   // 顶点 RGB
    Normal    = 1,   // 法线着色（x,y,z → R,G,B）
    ScalarLut = 2,   // 激活标量场 + LUT（viridis/turbo/coolwarm/灰度）
    Intensity = 3,   // 强度灰度
    Classify  = 4    // labels 定性 8 色
};

/** ColorMap 类型（P0-E-03，256 项 LUT 纹理）。 */
enum class ColorMap : int {
    Viridis  = 0,
    Turbo    = 1,
    Coolwarm = 2,
    Gray     = 3,
    Qualitative8 = 4
};

inline constexpr uint32_t kDefaultChunkPoints = 250000;  ///< ChunkedRunner 每块点数上限（§5.4）
inline constexpr uint32_t kDefaultPointBudget  = 8000000;///< LOD 全局点预算（§3.2）

}  // namespace pcdv
