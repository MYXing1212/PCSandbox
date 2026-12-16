#pragma once

/**
 * PointCloudIO.h — 点云读入（§1.3 分工）。
 *
 * 读：
 *   PLY（binary LE / ASCII）— 自研解析（任意 float 标量列 → ScalarField），
 *       不依赖 Open3D：Open3D 只认固定字段，AOI 数据常带自定义标量列。
 *   PCD（binary）— 自研解析（P0-F-03 覆盖，Open3D 未装也能读）。
 *   TXT/ASC/XYZ — 自研 ASCII 解析（空格/TAB/逗号分隔、注释/表头、RGB/强度列）。
 *   OBJ/STL — 自研（OBJ 取顶点与可选顶点色；STL 二进制/ASCII 三角顶点去重），不依赖 Open3D。
 *   LAS — Open3D 0.19（PCDV_HAVE_OPEN3D 时编译入；缺失则返回不支持错误）。
 *   E57（P1）— Open3D reader 可用性探测（T-06 验证项，本实现留探测接口）。
 * 写：io/PlyWriter.h、io/PcdWriter.h（自研，CloudCompare 兼容，P0-F-05）。
 *
 * 进度回调：ratio ∈ [0,1]，stage 形如 "read" / "parse"。
 */

#include "../common/PointCloud.h"

#include <functional>
#include <string>

namespace pcdv {

/** 支持的格式探测（按扩展名）。 */
enum class PointCloudFormat { Ply, Pcd, Txt, Asc, Xyz, Las, Laz, Obj, Stl, E57, Unknown };

PointCloudFormat detectFormat(const std::string& path);

using IoProgress = std::function<void(double ratio, const char* stage)>;

/** 读入点云。失败返回 false，err 带原因（进 Console WARN）。 */
bool readPointCloud(const std::string& path, PointCloud& out, std::string& err,
                    const IoProgress& progress = nullptr);

/** E57 可用性探测（P1-F-08：T-06 验证记录用）。 */
bool e57Supported();

}  // namespace pcdv
