/**
 * test_normal_estimator.cpp — 渲染法线拟合的正确性回归。
 *
 * 法线线段是可视化辅助，但拟合错了会让人误判曲面朝向（AOI 场景里很危险）。
 * 这里用解析已知法线的合成点云做断言，避免"看起来有线就算过"。
 */

#include "../common/NormalEstimator.h"
#include "../common/PointCloud.h"

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

namespace {

/** 在 z = 0 平面上撒一张 N×N 的格点，理论法线恒为 (0,0,±1)。 */
pcdv::PointCloud makePlane(int n) {
    pcdv::PointCloud cloud;
    cloud.resize(static_cast<uint64_t>(n) * static_cast<uint64_t>(n));
    auto& xyz = cloud.xyz();
    uint64_t k = 0;
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            xyz[3 * k + 0] = static_cast<float>(i) * 0.5f;
            xyz[3 * k + 1] = static_cast<float>(j) * 0.5f;
            xyz[3 * k + 2] = 0.0f;
            ++k;
        }
    }
    return cloud;
}

/** 单位立方体表面采样（每面 n×n），用于验证朝外定向。 */
pcdv::PointCloud makeCube(int n) {
    pcdv::PointCloud cloud;
    const uint64_t perFace = static_cast<uint64_t>(n) * static_cast<uint64_t>(n);
    cloud.resize(perFace * 6);
    auto& xyz = cloud.xyz();
    uint64_t k = 0;
    const float step = 2.0f / static_cast<float>(n - 1);
    for (int face = 0; face < 6; ++face) {
        for (int i = 0; i < n; ++i) {
            for (int j = 0; j < n; ++j) {
                float a = -1.0f + step * static_cast<float>(i);
                float b = -1.0f + step * static_cast<float>(j);
                float x = 0.0f, y = 0.0f, z = 0.0f;
                switch (face) {
                    case 0: x = a; y = b; z = -1.0f; break;
                    case 1: x = a; y = b; z = 1.0f; break;
                    case 2: x = a; y = -1.0f; z = b; break;
                    case 3: x = a; y = 1.0f; z = b; break;
                    case 4: x = -1.0f; y = a; z = b; break;
                    default: x = 1.0f; y = a; z = b; break;
                }
                xyz[3 * k + 0] = x;
                xyz[3 * k + 1] = y;
                xyz[3 * k + 2] = z;
                ++k;
            }
        }
    }
    return cloud;
}

}  // namespace

TEST(NormalEstimator, 平面点云法线应垂直于平面) {
    const pcdv::PointCloud cloud = makePlane(40);  // 1600 点，走逐点 kNN 路径
    const std::vector<float> n = pcdv::estimateNormals(cloud);
    ASSERT_EQ(n.size(), cloud.count() * 3u);

    int valid = 0;
    double minAbsZ = 1.0;
    for (uint64_t i = 0; i < cloud.count(); ++i) {
        const float x = n[3 * i], y = n[3 * i + 1], z = n[3 * i + 2];
        const float len = std::sqrt(x * x + y * y + z * z);
        if (len < 0.5f) continue;  // 拟合不出的点写 0
        ++valid;
        minAbsZ = std::min(minAbsZ, static_cast<double>(std::fabs(z)));
        EXPECT_LT(std::fabs(len - 1.0f), 1e-3f) << "法线必须是单位向量";
    }
    // 边缘点邻居不足可能被跳过，绝大多数点必须有法线
    EXPECT_GT(valid, static_cast<int>(cloud.count() * 9 / 10));
    EXPECT_GT(minAbsZ, 0.99) << "平面法线必须与 Z 轴平行";
}

TEST(NormalEstimator, 立方体法线应朝外) {
    const pcdv::PointCloud cloud = makeCube(30);  // 5400 点
    const std::vector<float> n = pcdv::estimateNormals(cloud);
    ASSERT_EQ(n.size(), cloud.count() * 3u);

    int valid = 0;
    int outward = 0;
    for (uint64_t i = 0; i < cloud.count(); ++i) {
        const float* p = &cloud.xyz()[3 * i];
        const float* v = &n[3 * i];
        const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (len < 0.5f) continue;
        ++valid;
        // 立方体表面点的外法线必然与"点坐标"同向（中心在原点）
        const float dot = p[0] * v[0] + p[1] * v[1] + p[2] * v[2];
        if (dot > 0.0f) ++outward;
    }
    EXPECT_GT(valid, static_cast<int>(cloud.count() * 9 / 10));
    // 棱/角上的点邻域跨面，法线会偏，留 10% 容差
    EXPECT_GT(outward, static_cast<int>(valid * 9 / 10)) << "法线应统一朝外，不能一半朝里";
}

TEST(NormalEstimator, 点数不足时返回空) {
    pcdv::PointCloud cloud;
    cloud.resize(2);
    EXPECT_TRUE(pcdv::estimateNormals(cloud).empty());
}

TEST(NormalEstimator, 加权法向平面应垂直于平面) {
    const pcdv::PointCloud cloud = makePlane(40);  // 1600 点，逐点加权 PCA 路径
    const std::vector<float> n = pcdv::estimateNormalsWeighted(cloud, 16);
    ASSERT_EQ(n.size(), cloud.count() * 3u);

    int valid = 0;
    double minAbsZ = 1.0;
    for (uint64_t i = 0; i < cloud.count(); ++i) {
        const float x = n[3 * i], y = n[3 * i + 1], z = n[3 * i + 2];
        const float len = std::sqrt(x * x + y * y + z * z);
        if (len < 0.5f) continue;
        ++valid;
        minAbsZ = std::min(minAbsZ, static_cast<double>(std::fabs(z)));
        EXPECT_LT(std::fabs(len - 1.0f), 1e-3f) << "法线必须是单位向量";
    }
    EXPECT_EQ(valid, static_cast<int>(cloud.count()));
    EXPECT_GT(minAbsZ, 0.99) << "平面法线必须与 Z 轴平行";
}

TEST(NormalEstimator, 加权法向立方体应朝外) {
    const pcdv::PointCloud cloud = makeCube(30);
    const std::vector<float> n = pcdv::estimateNormalsWeighted(cloud, 16);
    ASSERT_EQ(n.size(), cloud.count() * 3u);

    int valid = 0;
    int outward = 0;
    for (uint64_t i = 0; i < cloud.count(); ++i) {
        const float* p = &cloud.xyz()[3 * i];
        const float* v = &n[3 * i];
        const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (len < 0.5f) continue;
        ++valid;
        const float dot = p[0] * v[0] + p[1] * v[1] + p[2] * v[2];
        if (dot > 0.0f) ++outward;
    }
    EXPECT_EQ(valid, static_cast<int>(cloud.count()));
    EXPECT_GT(outward, static_cast<int>(valid * 9 / 10)) << "法线应统一朝外";
}
