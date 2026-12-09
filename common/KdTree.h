#pragma once

/**
 * KdTree.h — 静态 KD 树（中位数切分 + 扁平数组）。
 * 移植自 TubeInspectSimu PointCloud/KdTree.h（namespace pc → pcdv，算法实现不变）。
 *
 * 覆盖配准/去噪基线需要的三种查询：kNN、半径邻域、半径内最近点。
 * 结构：把索引数组按"当前维度中位数"递归划分，节点只存分割维、分割值与
 * 左右子树下标，点坐标仍留在原数组中（避免拷贝）。
 * 建树 O(n log n)，查询 O(log n)。
 */

#include <Eigen/Core>
#include <cstdint>
#include <vector>

namespace pcdv {

class KdTree {
public:
    KdTree() = default;

    /** 从点数组建树。内部只保存指针，调用方须保证 points 生命周期覆盖本对象。 */
    void build(const std::vector<Eigen::Vector3f>* points);

    bool empty() const { return m_n == 0; }
    int size() const { return m_n; }
    const std::vector<Eigen::Vector3f>& points() const { return *m_pts; }

    /**
     * k 近邻。结果按距离升序写入 idx / dist2（dist2 为平方距离）。
     * 返回实际找到的个数（点云点数不足 k 时可能小于 k）。
     */
    int knn(const Eigen::Vector3f& query, int k,
            std::vector<int>& idx, std::vector<float>& dist2) const;

    /** 只要索引的便捷版本（内部临时缓冲）。 */
    void knn(const Eigen::Vector3f& query, int k, std::vector<int>& idx) const;

    /**
     * 半径邻域：返回所有 dist <= radius 的点索引（顺序不保证）。
     * maxCount 用于给上限（例如 SPFH 计算只需要 100 个邻居）。
     */
    void radiusSearch(const Eigen::Vector3f& query, float radius, std::vector<int>& idx,
                      int maxCount = 0) const;

    /** 半径内**最近**的一点（局部平面拟合用）。找不到返回 -1。 */
    int nearestWithin(const Eigen::Vector3f& query, float radius) const;

    /** 全局最近点。空树返回 -1。 */
    int nearest(const Eigen::Vector3f& query) const;

    /** 全局最近点的平方距离。空树返回极大值。 */
    float nearestDistance2(const Eigen::Vector3f& query) const;

private:
    struct Node {
        int axis = 0;        ///< 分割维 0/1/2
        int left = -1;       ///< 左子树节点下标，-1 = 空
        int right = -1;      ///< 右子树节点下标，-1 = 空
        int pointIndex = -1; ///< 该节点代表的点（原始数组下标）
        float split = 0.0f;  ///< 分割值
    };

    int buildRecursive(int lo, int hi);

    void knnRecursive(int node, const Eigen::Vector3f& q, int k, int& found, std::vector<int>& idx,
                      std::vector<float>& dist2) const;

    void radiusRecursive(int node, const Eigen::Vector3f& q, float r2, std::vector<int>& idx,
                         int maxCount) const;

    void nearestRecursive(int node, const Eigen::Vector3f& q, int& best, float& bestD2) const;

    const std::vector<Eigen::Vector3f>* m_pts = nullptr;
    std::vector<Node> m_nodes;
    std::vector<int> m_indices;  ///< 划分后的点索引排列
    int m_n = 0;
    Eigen::Vector3f m_lo{0.0f, 0.0f, 0.0f};
    Eigen::Vector3f m_hi{0.0f, 0.0f, 0.0f};
};

}  // namespace pcdv
