#pragma once

/**
 * PcdWriter.h — PCD 导出（binary，非压缩；CloudCompare 可打开）。
 */

#include "../common/PointCloud.h"

#include <string>

namespace pcdv {

bool writePcd(const std::string& path, const PointCloud& cloud, std::string& err);

}  // namespace pcdv
