/**
 * test_depth_image.cpp — 深度图读入（16bit/8bit PNG + sidecar 标定）。
 *
 * 不依赖 OpenCV 头文件：测试自写最小 PNG（无压缩 stored zlib 块）；
 * 若当前构建未启用 OpenCV，则跳过解码断言。
 */

#include "io/DepthImageIO.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

uint32_t crc32(const std::string& data) {
    uint32_t crc = 0xFFFFFFFFu;
    for (unsigned char c : data) {
        crc ^= c;
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (~(crc & 1u) + 1u));
    }
    return crc ^ 0xFFFFFFFFu;
}

void appendU32(std::string& out, uint32_t v) {
    out.push_back(static_cast<char>((v >> 24) & 0xFF));
    out.push_back(static_cast<char>((v >> 16) & 0xFF));
    out.push_back(static_cast<char>((v >> 8) & 0xFF));
    out.push_back(static_cast<char>(v & 0xFF));
}

void appendChunk(std::string& png, const char* type, const std::string& payload) {
    appendU32(png, static_cast<uint32_t>(payload.size()));
    const std::string typed = std::string(type, 4) + payload;
    png.append(typed);
    appendU32(png, crc32(typed));
}

uint32_t adler32(const std::string& data) {
    uint32_t a = 1, b = 0;
    for (unsigned char c : data) {
        a = (a + c) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

/** 生成灰度 PNG（bitDepth = 16 或 8，stored zlib 块）。 */
std::string makeGrayPng(uint32_t w, uint32_t h, int bitDepth, const std::vector<uint16_t>& px) {
    std::string raw;
    raw.reserve(static_cast<size_t>(h) * (1 + w * (bitDepth / 8)));
    for (uint32_t y = 0; y < h; ++y) {
        raw.push_back('\0');  // filter = None
        for (uint32_t x = 0; x < w; ++x) {
            const uint16_t v = px[static_cast<size_t>(y) * w + x];
            if (bitDepth == 16) {
                raw.push_back(static_cast<char>((v >> 8) & 0xFF));
                raw.push_back(static_cast<char>(v & 0xFF));
            } else {
                raw.push_back(static_cast<char>(v & 0xFF));
            }
        }
    }
    std::string zlib;
    zlib.push_back(static_cast<char>(0x78));
    zlib.push_back(static_cast<char>(0x01));
    size_t pos = 0;
    do {
        const size_t n = std::min<size_t>(65535, raw.size() - pos);
        const bool finalBlock = (pos + n >= raw.size());
        zlib.push_back(static_cast<char>(finalBlock ? 0x01 : 0x00));
        const uint16_t len = static_cast<uint16_t>(n);
        const uint16_t nlen = static_cast<uint16_t>(~len);
        zlib.push_back(static_cast<char>(len & 0xFF));
        zlib.push_back(static_cast<char>((len >> 8) & 0xFF));
        zlib.push_back(static_cast<char>(nlen & 0xFF));
        zlib.push_back(static_cast<char>((nlen >> 8) & 0xFF));
        zlib.append(raw, pos, n);
        pos += n;
    } while (pos < raw.size());
    appendU32(zlib, adler32(raw));

    std::string png("\x89PNG\r\n\x1a\n", 8);
    std::string ihdr;
    appendU32(ihdr, w);
    appendU32(ihdr, h);
    ihdr.push_back(static_cast<char>(bitDepth));
    ihdr.push_back(0);  // grayscale
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    appendChunk(png, "IHDR", ihdr);
    appendChunk(png, "IDAT", zlib);
    appendChunk(png, "IEND", std::string());
    return png;
}

struct TempFiles {
    fs::path png;
    fs::path sidecar;
    ~TempFiles() {
        std::error_code ec;
        fs::remove(png, ec);
        fs::remove(sidecar, ec);
    }
};

}  // namespace

TEST(DepthImage, 读取16bitPNG与尺寸像素) {
    if (!pcdv::depthImageSupported()) GTEST_SKIP() << "当前构建未启用 OpenCV";
    const std::vector<uint16_t> px{0, 1000, 2000, 3000, 4000, 5000};
    TempFiles tf{fs::temp_directory_path() / "pcdv_test_depth16.png", {}};
    tf.sidecar = fs::temp_directory_path() / "pcdv_test_depth16.json";
    {
        std::ofstream f(tf.png, std::ios::binary);
        const std::string data = makeGrayPng(3, 2, 16, px);
        f.write(data.data(), static_cast<std::streamsize>(data.size()));
    }
    pcdv::DepthImage img;
    std::string err;
    ASSERT_TRUE(pcdv::readDepthImage(tf.png.string(), img, err)) << err;
    EXPECT_EQ(img.width(), 3u);
    EXPECT_EQ(img.height(), 2u);
    EXPECT_EQ(img.bitDepth(), 16);
    EXPECT_FALSE(img.calibrated());
    ASSERT_EQ(img.pixels().size(), 6u);
    for (size_t i = 0; i < px.size(); ++i) EXPECT_EQ(img.pixels()[i], px[i]);
    EXPECT_EQ(img.rawRange().first, 0);
    EXPECT_EQ(img.rawRange().second, 5000);
    EXPECT_EQ(img.sourcePath(), tf.png.string());
}

TEST(DepthImage, Sidecar标定与物理深度) {
    if (!pcdv::depthImageSupported()) GTEST_SKIP() << "当前构建未启用 OpenCV";
    const std::vector<uint16_t> px{100, 200};
    TempFiles tf{fs::temp_directory_path() / "pcdv_test_depth_cal.png", {}};
    tf.sidecar = fs::temp_directory_path() / "pcdv_test_depth_cal.json";
    {
        std::ofstream f(tf.png, std::ios::binary);
        const std::string data = makeGrayPng(2, 1, 16, px);
        f.write(data.data(), static_cast<std::streamsize>(data.size()));
    }
    {
        std::ofstream j(tf.sidecar);
        j << "{\"scale\":0.5,\"offset\":-3.0}";
    }
    pcdv::DepthImage img;
    std::string err;
    ASSERT_TRUE(pcdv::readDepthImage(tf.png.string(), img, err)) << err;
    EXPECT_TRUE(img.calibrated());
    EXPECT_FLOAT_EQ(img.scale(), 0.5f);
    EXPECT_FLOAT_EQ(img.offset(), -3.0f);
    EXPECT_FLOAT_EQ(img.depthMm(100), 47.0f);
}

TEST(DepthImage, 读取8bitPNG按位深扩展到16bit值域) {
    if (!pcdv::depthImageSupported()) GTEST_SKIP() << "当前构建未启用 OpenCV";
    const std::vector<uint16_t> px{0, 128, 255};
    TempFiles tf{fs::temp_directory_path() / "pcdv_test_depth8.png", {}};
    tf.sidecar = fs::temp_directory_path() / "pcdv_test_depth8.json";
    {
        std::ofstream f(tf.png, std::ios::binary);
        const std::string data = makeGrayPng(3, 1, 8, px);
        f.write(data.data(), static_cast<std::streamsize>(data.size()));
    }
    pcdv::DepthImage img;
    std::string err;
    ASSERT_TRUE(pcdv::readDepthImage(tf.png.string(), img, err)) << err;
    EXPECT_EQ(img.bitDepth(), 8);
    ASSERT_EQ(img.pixels().size(), 3u);
    EXPECT_EQ(img.pixels()[0], 0);
    EXPECT_EQ(img.pixels()[1], static_cast<uint16_t>(128 * 257));
    EXPECT_EQ(img.pixels()[2], 65535);
}

TEST(DepthImage, 缺失文件返回错误) {
    pcdv::DepthImage img;
    std::string err;
    EXPECT_FALSE(pcdv::readDepthImage((fs::temp_directory_path() / "pcdv_not_exists_12345.png").string(), img, err));
    EXPECT_FALSE(err.empty());
}
