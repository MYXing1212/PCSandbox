#pragma once

/**
 * AsciiReader.h — 通用 ASCII 点云（txt / asc / xyz）读入。
 *
 * 每行支持空格 / TAB / 逗号分隔，忽略 '#' 注释与纯文本表头；
 * 前 3 列作为 xyz，末 3 列在 0~255 时作为 RGB，第 4 列作为 intensity 标量场。
 */

#include "../PointCloudIO.h"

namespace pcdv {

bool readAsciiFile(const std::string& path, PointCloud& out, std::string& err,
                   const IoProgress& progress = nullptr);

}  // namespace pcdv
