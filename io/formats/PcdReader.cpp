/** PcdReader.cpp — PCD（binary / ascii）读入，自研解析。 */

#include "PcdReader.h"
#include "../PointCloudIO.h"

#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace pcdv {
namespace {

// ============================ PCD（binary / ascii） ============================

struct PcdField {
    std::string name;
    int size = 0;
    char type = 'F';  // F / I / U
};

inline size_t pcdOffset(const std::vector<PcdField>& fields, int slot) {
    size_t off = 0;
    for (int i = 0; i < slot; ++i) off += size_t(fields[size_t(i)].size);
    return off;
}

bool readPcd(const std::string& path, PointCloud& out, std::string& err,
             const IoProgress& progress) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "无法打开文件: " + path;
        return false;
    }

    std::vector<PcdField> fields;
    size_t points = 0;
    bool dataBinary = false, dataAscii = false;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ls(line);
        std::string tok;
        ls >> tok;
        if (tok == "FIELDS") {
            std::string n;
            while (ls >> n) fields.push_back(PcdField{n, 0, 'F'});
        } else if (tok == "SIZE") {
            for (size_t i = 0; i < fields.size(); ++i) ls >> fields[i].size;
        } else if (tok == "TYPE") {
            for (size_t i = 0; i < fields.size(); ++i) ls >> fields[i].type;
        } else if (tok == "POINTS") {
            ls >> points;
        } else if (tok == "DATA") {
            std::string m;
            ls >> m;
            dataBinary = (m == "binary");
            dataAscii = (m == "ascii");
            break;  // DATA 是头最后一行
        }
    }
    if (!dataBinary && !dataAscii) {
        err = "仅支持 PCD binary / ascii（binary_compressed P1 再做）";
        return false;
    }
    if (fields.empty() || points == 0) {
        err = "PCD 头缺 FIELDS/POINTS";
        return false;
    }

    auto findField = [&](const char* n) -> int {
        for (size_t i = 0; i < fields.size(); ++i)
            if (fields[i].name == n) return int(i);
        return -1;
    };
    const int fx = findField("x"), fy = findField("y"), fz = findField("z");
    if (fx < 0 || fy < 0 || fz < 0) {
        err = "PCD 缺 x/y/z";
        return false;
    }
    // x/y/z 恒 4 字节 F（PCL 惯例；其他布局拒绝）
    if (fields[size_t(fx)].size != 4 || fields[size_t(fy)].size != 4 || fields[size_t(fz)].size != 4) {
        err = "PCD x/y/z 必须为 4 字节 float";
        return false;
    }

    size_t rowBytes = 0;
    for (const auto& fd : fields) rowBytes += size_t(fd.size);

    out.resize(points);
    const bool hasN = findField("normal_x") >= 0;
    const bool hasC = findField("rgb") >= 0;
    if (hasN) out.ensureNormals();
    if (hasC) out.ensureRgb();
    const int fnx = findField("normal_x"), fny = findField("normal_y"), fnz = findField("normal_z");
    const int frgb = findField("rgb");

    std::vector<char> row(rowBytes);
    std::vector<double> asciiVals(fields.size(), 0.0);

    for (size_t i = 0; i < points; ++i) {
        if (progress && (i & 0xFFFF) == 0)
            progress(static_cast<double>(i) / static_cast<double>(points), "parse");
        const char* src = row.data();
        if (dataBinary) {
            f.read(row.data(), static_cast<std::streamsize>(rowBytes));
            if (!f) {
                err = "PCD 数据区读取中断";
                return false;
            }
        } else {
            if (!std::getline(f, line)) {
                err = "PCD ascii 行读取中断";
                return false;
            }
            std::istringstream ls(line);
            for (size_t s = 0; s < fields.size(); ++s)
                if (!(ls >> asciiVals[s])) {
                    err = "PCD ascii 解析失败";
                    return false;
                }
        }
        auto readF32 = [&](int slot) -> float {
            if (dataBinary) {
                float v = 0.0f;
                std::memcpy(&v, src + pcdOffset(fields, slot), 4);
                return v;
            }
            return static_cast<float>(asciiVals[size_t(slot)]);
        };
        out.xyz()[3 * i + 0] = readF32(fx);
        out.xyz()[3 * i + 1] = readF32(fy);
        out.xyz()[3 * i + 2] = readF32(fz);
        if (hasN) {
            out.normals()[3 * i + 0] = readF32(fnx);
            out.normals()[3 * i + 1] = readF32(fny);
            out.normals()[3 * i + 2] = readF32(fnz);
        }
        if (hasC) {
            // rgb 打包 float（PCL 惯例：低 3 字节 B,G,R）
            const float packed = readF32(frgb);
            uint32_t u = 0;
            std::memcpy(&u, &packed, 4);
            out.rgb()[3 * i + 0] = static_cast<uint8_t>(u >> 16);
            out.rgb()[3 * i + 1] = static_cast<uint8_t>(u >> 8);
            out.rgb()[3 * i + 2] = static_cast<uint8_t>(u);
        }
    }
    return true;
}

}  // namespace

bool readPcdFile(const std::string& path, PointCloud& out, std::string& err, const PcdProgress& progress) {
    return readPcd(path, out, err, progress);
}

}  // namespace pcdv
