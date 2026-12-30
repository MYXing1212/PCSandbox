/** AsciiReader.cpp — 通用 ASCII 点云（txt / asc / xyz）读入，自研解析。 */

#include "AsciiReader.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace pcdv {
namespace {

bool isCommentLine(const std::string& line) {
    size_t i = 0;
    while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) ++i;
    if (i >= line.size()) return false;
    if (line[i] == '#') return true;
    // PCL/CloudCompare 导出的 ASCII 也常用 "//" 当注释行。
    return line[i] == '/' && i + 1 < line.size() && line[i + 1] == '/';
}

/** 完整 token→float；带尾随文字或 NaN/Inf 的 token 视为非数值。 */
bool parseToken(const std::string& token, double& out) {
    if (token.empty()) return false;
    char* end = nullptr;
    const double v = std::strtod(token.c_str(), &end);
    if (end == token.c_str()) return false;
    while (*end != '\0' && std::isspace(static_cast<unsigned char>(*end))) ++end;
    if (*end != '\0' || !std::isfinite(v)) return false;
    out = v;
    return true;
}

uint8_t toByte(float v) {
    const float clamped = std::max(0.0f, std::min(255.0f, v));
    return static_cast<uint8_t>(std::lround(clamped));
}

/** 仅把常见列名行当表头；"BAD LINE" 之类仍计入坏行。 */
bool isHeaderToken(const std::string& token) {
    static const char* kNames[] = {"x", "y", "z", "r", "g", "b", "a", "nx", "ny", "nz",
                                   "red", "green", "blue", "rgb", "intensity", "label",
                                   "labels", "scalar", "value", "n"};
    std::string lower;
    lower.reserve(token.size());
    for (const char c : token)
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    for (const char* name : kNames)
        if (lower == name) return true;
    return false;
}

struct ColumnMap {
    int x = -1, y = -1, z = -1;
    int r = -1, g = -1, b = -1;
    int intensity = -1;
    bool xyz() const { return x >= 0 && y >= 0 && z >= 0; }
    bool rgb() const { return r >= 0 && g >= 0 && b >= 0; }
};

std::string lowerToken(const std::string& token) {
    std::string lower;
    lower.reserve(token.size());
    for (const char c : token)
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return lower;
}

/** 解析表头行（如 "x y z r g b" / "X,Y,Z,R,G,B"）→ 列名到列下标的映射。 */
ColumnMap parseHeaderColumns(const std::string& line) {
    ColumnMap cols;
    std::string normalized;
    normalized.reserve(line.size());
    for (const char c : line) normalized.push_back(c == ',' ? ' ' : c);
    std::istringstream ls(normalized);
    std::string token;
    int index = 0;
    while (ls >> token) {
        const std::string name = lowerToken(token);
        if (name == "x") cols.x = index;
        else if (name == "y") cols.y = index;
        else if (name == "z") cols.z = index;
        else if (name == "r" || name == "red") cols.r = index;
        else if (name == "g" || name == "green") cols.g = index;
        else if (name == "b" || name == "blue") cols.b = index;
        else if (name == "intensity" || name == "i" || name == "scalar") cols.intensity = index;
        ++index;
    }
    return cols;
}

struct ParsedRow {
    float xyz[3] = {0.0f, 0.0f, 0.0f};
    uint8_t rgb[3] = {0, 0, 0};
    float intensity = 0.0f;
    bool hasRgb = false;
    bool hasIntensity = false;
};

/**
 * 解析一行；false = 空行 / 表头 / 坏行（由调用方区分）。
 * columns 来自表头（可为空，走启发式）；rgbNormalized 为整文件的 0..1 浮点 RGB 标记
 * （首次见到带小数的 [0,1] 三元组后置位，供后续纯 0/1 的归一化行继续按 ×255 解释）。
 */
bool parseLine(const std::string& line, ParsedRow& row, bool& textHeader,
               const ColumnMap& columns, bool& rgbNormalized) {
    textHeader = false;
    if (line.empty()) return false;

    std::string normalized;
    normalized.reserve(line.size());
    for (const char c : line) normalized.push_back(c == ',' ? ' ' : c);

    std::istringstream ls(normalized);
    std::vector<float> values;
    bool sawHeaderToken = false;
    bool sawOtherText = false;
    std::string token;
    while (ls >> token) {
        if (!token.empty() && token[0] == '#') break;  // 行内注释
        if (token.size() >= 2 && token[0] == '/' && token[1] == '/') break;
        double v = 0.0;
        if (parseToken(token, v)) {
            values.push_back(static_cast<float>(v));
        } else if (isHeaderToken(token)) {
            sawHeaderToken = true;
        } else {
            sawOtherText = true;
        }
    }
    if (values.size() < 3) {
        textHeader = values.empty() && sawHeaderToken && !sawOtherText;
        return false;
    }

    const size_t n = values.size();
    if (columns.xyz() && static_cast<size_t>(columns.x) < n &&
        static_cast<size_t>(columns.y) < n && static_cast<size_t>(columns.z) < n) {
        row.xyz[0] = values[static_cast<size_t>(columns.x)];
        row.xyz[1] = values[static_cast<size_t>(columns.y)];
        row.xyz[2] = values[static_cast<size_t>(columns.z)];
    } else {
        row.xyz[0] = values[0];
        row.xyz[1] = values[1];
        row.xyz[2] = values[2];
    }

    const auto inByteRange = [](float v) { return v >= 0.0f && v <= 255.0f; };
    // RGB 取值：优先按表头列（支持任意列顺序，如 x y z r g b intensity）；
    // 无表头时沿用惯例——末尾 3 列是 RGB（6 列 = x y z r g b，7+ 列末 3 列）。
    int rIdx = -1, gIdx = -1, bIdx = -1;
    if (columns.rgb() && static_cast<size_t>(columns.r) < n &&
        static_cast<size_t>(columns.g) < n && static_cast<size_t>(columns.b) < n) {
        rIdx = columns.r;
        gIdx = columns.g;
        bIdx = columns.b;
    } else if (n >= 6 && inByteRange(values[n - 3]) && inByteRange(values[n - 2]) &&
               inByteRange(values[n - 1])) {
        rIdx = static_cast<int>(n - 3);
        gIdx = static_cast<int>(n - 2);
        bIdx = static_cast<int>(n - 1);
    }

    if (rIdx >= 0) {
        float raw[3] = {values[static_cast<size_t>(rIdx)],
                        values[static_cast<size_t>(gIdx)],
                        values[static_cast<size_t>(bIdx)]};
        const auto in01 = [](float v) { return v >= 0.0f && v <= 1.0f; };
        const bool all01 = in01(raw[0]) && in01(raw[1]) && in01(raw[2]);
        if (all01) {
            const auto fractional = [](float v) {
                return std::fabs(v - std::round(v)) > 1e-4f;
            };
            if (fractional(raw[0]) || fractional(raw[1]) || fractional(raw[2]))
                rgbNormalized = true;
        }
        const bool scale = all01 && rgbNormalized;
        row.hasRgb = true;
        row.rgb[0] = toByte(scale ? raw[0] * 255.0f : raw[0]);
        row.rgb[1] = toByte(scale ? raw[1] * 255.0f : raw[1]);
        row.rgb[2] = toByte(scale ? raw[2] * 255.0f : raw[2]);
    }

    if (columns.intensity >= 0 && static_cast<size_t>(columns.intensity) < n) {
        row.hasIntensity = true;
        row.intensity = values[static_cast<size_t>(columns.intensity)];
    }
    // 恰好 6 列时第 4 列是 Red；7+ 列时第 4 列作为强度，末尾 3 列为 RGB。
    if (columns.intensity < 0 && n >= 4 && !(row.hasRgb && n == 6)) {
        row.hasIntensity = true;
        row.intensity = values[3];
    }
    return true;
}

}  // namespace

bool readAsciiFile(const std::string& path, PointCloud& out, std::string& err,
                   const IoProgress& progress) {
    err.clear();
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "无法打开文件: " + path;
        return false;
    }

    std::streamoff fileSize = 0;
    f.seekg(0, std::ios::end);
    const std::streamoff endPos = f.tellg();
    if (endPos > 0) fileSize = endPos;
    f.seekg(0, std::ios::beg);

    std::vector<float> xyz;
    std::vector<uint8_t> rgb;
    std::vector<float> intensity;
    bool hasRgb = false;
    bool hasIntensity = false;
    ColumnMap columns;
    bool rgbNormalized = false;
    uint64_t lineCount = 0;
    uint64_t skipped = 0;
    uint64_t headers = 0;

    xyz.reserve(static_cast<size_t>(4096) * 3);
    std::string line;
    while (std::getline(f, line)) {
        ++lineCount;
        if (progress && (lineCount & 0x3FFu) == 0) {
            double ratio = 0.0;
            const std::streamoff pos = f.tellg();
            if (fileSize > 0 && pos >= 0) {
                ratio = std::min(1.0, static_cast<double>(pos) / static_cast<double>(fileSize));
            }
            progress(ratio, "parse");
        }
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (isCommentLine(line)) continue;

        ParsedRow row;
        bool textHeader = false;
        if (!parseLine(line, row, textHeader, columns, rgbNormalized)) {
            if (textHeader) {
                ++headers;
                // 表头里带 r/g/b 列名时启用列映射：支持任意列顺序，不再依赖"末 3 列"猜测。
                const ColumnMap parsed = parseHeaderColumns(line);
                if (parsed.rgb()) columns = parsed;
            } else if (!line.empty()) {
                ++skipped;
            }
            continue;
        }

        const size_t prev = xyz.size() / 3;
        if (row.hasRgb && !hasRgb) {
            rgb.assign(prev * 3, 0);
            hasRgb = true;
        }
        if (row.hasIntensity && !hasIntensity) {
            intensity.assign(prev, 0.0f);
            hasIntensity = true;
        }

        xyz.push_back(row.xyz[0]);
        xyz.push_back(row.xyz[1]);
        xyz.push_back(row.xyz[2]);
        if (hasRgb) {
            if (row.hasRgb) {
                rgb.push_back(row.rgb[0]);
                rgb.push_back(row.rgb[1]);
                rgb.push_back(row.rgb[2]);
            } else {
                rgb.push_back(0);
                rgb.push_back(0);
                rgb.push_back(0);
            }
        }
        if (hasIntensity) intensity.push_back(row.hasIntensity ? row.intensity : 0.0f);
    }

    if (xyz.empty()) {
        err = "ASCII 文件无有效点（需每行至少 3 个数值）: " + path;
        return false;
    }

    const size_t n = xyz.size() / 3;
    out.fields().clear();
    out.normals().clear();
    out.rgb().clear();
    out.labels().clear();
    out.activeScalarIdx = -1;
    out.resize(n);
    out.xyz() = std::move(xyz);
    if (hasRgb) {
        out.ensureRgb();
        out.rgb() = std::move(rgb);
    }
    if (hasIntensity) {
        ScalarField field("intensity", n);
        field.vector() = std::move(intensity);
        out.activeScalarIdx = out.appendScalarField(std::move(field));
    }

    if (skipped > 0) {
        err = "ASCII 解析跳过 " + std::to_string(skipped) + " 行无效数据（共 " +
              std::to_string(lineCount) + " 行，表头 " + std::to_string(headers) + " 行）";
    }
    if (progress) progress(1.0, "parse");
    return true;
}

}  // namespace pcdv
