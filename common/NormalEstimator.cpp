#include "NormalEstimator.h"

#include "Aabb.h"
#include "KdTree.h"

#include <Eigen/Core>
#include <Eigen/Eigenvalues>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace pcdv {
namespace {

/** 逐点 kNN-PCA 的点数上限：再往上单次拟合会明显卡住 UI。 */
constexpr uint64_t kPerPointLimit = 150000;
/** 每点取多少个邻居做局部平面拟合。 */
constexpr int kNeighbors = 12;
/** 体素回退路径里，每个体素最多留这么多个点参与 PCA。 */
constexpr int kMaxSamples = 64;

/** 3×3 协方差的最小特征向量 = 局部平面法线。点太少/退化时返回 false。 */
bool planeNormal(const std::vector<Eigen::Vector3f>& pts, const std::vector<int>& idx,
                 Eigen::Vector3f& out) {
    if (idx.size() < 3) return false;
    Eigen::Vector3f mean = Eigen::Vector3f::Zero();
    for (int i : idx) mean += pts[static_cast<size_t>(i)];
    mean /= static_cast<float>(idx.size());
    Eigen::Matrix3f cov = Eigen::Matrix3f::Zero();
    for (int i : idx) {
        const Eigen::Vector3f d = pts[static_cast<size_t>(i)] - mean;
        cov += d * d.transpose();
    }
    cov /= static_cast<float>(idx.size());
    Eigen::SelfAdjointEigenSolver<Eigen::Matrix3f> solver(cov);
    if (solver.info() != Eigen::Success) return false;
    Eigen::Vector3f n = solver.eigenvectors().col(0);  // 特征值升序，col(0) 最小
    const float len = n.norm();
    if (!(len > 1e-6f)) return false;
    out = n / len;
    return true;
}

/** 统一朝外：与"点 - 点云中心"同向，避免线段一半朝里一半朝外。 */
inline void orientOutward(Eigen::Vector3f& n, const Eigen::Vector3f& p,
                          const Eigen::Vector3f& center) {
    if (n.dot(p - center) < 0.0f) n = -n;
}

/** 稀疏点云上的逐点拟合（KD 树 kNN）。 */
std::vector<float> perPointNormals(const PointCloud& cloud, uint64_t n) {
    std::vector<Eigen::Vector3f> pts(static_cast<size_t>(n));
    const std::vector<float>& xyz = cloud.xyz();
    Aabb box;
    for (uint64_t i = 0; i < n; ++i) {
        pts[static_cast<size_t>(i)] = Eigen::Vector3f(xyz[3 * i], xyz[3 * i + 1], xyz[3 * i + 2]);
        box.extend(pts[static_cast<size_t>(i)]);
    }
    const Eigen::Vector3f center = box.center();

    KdTree tree;
    tree.build(&pts);

    std::vector<float> out(static_cast<size_t>(3 * n), 0.0f);
    std::vector<int> idx;
    idx.reserve(kNeighbors);
    for (uint64_t i = 0; i < n; ++i) {
        tree.knn(pts[static_cast<size_t>(i)], kNeighbors, idx);
        Eigen::Vector3f normal;
        if (!planeNormal(pts, idx, normal)) continue;
        orientOutward(normal, pts[static_cast<size_t>(i)], center);
        out[3 * i] = normal.x();
        out[3 * i + 1] = normal.y();
        out[3 * i + 2] = normal.z();
    }
    return out;
}

struct Cell {
    int count = 0;
    double sum[3] = {0.0, 0.0, 0.0};
    std::array<Eigen::Vector3f, kMaxSamples> samples{};
    int taken = 0;
    Eigen::Vector3f normal = Eigen::Vector3f::Zero();
    bool hasNormal = false;
};

inline uint64_t hashCell(int64_t x, int64_t y, int64_t z) {
    // 三个大质数混合，避免 (x,y,z) 线性相关时退化。
    const uint64_t hx = static_cast<uint64_t>(x) * 73856093ull;
    const uint64_t hy = static_cast<uint64_t>(y) * 19349663ull;
    const uint64_t hz = static_cast<uint64_t>(z) * 83492791ull;
    return hx ^ hy ^ hz;
}

/** 大点云的体素回退：单遍落格 + 每格 PCA。 */
std::vector<float> voxelNormals(const PointCloud& cloud, uint64_t n) {
    const std::vector<float>& xyz = cloud.xyz();
    Aabb box;
    for (uint64_t i = 0; i < n; ++i) {
        box.extend(Eigen::Vector3f(xyz[3 * i], xyz[3 * i + 1], xyz[3 * i + 2]));
    }
    if (!box.isValid()) return {};
    const float diag = box.diagonalLength();
    if (!(diag > 0.0f) || !std::isfinite(diag)) return {};

    // 体素边长必须跟"点密度"走，不能按包围盒等分：等分会让稀疏表面点云
    // 每格摊不到 1 个点，PCA 直接无从下手（实测 3000 点的立方体只剩 6 条法线）。
    // 取 2·diag/∛N：体积分布时约等于 2 倍平均间距，表面分布时更宽松。
    const double cbrtN = std::cbrt(static_cast<double>(std::max<uint64_t>(n, 1)));
    float cell = static_cast<float>(2.0 * diag / std::max(cbrtN, 1.0));
    cell = std::max(cell, diag / 512.0f);

    const Eigen::Vector3f lo = box.min();
    const Eigen::Vector3f center = box.center();
    auto cellIndex = [&](float v, float origin) -> int64_t {
        const float t = (v - origin) / cell;
        if (!(t > 0.0f)) return 0;  // 浮点误差导致的 -1 归到 0 号格
        return static_cast<int64_t>(t);
    };

    std::unordered_map<uint64_t, Cell> cells;
    cells.reserve(static_cast<size_t>(std::min<uint64_t>(n, 1u << 20)));

    // 第 1 遍：落格 + 累加质心
    for (uint64_t i = 0; i < n; ++i) {
        const float x = xyz[3 * i];
        const float y = xyz[3 * i + 1];
        const float z = xyz[3 * i + 2];
        Cell& c = cells[hashCell(cellIndex(x, lo.x()), cellIndex(y, lo.y()), cellIndex(z, lo.z()))];
        ++c.count;
        c.sum[0] += x;
        c.sum[1] += y;
        c.sum[2] += z;
        if (c.taken < kMaxSamples) {
            c.samples[static_cast<size_t>(c.taken)] = Eigen::Vector3f(x, y, z);
            ++c.taken;
        }
    }

    // 第 2 遍：逐格 PCA
    for (auto& kv : cells) {
        Cell& c = kv.second;
        if (c.count < 3 || c.taken < 3) continue;
        const Eigen::Vector3f mean(static_cast<float>(c.sum[0] / c.count),
                                   static_cast<float>(c.sum[1] / c.count),
                                   static_cast<float>(c.sum[2] / c.count));
        Eigen::Matrix3f cov = Eigen::Matrix3f::Zero();
        for (int s = 0; s < c.taken; ++s) {
            const Eigen::Vector3f d = c.samples[static_cast<size_t>(s)] - mean;
            cov += d * d.transpose();
        }
        cov /= static_cast<float>(c.taken);
        Eigen::SelfAdjointEigenSolver<Eigen::Matrix3f> solver(cov);
        if (solver.info() != Eigen::Success) continue;
        Eigen::Vector3f normal = solver.eigenvectors().col(0);
        const float len = normal.norm();
        if (!(len > 1e-6f)) continue;
        normal /= len;
        orientOutward(normal, mean, center);
        c.normal = normal;
        c.hasNormal = true;
    }

    // 第 3 遍：按格回填到每个点
    std::vector<float> out(static_cast<size_t>(3 * n), 0.0f);
    for (uint64_t i = 0; i < n; ++i) {
        const float x = xyz[3 * i];
        const float y = xyz[3 * i + 1];
        const float z = xyz[3 * i + 2];
        const auto it = cells.find(hashCell(cellIndex(x, lo.x()), cellIndex(y, lo.y()),
                                            cellIndex(z, lo.z())));
        if (it == cells.end() || !it->second.hasNormal) continue;
        out[3 * i] = it->second.normal.x();
        out[3 * i + 1] = it->second.normal.y();
        out[3 * i + 2] = it->second.normal.z();
    }
    return out;
}

}  // namespace

std::vector<float> estimateNormals(const PointCloud& cloud) {
    const uint64_t n = cloud.count();
    if (n < 3) return {};
    return n <= kPerPointLimit ? perPointNormals(cloud, n) : voxelNormals(cloud, n);
}

namespace {

/** 距离加权 PCA：邻域点按 exp(-d^2/(2σ^2)) 加权，σ 取邻域平均距离。 */
std::vector<float> perPointNormalsWeighted(const PointCloud& cloud, uint64_t n, int k) {
    std::vector<Eigen::Vector3f> pts(static_cast<size_t>(n));
    const std::vector<float>& xyz = cloud.xyz();
    Aabb box;
    for (uint64_t i = 0; i < n; ++i) {
        pts[static_cast<size_t>(i)] = Eigen::Vector3f(xyz[3 * i], xyz[3 * i + 1], xyz[3 * i + 2]);
        box.extend(pts[static_cast<size_t>(i)]);
    }
    const Eigen::Vector3f center = box.center();
    KdTree tree;
    tree.build(&pts);

    std::vector<float> out(static_cast<size_t>(3 * n), 0.0f);
    std::vector<int> idx;
    std::vector<float> d2;
    for (uint64_t i = 0; i < n; ++i) {
        tree.knn(pts[static_cast<size_t>(i)], k, idx, d2);
        if (idx.size() < 3) continue;
        double sigma2 = 0.0;
        for (float d : d2) sigma2 += d;
        sigma2 /= static_cast<double>(idx.size());
        if (!(sigma2 > 1e-12)) sigma2 = 1e-12;

        Eigen::Vector3f mean = Eigen::Vector3f::Zero();
        double wsum = 0.0;
        for (size_t j = 0; j < idx.size(); ++j) {
            const double w = std::exp(-0.5 * static_cast<double>(d2[j]) / sigma2);
            mean += static_cast<float>(w) * pts[static_cast<size_t>(idx[j])];
            wsum += w;
        }
        if (!(wsum > 1e-12)) continue;
        mean /= static_cast<float>(wsum);

        Eigen::Matrix3f cov = Eigen::Matrix3f::Zero();
        for (size_t j = 0; j < idx.size(); ++j) {
            const double w = std::exp(-0.5 * static_cast<double>(d2[j]) / sigma2);
            const Eigen::Vector3f d = pts[static_cast<size_t>(idx[j])] - mean;
            cov += static_cast<float>(w) * (d * d.transpose());
        }
        cov /= static_cast<float>(wsum);
        Eigen::SelfAdjointEigenSolver<Eigen::Matrix3f> solver(cov);
        if (solver.info() != Eigen::Success) continue;
        Eigen::Vector3f normal = solver.eigenvectors().col(0);
        const float len = normal.norm();
        if (!(len > 1e-6f)) continue;
        normal /= len;
        orientOutward(normal, pts[static_cast<size_t>(i)], center);
        out[3 * i] = normal.x();
        out[3 * i + 1] = normal.y();
        out[3 * i + 2] = normal.z();
    }
    return out;
}

}  // namespace

std::vector<float> estimateNormalsWeighted(const PointCloud& cloud, int kNeighbors) {
    const uint64_t n = cloud.count();
    if (n < 3) return {};
    if (n > kPerPointLimit) return voxelNormals(cloud, n);
    const int k = std::min(std::max(kNeighbors, 6), 64);
    return perPointNormalsWeighted(cloud, n, k);
}

}  // namespace pcdv
