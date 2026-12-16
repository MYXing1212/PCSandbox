/**
 * PointCloudIO.cpp — 格式分发（§1.3 注册表扩展点）。
 * PLY/PCD 自研读（PlyReader/PcdReader，无 Open3D 依赖）；LAS/LAZ/E57 走 Open3D（可选）。
 * 单文件职责收窄为分发，解析实现见 PlyReader.cpp / PcdReader.cpp。
 */

#include "PointCloudIO.h"

#include "formats/PlyReader.h"
#include "formats/PcdReader.h"
#include "formats/AsciiReader.h"
#include "formats/MeshReader.h"

#include "../common/Log.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <memory>
#include <string>

#ifdef PCDV_HAVE_OPEN3D
#include <Open3D/Open3D.h>
#endif

namespace pcdv {

namespace fs = std::filesystem;

PointCloudFormat detectFormat(const std::string& path) {
    std::string ext = fs::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == ".ply") return PointCloudFormat::Ply;
    if (ext == ".pcd") return PointCloudFormat::Pcd;
    if (ext == ".txt") return PointCloudFormat::Txt;
    if (ext == ".asc") return PointCloudFormat::Asc;
    if (ext == ".xyz") return PointCloudFormat::Xyz;
    if (ext == ".las") return PointCloudFormat::Las;
    if (ext == ".laz") return PointCloudFormat::Laz;
    if (ext == ".obj") return PointCloudFormat::Obj;
    if (ext == ".stl") return PointCloudFormat::Stl;
    if (ext == ".e57") return PointCloudFormat::E57;
    return PointCloudFormat::Unknown;
}

bool e57Supported() {
#ifdef PCDV_HAVE_OPEN3D
    return true;  // 官方包启用 E57 reader；真实可用性以 readPointCloud 错误在 Console 明示
#else
    return false;
#endif
}

bool readPointCloud(const std::string& path, PointCloud& out, std::string& err,
                    const IoProgress& progress) {
    switch (detectFormat(path)) {
        case PointCloudFormat::Ply:
            return readPlyFile(path, out, err, progress);
        case PointCloudFormat::Pcd:
            return readPcdFile(path, out, err, progress);
        case PointCloudFormat::Txt:
        case PointCloudFormat::Asc:
        case PointCloudFormat::Xyz:
            return readAsciiFile(path, out, err, progress);
        case PointCloudFormat::Obj:
            return readObjFile(path, out, err, progress);
        case PointCloudFormat::Stl:
            return readStlFile(path, out, err, progress);
        default:
            break;
    }

#if defined(PCDV_HAVE_OPEN3D)
    if (detectFormat(path) == PointCloudFormat::Las ||
        detectFormat(path) == PointCloudFormat::Laz ||
        detectFormat(path) == PointCloudFormat::E57) {
        try {
            auto cloud = std::make_shared<open3d::geometry::PointCloud>();
            open3d::io::ReadPointCloudOption opt;
            if (!open3d::io::ReadPointCloud(path, *cloud, opt)) {
                err = "Open3D 读取失败: " + path;
                return false;
            }
            const size_t n = cloud->points_.size();
            out.resize(n);
            for (size_t i = 0; i < n; ++i) {
                out.xyz()[3 * i + 0] = static_cast<float>(cloud->points_[i](0));
                out.xyz()[3 * i + 1] = static_cast<float>(cloud->points_[i](1));
                out.xyz()[3 * i + 2] = static_cast<float>(cloud->points_[i](2));
            }
            if (cloud->HasNormals() && cloud->normals_.size() == n) {
                out.ensureNormals();
                for (size_t i = 0; i < n; ++i) {
                    out.normals()[3 * i + 0] = static_cast<float>(cloud->normals_[i](0));
                    out.normals()[3 * i + 1] = static_cast<float>(cloud->normals_[i](1));
                    out.normals()[3 * i + 2] = static_cast<float>(cloud->normals_[i](2));
                }
            }
            if (cloud->HasColors() && cloud->colors_.size() == n) {
                out.ensureRgb();
                for (size_t i = 0; i < n; ++i) {
                    out.rgb()[3 * i + 0] = static_cast<uint8_t>(cloud->colors_[i](0) * 255.0);
                    out.rgb()[3 * i + 1] = static_cast<uint8_t>(cloud->colors_[i](1) * 255.0);
                    out.rgb()[3 * i + 2] = static_cast<uint8_t>(cloud->colors_[i](2) * 255.0);
                }
            }
            return true;
        } catch (const std::exception& e) {
            err = std::string("Open3D 异常: ") + e.what();
            return false;
        }
    }
#endif

    {
        const PointCloudFormat fmt = detectFormat(path);
        if (fmt == PointCloudFormat::Las || fmt == PointCloudFormat::Laz ||
            fmt == PointCloudFormat::E57) {
            err = "LAS/LAZ/E57 需要 Open3D（当前构建未启用）: " + path;
        } else {
            err = "不支持的点云格式: " + path;
        }
    }
    return false;
}

}  // namespace pcdv
