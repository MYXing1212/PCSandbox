/** MeshWriter.cpp — OBJ 顶点导出（扩展点，格式注册表预留）。 */

#include "MeshWriter.h"

#include <fstream>

namespace pcdv {

bool writeObj(const std::string& path, const PointCloud& cloud, std::string& err) {
    std::ofstream f(path);
    if (!f) { err = "无法创建文件: " + path; return false; }
    f << "# PCDV CloudSentry point cloud\n";
    const uint64_t n = cloud.count();
    for (uint64_t i = 0; i < n; ++i) {
        f << "v " << cloud.xyz()[3 * i] << ' ' << cloud.xyz()[3 * i + 1] << ' '
          << cloud.xyz()[3 * i + 2] << '\n';
    }
    if (!f.good()) { err = "OBJ 写入中断: " + path; return false; }
    return true;
}

}  // namespace pcdv
