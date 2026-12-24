/**
 * test_mesh_reader.cpp — OBJ / STL（ASCII + 二进制）读入单元测试。
 * 临时文件写到系统临时目录，测试结束自行清理。
 */

#include "io/PointCloudIO.h"
#include "io/formats/AsciiReader.h"
#include "io/formats/MeshReader.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

struct TempFile {
    fs::path path;
    TempFile(const std::string& name, const std::string& content) {
        path = fs::temp_directory_path() / name;
        std::ofstream f(path, std::ios::binary);
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
    ~TempFile() {
        std::error_code ec;
        fs::remove(path, ec);
    }
};

}  // namespace

TEST(MeshReader, Obj读取顶点与顶点色并忽略法线与面) {
    const std::string obj =
        "# unit test obj\n"
        "v 1.0 2.0 3.0\n"
        "v -1.5 0.5 2.5 1.0 0.0 0.5\n"
        "v 0 0 0\n"
        "vn 0 0 1\n"
        "vt 0.5 0.5\n"
        "f 1 2 3\n";
    TempFile file("pcdv_test_unit.obj", obj);
    pcdv::PointCloud cloud;
    std::string err;
    ASSERT_TRUE(pcdv::readObjFile(file.path.string(), cloud, err)) << err;
    ASSERT_EQ(cloud.count(), 3u);
    EXPECT_FLOAT_EQ(cloud.xyz()[0], 1.0f);
    EXPECT_FLOAT_EQ(cloud.xyz()[1], 2.0f);
    EXPECT_FLOAT_EQ(cloud.xyz()[2], 3.0f);
    EXPECT_FLOAT_EQ(cloud.xyz()[3], -1.5f);
    EXPECT_FLOAT_EQ(cloud.xyz()[5], 2.5f);
    ASSERT_TRUE(cloud.hasRgb());
    EXPECT_EQ(cloud.rgb()[3], 255);
    EXPECT_EQ(cloud.rgb()[4], 0);
    EXPECT_EQ(cloud.rgb()[5], 128);
}

TEST(MeshReader, Obj无顶点时报错) {
    TempFile file("pcdv_test_empty.obj", "# only comments\nf 1 2 3\n");
    pcdv::PointCloud cloud;
    std::string err;
    EXPECT_FALSE(pcdv::readObjFile(file.path.string(), cloud, err));
    EXPECT_FALSE(err.empty());
}

TEST(MeshReader, AsciiStl顶点去重) {
    const std::string stl =
        "solid test\n"
        "facet normal 0 0 1\n"
        "  outer loop\n"
        "    vertex 0 0 0\n"
        "    vertex 1 0 0\n"
        "    vertex 0 1 0\n"
        "  endloop\n"
        "endfacet\n"
        "facet normal 0 0 1\n"
        "  outer loop\n"
        "    vertex 1 0 0\n"
        "    vertex 1 1 0\n"
        "    vertex 0 1 0\n"
        "  endloop\n"
        "endfacet\n"
        "endsolid test\n";
    TempFile file("pcdv_test_ascii.stl", stl);
    pcdv::PointCloud cloud;
    std::string err;
    ASSERT_TRUE(pcdv::readStlFile(file.path.string(), cloud, err)) << err;
    // 6 个顶点引用 → 去重后 4 个
    EXPECT_EQ(cloud.count(), 4u);
}

TEST(MeshReader, BinaryStl顶点去重) {
    std::string data(80, '\0');
    const char* header = "pcdv binary stl test";
    std::memcpy(data.data(), header, std::strlen(header));
    const uint32_t triCount = 2;
    data.append(reinterpret_cast<const char*>(&triCount), sizeof(triCount));
    auto appendTri = [&data](const float tri[9]) {
        const float normal[3] = {0.0f, 0.0f, 1.0f};
        data.append(reinterpret_cast<const char*>(normal), 12);
        data.append(reinterpret_cast<const char*>(tri), 36);
        const uint16_t attr = 0;
        data.append(reinterpret_cast<const char*>(&attr), 2);
    };
    const float tri1[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    const float tri2[9] = {1, 0, 0, 1, 1, 0, 0, 1, 0};
    appendTri(tri1);
    appendTri(tri2);
    ASSERT_EQ(data.size(), 84u + 2u * 50u);

    TempFile file("pcdv_test_binary.stl", data);
    pcdv::PointCloud cloud;
    std::string err;
    ASSERT_TRUE(pcdv::readStlFile(file.path.string(), cloud, err)) << err;
    EXPECT_EQ(cloud.count(), 4u);
    EXPECT_FLOAT_EQ(cloud.xyz()[0], 0.0f);
    EXPECT_FLOAT_EQ(cloud.xyz()[3], 1.0f);
}

TEST(MeshReader, Ascii表头列映射与浮点归一化RGB) {
    // 表头指定列顺序（intensity 在 RGB 之前）+ 0..1 浮点 RGB + "//" 注释行。
    const std::string asc =
        "// exported by scanner\n"
        "x y z intensity r g b\n"
        "0 0 0 12.5 0.5 0.25 1.0\n"
        "1 0 0 80 255 0 128\n";
    TempFile file("pcdv_test_rgb_float.asc", asc);
    pcdv::PointCloud cloud;
    std::string err;
    ASSERT_TRUE(pcdv::readAsciiFile(file.path.string(), cloud, err)) << err;
    ASSERT_EQ(cloud.count(), 2u);
    ASSERT_TRUE(cloud.hasRgb());
    EXPECT_EQ(cloud.rgb()[0], 128);
    EXPECT_EQ(cloud.rgb()[1], 64);
    EXPECT_EQ(cloud.rgb()[2], 255);
    EXPECT_EQ(cloud.rgb()[3], 255);
    EXPECT_EQ(cloud.rgb()[4], 0);
    EXPECT_EQ(cloud.rgb()[5], 128);
    ASSERT_EQ(cloud.fields().size(), 1u);
    EXPECT_FLOAT_EQ(cloud.fields()[0][0], 12.5f);
    EXPECT_FLOAT_EQ(cloud.fields()[0][1], 80.0f);
}

TEST(MeshReader, Ascii无表头末三列ByteRGB) {
    const std::string asc = "0 0 0 10 20 30\n1 2 3 40 50 60\n";
    TempFile file("pcdv_test_rgb_byte.xyz", asc);
    pcdv::PointCloud cloud;
    std::string err;
    ASSERT_TRUE(pcdv::readAsciiFile(file.path.string(), cloud, err)) << err;
    ASSERT_EQ(cloud.count(), 2u);
    ASSERT_TRUE(cloud.hasRgb());
    EXPECT_EQ(cloud.rgb()[0], 10);
    EXPECT_EQ(cloud.rgb()[1], 20);
    EXPECT_EQ(cloud.rgb()[2], 30);
    EXPECT_EQ(cloud.rgb()[3], 40);
    EXPECT_EQ(cloud.rgb()[4], 50);
    EXPECT_EQ(cloud.rgb()[5], 60);
    EXPECT_TRUE(cloud.fields().empty());
    EXPECT_FLOAT_EQ(cloud.xyz()[3], 1.0f);
}

TEST(MeshReader, detectFormat与readPointCloud分发) {
    const std::string stl = "solid x\nfacet normal 0 0 1\nouter loop\n"
                            "vertex 0 0 1\nvertex 2 0 1\nvertex 0 3 1\n"
                            "endloop\nendfacet\nendsolid x\n";
    TempFile file("pcdv_test_dispatch.stl", stl);
    EXPECT_EQ(pcdv::detectFormat(file.path.string()), pcdv::PointCloudFormat::Stl);
    pcdv::PointCloud cloud;
    std::string err;
    ASSERT_TRUE(pcdv::readPointCloud(file.path.string(), cloud, err)) << err;
    EXPECT_EQ(cloud.count(), 3u);
    EXPECT_FLOAT_EQ(cloud.xyz()[8], 1.0f);
}
