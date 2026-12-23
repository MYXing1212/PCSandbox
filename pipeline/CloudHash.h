#pragma once

/**
 * CloudHash.h — 输入点云的确定性哈希（PRD v1.3 §7.4）。
 *
 * 规则：
 *   - points <= full_point_limit（manifest.hash.full_point_limit，默认 2,000,000）→ full：
 *     SHA-256 over 点数 + 全部点坐标（float32 原始字节，按 xyz 交错顺序）；
 *   - points >  limit 或显式 forceFull=false 且超限 → sampled：
 *     SHA-256 over 点数 + 包围盒 + 固定步长抽样坐标（步长 = ceil(n / 100000)）。
 *   - forceFull=true（CLI --full-hash 逃生门）：无论点数一律 full。
 * 规则固定、跨次确定；同一次输入重复计算得到相同 hash。
 */

#include "../common/PointCloud.h"

#include <QString>

namespace pcdv {

struct CloudHashResult {
    QString hash;   // 64 位十六进制 SHA-256；失败为空
    QString mode;   // full | sampled
    int points = 0;
};

CloudHashResult hashCloud(const PointCloud& cloud, int fullPointLimit, bool forceFull = false);

}  // namespace pcdv
