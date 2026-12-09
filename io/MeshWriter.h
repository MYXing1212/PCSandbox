#pragma once

/**
 * MeshWriter.h — OBJ/STL 点云导出扩展点（格式注册表 §1.3.1）。
 * OBJ：仅写 vertex（v x y z），CloudCompare 可作为点云打开；
 * STL：ASCII 格式写三角面片占位不可用（点云无面），故 STL 只写顶点集供检视。
 * 真正的 mesh 导出（含三角面）属 P2，此处保留扩展点。
 */

#include "../common/PointCloud.h"

#include <string>

namespace pcdv {

bool writeObj(const std::string& path, const PointCloud& cloud, std::string& err);

}  // namespace pcdv
