#pragma once

/**
 * PlyWriter.h — 自研二进制 PLY 导出（§1.3，P0-F-05 验收：CloudCompare 可打开）。
 *
 * 支持写出：xyz（必）+ normals/rgb（有则写）+ 任意 ScalarField（float 字段）
 * + labels（uchar 字段，名为 pcdv_labels）。
 * 格式：binary_little_endian 1.0（CloudCompare/其它工业软件兼容性最好）。
 */

#include "../common/PointCloud.h"

#include <string>

namespace pcdv {

bool writePly(const std::string& path, const PointCloud& cloud, std::string& err);

}  // namespace pcdv
