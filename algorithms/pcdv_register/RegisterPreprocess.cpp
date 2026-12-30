/** RegisterPreprocess.cpp — voxel.json 读取 + 尺度归一（训练/推理同源口径 AC-06）。 */

#include "RegisterPreprocess.h"

#include <rapidjson/document.h>

#include <cstdio>
#include <filesystem>
#include <string>

namespace pcdv::algo {

namespace fs = std::filesystem;

VoxelConfig loadVoxelConfig(const char* modelDir) {
    VoxelConfig cfg;
    if (!modelDir) return cfg;
    const fs::path p = fs::path(modelDir) / "register" / "voxel.json";
    if (!fs::exists(p)) return cfg;
    std::FILE* f = nullptr;
    if (fopen_s(&f, p.string().c_str(), "rb") != 0 || !f) return cfg;
    std::string text;
    char buf[2048];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    if (std::fclose(f) != 0) { /* 只读配置：关闭失败不影响已读内容，忽略 */ }
    rapidjson::Document d;
    if (!d.Parse(text.c_str()).HasParseError() && d.IsObject() &&
        d.HasMember("voxel_size_cm") && d["voxel_size_cm"].IsNumber()) {
        cfg.voxelSizeCm = d["voxel_size_cm"].GetDouble();
        cfg.loaded = true;
    }
    return cfg;
}

double normalizeScale(const PcdvPointBuffer& cloud, double voxelSizeCm) {
    if (!cloud.xyz || cloud.count < 2 || voxelSizeCm <= 0) return 1.0;
    // 估算平均最近邻间距：用连续点间距离粗估（Morton 序空间连续，§5.4）
    const uint64_t samples = cloud.count < 1000 ? cloud.count : 1000;
    const uint64_t step = cloud.count / samples;
    double sum = 0.0;
    int cnt = 0;
    for (uint64_t i = step; i < cloud.count; i += step) {
        const double dx = cloud.xyz[3 * i + 0] - cloud.xyz[3 * (i - step) + 0];
        const double dy = cloud.xyz[3 * i + 1] - cloud.xyz[3 * (i - step) + 1];
        const double dz = cloud.xyz[3 * i + 2] - cloud.xyz[3 * (i - step) + 2];
        sum += dx * dx + dy * dy + dz * dz;
        ++cnt;
    }
    if (cnt == 0) return 1.0;
    const double meanSpacing = std::sqrt(sum / cnt);  // 点云按 mm（§11.4）
    if (meanSpacing <= 0) return 1.0;
    // 单位对齐：体素 cm → mm（×10）；归一因子 = 目标体素(mm) / 实测间距(mm)。
    // 偏差在 [0.5,2.0] 内视为同尺度不缩放，避免对正常工业件误缩放（AC-06 不静默出错）。
    const double targetMm = voxelSizeCm * 10.0;
    const double factor = targetMm / meanSpacing;
    return (factor > 0.5 && factor < 2.0) ? 1.0 : factor;
}

}  // namespace pcdv::algo
