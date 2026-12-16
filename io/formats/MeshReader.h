#pragma once

/**
 * MeshReader.h — 网格文件点云读入（OBJ / STL，P0-F-03 补齐）。
 *
 * 平台只处理点云，不保留三角面：OBJ 取全部 `v` 顶点（可选 r g b 顶点色）；
 * STL（二进制/ASCII 自动判别）取三角形顶点并按坐标位模式去重，避免每点重复 6 次。
 * 法线（vn / facet normal）不写入，算法侧按需自算。
 */

#include "../PointCloudIO.h"

namespace pcdv {

bool readObjFile(const std::string& path, PointCloud& out, std::string& err,
                 const IoProgress& progress = nullptr);

bool readStlFile(const std::string& path, PointCloud& out, std::string& err,
                 const IoProgress& progress = nullptr);

}  // namespace pcdv
