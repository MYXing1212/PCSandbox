/** MeshReader.cpp — OBJ 顶点 / STL 三角顶点去重读入（二进制 + ASCII 自动判别）。 */

#include "MeshReader.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace pcdv {
namespace {

inline uint32_t floatBits(float v) {
    uint32_t b = 0;
    std::memcpy(&b, &v, sizeof(b));
    // -0.0 与 +0.0 视为同一点
    if (b == 0x80000000u) b = 0;
    return b;
}

struct VertexKey {
    std::array<uint32_t, 3> bits;
    bool operator==(const VertexKey& o) const { return bits == o.bits; }
};

struct VertexKeyHash {
    size_t operator()(const VertexKey& k) const noexcept {
        uint64_t h = 1469598103934665603ull;
        for (uint32_t b : k.bits) {
            h ^= b;
            h *= 1099511628211ull;
        }
        return static_cast<size_t>(h);
    }
};

struct VertexSink {
    std::vector<float> xyz;
    std::unordered_map<VertexKey, uint32_t, VertexKeyHash> seen;

    void addDedup(float x, float y, float z) {
        const VertexKey key{{floatBits(x), floatBits(y), floatBits(z)}};
        if (seen.find(key) != seen.end()) return;
        seen.emplace(key, static_cast<uint32_t>(xyz.size() / 3));
        xyz.push_back(x);
        xyz.push_back(y);
        xyz.push_back(z);
    }
    void addRaw(float x, float y, float z) {
        xyz.push_back(x);
        xyz.push_back(y);
        xyz.push_back(z);
    }
    size_t count() const { return xyz.size() / 3; }
};

void copyToCloud(const VertexSink& sink, PointCloud& out) {
    const size_t n = sink.count();
    out.resize(n);
    if (n) std::memcpy(out.xyz().data(), sink.xyz.data(), n * 3 * sizeof(float));
}

}  // namespace

bool readObjFile(const std::string& path, PointCloud& out, std::string& err,
                 const IoProgress& progress) {
    std::ifstream f(path);
    if (!f) {
        err = "无法打开 OBJ 文件: " + path;
        return false;
    }
    if (progress) progress(0.0, "parse");

    VertexSink sink;
    std::vector<uint8_t> rgb;
    bool anyRgb = false;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        size_t i = 0;
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) ++i;
        if (i >= line.size() || line[i] != 'v') continue;
        // "v " / "v\t" 才是顶点行；"vn" / "vt" / "vp" 跳过
        if (i + 1 >= line.size() || (line[i + 1] != ' ' && line[i + 1] != '\t')) continue;
        std::istringstream ss(line.substr(i + 2));
        double x = 0, y = 0, z = 0;
        if (!(ss >> x >> y >> z)) continue;
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) continue;
        sink.addRaw(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
        double r = 0, g = 0, b = 0;
        if (ss >> r >> g >> b) {
            anyRgb = true;
            const auto toByte = [](double v) {
                if (v >= 0.0 && v <= 1.0) return static_cast<uint8_t>(std::lround(v * 255.0));
                return static_cast<uint8_t>(std::lround(std::max(0.0, std::min(255.0, v))));
            };
            rgb.push_back(toByte(r));
            rgb.push_back(toByte(g));
            rgb.push_back(toByte(b));
        } else {
            rgb.push_back(0);
            rgb.push_back(0);
            rgb.push_back(0);
        }
    }
    if (sink.count() == 0) {
        err = "OBJ 文件中没有顶点（v 行）: " + path;
        return false;
    }
    copyToCloud(sink, out);
    if (anyRgb && rgb.size() == sink.count() * 3) {
        out.ensureRgb();
        std::memcpy(out.rgb().data(), rgb.data(), rgb.size());
    }
    if (progress) progress(1.0, "parse");
    return true;
}

bool readStlFile(const std::string& path, PointCloud& out, std::string& err,
                 const IoProgress& progress) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "无法打开 STL 文件: " + path;
        return false;
    }
    f.seekg(0, std::ios::end);
    const std::streamoff size = f.tellg();
    f.seekg(0, std::ios::beg);
    if (size <= 0) {
        err = "STL 文件为空: " + path;
        return false;
    }

    // 二进制判定：84 字节头 + n * 50 字节（bool 仅为 1 字节，别用 sizeof(bool) 布局）。
    bool binary = false;
    uint32_t triCount = 0;
    if (size >= 84) {
        f.seekg(80, std::ios::beg);
        f.read(reinterpret_cast<char*>(&triCount), sizeof(triCount));
        if (static_cast<std::streamoff>(84) + static_cast<std::streamoff>(triCount) * 50 == size) {
            binary = true;
        }
    }
    f.clear();
    f.seekg(0, std::ios::beg);
    if (progress) progress(0.0, "parse");

    VertexSink sink;
    if (binary) {
        char header[84];
        f.read(header, 80);
        f.read(reinterpret_cast<char*>(&triCount), sizeof(triCount));
        std::vector<char> buf(static_cast<size_t>(triCount) * 50);
        if (triCount > 0) {
            f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
            if (static_cast<size_t>(f.gcount()) != buf.size()) {
                err = "STL 二进制数据不完整: " + path;
                return false;
            }
        }
        for (uint32_t t = 0; t < triCount; ++t) {
            const char* p = buf.data() + static_cast<size_t>(t) * 50 + 12;  // 跳过法线
            for (int v = 0; v < 3; ++v) {
                float xyz[3];
                std::memcpy(xyz, p + static_cast<size_t>(v) * 12, 12);
                if (std::isfinite(xyz[0]) && std::isfinite(xyz[1]) && std::isfinite(xyz[2]))
                    sink.addDedup(xyz[0], xyz[1], xyz[2]);
            }
            if (progress && (t & 0x3FFFu) == 0) {
                progress(0.9 * static_cast<double>(t + 1) / static_cast<double>(triCount), "parse");
            }
        }
    } else {
        f.close();
        std::ifstream text(path);
        std::string line;
        bool sawSolid = false;
        while (std::getline(text, line)) {
            size_t i = 0;
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) ++i;
            if (i + 7 <= line.size() && line.compare(i, 6, "solid ") == 0) sawSolid = true;
            if (i + 7 > line.size() || line.compare(i, 6, "vertex") != 0) continue;
            if (line[i + 6] != ' ' && line[i + 6] != '\t') continue;
            std::istringstream ss(line.substr(i + 7));
            double x = 0, y = 0, z = 0;
            if (!(ss >> x >> y >> z)) continue;
            if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) continue;
            sink.addDedup(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
        }
        if (!sawSolid && sink.count() == 0) {
            err = "无法识别的 STL 文件（既非有效二进制也非 ASCII）: " + path;
            return false;
        }
    }
    if (sink.count() == 0) {
        err = "STL 文件中没有顶点: " + path;
        return false;
    }
    copyToCloud(sink, out);
    if (progress) progress(1.0, "parse");
    return true;
}

}  // namespace pcdv
