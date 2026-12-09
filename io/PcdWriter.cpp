/** PcdWriter.cpp — PCD binary 导出（CloudCompare 可打开，P0-F-05）。 */

#include "PcdWriter.h"

#include <fstream>

namespace pcdv {

bool writePcd(const std::string& path, const PointCloud& cloud, std::string& err) {
    std::ofstream f(path, std::ios::binary);
    if (!f) { err = "无法创建文件: " + path; return false; }
    const uint64_t n = cloud.count();
    const bool hasN = cloud.hasNormals();
    const bool hasC = cloud.hasRgb();
    const auto& fields = cloud.fields();

    f << "# .PCD v0.7 - PCDV CloudSentry\n"
      << "VERSION 0.7\nFIELDS x y z";
    if (hasN) f << " normal_x normal_y normal_z";
    if (hasC) f << " rgb";
    for (const auto& sf : fields) f << " " << sf.name();
    f << "\nSIZE 4 4 4";
    if (hasN) f << " 4 4 4";
    if (hasC) f << " 4";
    for (size_t i = 0; i < fields.size(); ++i) f << " 4";
    f << "\nTYPE F F F";
    if (hasN) f << " F F F";
    if (hasC) f << " F";
    for (size_t i = 0; i < fields.size(); ++i) f << " F";
    f << "\nCOUNT 1";
    for (size_t i = 0; i < (hasN ? 3 : 0) + (hasC ? 1 : 0) + fields.size(); ++i) f << " 1";
    f << "\nWIDTH " << n << "\nHEIGHT 1\nVIEWPOINT 0 0 0 1 0 0 0\nPOINTS " << n
      << "\nDATA binary\n";

    for (uint64_t i = 0; i < n; ++i) {
        const float xyz[3] = {cloud.xyz()[3 * i], cloud.xyz()[3 * i + 1], cloud.xyz()[3 * i + 2]};
        f.write(reinterpret_cast<const char*>(xyz), sizeof(xyz));
        if (hasN) {
            const float nrm[3] = {cloud.normals()[3 * i], cloud.normals()[3 * i + 1], cloud.normals()[3 * i + 2]};
            f.write(reinterpret_cast<const char*>(nrm), sizeof(nrm));
        }
        if (hasC) {
            // PCL 打包：低 3 字节 B,G,R 的 float 位模式
            const uint32_t packed = (static_cast<uint32_t>(cloud.rgb()[3 * i + 2])) |
                                    (static_cast<uint32_t>(cloud.rgb()[3 * i + 1]) << 8) |
                                    (static_cast<uint32_t>(cloud.rgb()[3 * i + 0]) << 16);
            f.write(reinterpret_cast<const char*>(&packed), sizeof(packed));
        }
        for (const auto& sf : fields) {
            const float v = (i < sf.size()) ? sf[i] : 0.0f;
            f.write(reinterpret_cast<const char*>(&v), sizeof(v));
        }
    }
    if (!f.good()) { err = "PCD 写入中断: " + path; return false; }
    return true;
}

}  // namespace pcdv
