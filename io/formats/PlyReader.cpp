/** PlyReader.cpp — PLY（binary LE / ascii）读入，自研解析支持任意 float 标量列。 */

#include "PlyReader.h"
#include "../PointCloudIO.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace pcdv {
namespace {

size_t plyTypeSize(const std::string& t) {
    if (t == "char" || t == "int8" || t == "uchar" || t == "uint8") return 1;
    if (t == "short" || t == "int16" || t == "ushort" || t == "uint16") return 2;
    if (t == "int" || t == "int32" || t == "uint" || t == "uint32" || t == "float" ||
        t == "float32")
        return 4;
    if (t == "double" || t == "float64") return 8;
    return 0;  // list / 未知类型由调用方拒绝
}

bool isFloatType(const std::string& t) {
    return t.find("float") != std::string::npos || t.find("double") != std::string::npos;
}

struct PlyProperty {
    std::string name;
    std::string type;
    size_t byteSize = 0;
    bool isFloat = true;
};

struct PlyElement {
    std::string name;
    size_t count = 0;
    std::vector<PlyProperty> props;
};

/** 属性在行内的字节偏移（binary 布局）。 */
inline size_t propOffset(const std::vector<PlyProperty>& props, int slot) {
    size_t off = 0;
    for (int i = 0; i < slot; ++i) off += props[size_t(i)].byteSize;
    return off;
}

/** binary 行内读一个数值属性（小端）。 */
inline double readPropNum(const char* src, const PlyProperty& p) {
    switch (p.byteSize) {
        case 1: return p.isFloat ? static_cast<double>(*src)
                                 : static_cast<double>(static_cast<uint8_t>(*src));
        case 2: {
            uint16_t u;
            std::memcpy(&u, src, 2);
            return static_cast<double>(u);  // 2 字节 float 罕见；uint16 兜底
        }
        case 4: {
            if (p.isFloat) {
                float v;
                std::memcpy(&v, src, 4);
                return static_cast<double>(v);
            }
            int32_t v;
            std::memcpy(&v, src, 4);
            return static_cast<double>(v);
        }
        case 8: {
            double v;
            std::memcpy(&v, src, 8);
            return v;
        }
        default: break;
    }
    return 0.0;
}

// ============================ PLY（binary LE / ascii） ============================

bool readPly(const std::string& path, PointCloud& out, std::string& err,
             const IoProgress& progress) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "无法打开文件: " + path;
        return false;
    }

    // ---------- 头解析 ----------
    std::string line;
    std::vector<PlyElement> elements;
    bool binary = false, ascii = false;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ls(line);
        std::string tok;
        ls >> tok;
        if (tok == "format") {
            std::string fmt;
            ls >> fmt;
            binary = (fmt == "binary_little_endian");
            ascii = (fmt == "ascii");
        } else if (tok == "element") {
            PlyElement el;
            ls >> el.name >> el.count;
            elements.push_back(std::move(el));
        } else if (tok == "property") {
            if (elements.empty()) continue;
            PlyProperty p;
            ls >> p.type >> p.name;
            if (p.type == "list") {
                err = "PLY 含 list 属性（mesh 面）：MVP 不支持读 mesh（P2-F-11）";
                return false;
            }
            p.byteSize = plyTypeSize(p.type);
            if (p.byteSize == 0) {
                err = "PLY 属性类型不支持: " + p.type + " " + p.name;
                return false;
            }
            p.isFloat = isFloatType(p.type);
            elements.back().props.push_back(std::move(p));
        } else if (tok == "end_header") {
            break;
        }
    }
    if (!binary && !ascii) {
        err = "仅支持 binary_little_endian / ascii PLY";
        return false;
    }

    const PlyElement* vertex = nullptr;
    for (const auto& el : elements)
        if (el.name == "vertex") vertex = &el;
    if (!vertex || vertex->count == 0 || vertex->props.empty()) {
        err = "PLY 缺 vertex 元素";
        return false;
    }

    // ---------- 属性槽映射 ----------
    const auto& props = vertex->props;
    auto findProp = [&](const char* n) -> int {
        for (size_t i = 0; i < props.size(); ++i)
            if (props[i].name == n) return int(i);
        return -1;
    };
    const int ax = findProp("x"), ay = findProp("y"), az = findProp("z");
    const int anx = findProp("nx"), any = findProp("ny"), anz = findProp("nz");
    const int ar = findProp("red"), ag = findProp("green"), ab = findProp("blue");
    if (ax < 0 || ay < 0 || az < 0) {
        err = "PLY vertex 缺 x/y/z";
        return false;
    }
    const bool hasN = (anx >= 0 && any >= 0 && anz >= 0);
    const bool hasC = (ar >= 0 && ag >= 0 && ab >= 0);

    std::vector<int> scalarSlots;
    std::vector<std::string> scalarNames;
    for (size_t i = 0; i < props.size(); ++i) {
        const auto& p = props[i];
        const std::string n = p.name;
        if (n == "x" || n == "y" || n == "z" || n == "nx" || n == "ny" || n == "nz" ||
            n == "red" || n == "green" || n == "blue")
            continue;
        if (p.isFloat) {  // 其余 float 列全部进标量场（CloudCompare 自定义列惯例）
            scalarSlots.push_back(int(i));
            scalarNames.push_back(n);
        }
    }

    const size_t n = vertex->count;
    out.resize(n);
    auto& xyz = out.xyz();
    if (hasN) out.ensureNormals();
    if (hasC) out.ensureRgb();
    auto& normals = out.normals();
    auto& rgb = out.rgb();
    std::vector<ScalarField*> fields;
    fields.reserve(scalarSlots.size());
    for (const auto& name : scalarNames)
        fields.push_back(out.field(out.appendScalarField(name, n)));  // field(int) 返回指针

    size_t rowBytes = 0;
    for (const auto& p : props) rowBytes += p.byteSize;
    std::vector<char> rowBuf(rowBytes);
    std::vector<double> asciiVals(props.size(), 0.0);

    for (size_t i = 0; i < n; ++i) {
        if (progress && (i & 0xFFFF) == 0)
            progress(static_cast<double>(i) / static_cast<double>(n), "parse");

        const char* src = rowBuf.data();
        if (binary) {
            f.read(rowBuf.data(), static_cast<std::streamsize>(rowBytes));
            if (!f) {
                err = "PLY 数据区读取中断（点 " + std::to_string(i) + "/" + std::to_string(n) + "）";
                return false;
            }
        } else {
            if (!std::getline(f, line)) {
                err = "PLY ascii 行读取中断";
                return false;
            }
            std::istringstream ls(line);
            for (size_t s = 0; s < props.size(); ++s) {
                if (!(ls >> asciiVals[s])) {
                    err = "PLY ascii 数值解析失败";
                    return false;
                }
            }
        }

        auto val = [&](int slot) -> double {
            return binary ? readPropNum(src + propOffset(props, slot), props[size_t(slot)])
                         : asciiVals[size_t(slot)];
        };

        xyz[3 * i + 0] = static_cast<float>(val(ax));
        xyz[3 * i + 1] = static_cast<float>(val(ay));
        xyz[3 * i + 2] = static_cast<float>(val(az));
        if (hasN) {
            normals[3 * i + 0] = static_cast<float>(val(anx));
            normals[3 * i + 1] = static_cast<float>(val(any));
            normals[3 * i + 2] = static_cast<float>(val(anz));
        }
        if (hasC) {
            rgb[3 * i + 0] = static_cast<uint8_t>(val(ar));
            rgb[3 * i + 1] = static_cast<uint8_t>(val(ag));
            rgb[3 * i + 2] = static_cast<uint8_t>(val(ab));
        }
        for (size_t s = 0; s < scalarSlots.size(); ++s)
            (*fields[s])[i] = static_cast<float>(val(scalarSlots[s]));
    }

    if (!fields.empty()) out.activeScalarIdx = 0;
    return true;
}

}  // namespace

bool readPlyFile(const std::string& path, PointCloud& out, std::string& err, const PlyProgress& progress) {
    return readPly(path, out, err, progress);
}

}  // namespace pcdv
