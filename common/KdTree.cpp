#include "KdTree.h"

#include <algorithm>
#include <limits>

namespace pcdv {

namespace {

inline float sqDist(const Eigen::Vector3f& a, const Eigen::Vector3f& b) {
    const Eigen::Vector3f d = a - b;
    return d.dot(d);
}

}  // namespace

void KdTree::build(const std::vector<Eigen::Vector3f>* points) {
    m_pts = points;
    m_nodes.clear();
    m_indices.clear();
    m_n = points ? static_cast<int>(points->size()) : 0;
    if (m_n == 0) return;

    m_indices.resize(static_cast<size_t>(m_n));
    for (int i = 0; i < m_n; ++i) m_indices[static_cast<size_t>(i)] = i;

    m_lo = (*points)[0];
    m_hi = (*points)[0];
    for (int i = 1; i < m_n; ++i) {
        m_lo = m_lo.cwiseMin((*points)[static_cast<size_t>(i)]);
        m_hi = m_hi.cwiseMax((*points)[static_cast<size_t>(i)]);
    }

    m_nodes.reserve(static_cast<size_t>(m_n));
    buildRecursive(0, m_n);
}

int KdTree::buildRecursive(int lo, int hi) {
    if (lo >= hi) return -1;

    /* 按包围盒最长轴切分。用最长轴而不是轮换维，是为了避免点云在某一维
       退化成一条线时（例如单层扫描的薄壳）树严重不平衡。 */
    const int axis = [&] {
        int best = 0;
        float bestLen = -1.0f;
        for (int d = 0; d < 3; ++d) {
            float mn = (*m_pts)[static_cast<size_t>(m_indices[static_cast<size_t>(lo)])][d];
            float mx = mn;
            for (int i = lo + 1; i < hi; ++i) {
                const float v = (*m_pts)[static_cast<size_t>(m_indices[static_cast<size_t>(i)])][d];
                mn = std::min(mn, v);
                mx = std::max(mx, v);
            }
            if (mx - mn > bestLen) {
                bestLen = mx - mn;
                best = d;
            }
        }
        return best;
    }();

    const int mid = lo + (hi - lo) / 2;
    std::nth_element(m_indices.begin() + lo, m_indices.begin() + mid, m_indices.begin() + hi,
                     [this, axis](int a, int b) {
                         return (*m_pts)[static_cast<size_t>(a)][axis] < (*m_pts)[static_cast<size_t>(b)][axis];
                     });

    const int nodeIdx = static_cast<int>(m_nodes.size());
    m_nodes.push_back(Node{});
    m_nodes[static_cast<size_t>(nodeIdx)].axis = axis;
    m_nodes[static_cast<size_t>(nodeIdx)].pointIndex = m_indices[static_cast<size_t>(mid)];
    m_nodes[static_cast<size_t>(nodeIdx)].split = (*m_pts)[static_cast<size_t>(m_indices[static_cast<size_t>(mid)])][axis];

    const int left = buildRecursive(lo, mid);
    const int right = buildRecursive(mid + 1, hi);
    m_nodes[static_cast<size_t>(nodeIdx)].left = left;
    m_nodes[static_cast<size_t>(nodeIdx)].right = right;
    return nodeIdx;
}

void KdTree::knnRecursive(int node, const Eigen::Vector3f& q, int k, int& found,
                          std::vector<int>& idx, std::vector<float>& dist2) const {
    if (node < 0) return;
    const Node& nd = m_nodes[static_cast<size_t>(node)];
    const int pi = nd.pointIndex;
    const float d2 = sqDist(q, (*m_pts)[static_cast<size_t>(pi)]);

    if (found < k) {
        /* 插入到有序位置（k 通常 <= 30，插入排序比堆更省事也更快） */
        int pos = found;
        while (pos > 0 && dist2[static_cast<size_t>(pos - 1)] > d2) {
            dist2[static_cast<size_t>(pos)] = dist2[static_cast<size_t>(pos - 1)];
            idx[static_cast<size_t>(pos)] = idx[static_cast<size_t>(pos - 1)];
            --pos;
        }
        dist2[static_cast<size_t>(pos)] = d2;
        idx[static_cast<size_t>(pos)] = pi;
        ++found;
    } else if (k > 0 && d2 < dist2[static_cast<size_t>(k - 1)]) {
        int pos = k - 1;
        while (pos > 0 && dist2[static_cast<size_t>(pos - 1)] > d2) {
            dist2[static_cast<size_t>(pos)] = dist2[static_cast<size_t>(pos - 1)];
            idx[static_cast<size_t>(pos)] = idx[static_cast<size_t>(pos - 1)];
            --pos;
        }
        dist2[static_cast<size_t>(pos)] = d2;
        idx[static_cast<size_t>(pos)] = pi;
    }

    const float diff = q[nd.axis] - nd.split;
    const int nearChild = diff < 0.0f ? nd.left : nd.right;
    const int farChild = diff < 0.0f ? nd.right : nd.left;

    knnRecursive(nearChild, q, k, found, idx, dist2);

    /* 只有"球面跨过分割平面"时另一侧才可能有更近的点 */
    const float worst = (found < k) ? std::numeric_limits<float>::max()
                                    : dist2[static_cast<size_t>(k - 1)];
    if (k <= 0 || diff * diff < worst) {
        knnRecursive(farChild, q, k, found, idx, dist2);
    }
}

int KdTree::knn(const Eigen::Vector3f& query, int k, std::vector<int>& idx,
                std::vector<float>& dist2) const {
    idx.clear();
    dist2.clear();
    if (m_n == 0 || k <= 0) return 0;
    k = std::min(k, m_n);
    idx.assign(static_cast<size_t>(k), -1);
    dist2.assign(static_cast<size_t>(k), std::numeric_limits<float>::max());
    int found = 0;
    knnRecursive(0, query, k, found, idx, dist2);
    idx.resize(static_cast<size_t>(found));
    dist2.resize(static_cast<size_t>(found));
    return found;
}

void KdTree::knn(const Eigen::Vector3f& query, int k, std::vector<int>& idx) const {
    std::vector<float> d2;
    knn(query, k, idx, d2);
}

void KdTree::radiusRecursive(int node, const Eigen::Vector3f& q, float r2, std::vector<int>& idx,
                             int maxCount) const {
    if (node < 0) return;
    if (maxCount > 0 && static_cast<int>(idx.size()) >= maxCount) return;

    const Node& nd = m_nodes[static_cast<size_t>(node)];
    const int pi = nd.pointIndex;
    if (sqDist(q, (*m_pts)[static_cast<size_t>(pi)]) <= r2) idx.push_back(pi);

    const float diff = q[nd.axis] - nd.split;
    const int nearChild = diff < 0.0f ? nd.left : nd.right;
    const int farChild = diff < 0.0f ? nd.right : nd.left;

    radiusRecursive(nearChild, q, r2, idx, maxCount);
    if (diff * diff <= r2) radiusRecursive(farChild, q, r2, idx, maxCount);
}

void KdTree::radiusSearch(const Eigen::Vector3f& query, float radius, std::vector<int>& idx,
                          int maxCount) const {
    idx.clear();
    if (m_n == 0 || radius <= 0.0f) return;
    radiusRecursive(0, query, radius * radius, idx, maxCount);
}

void KdTree::nearestRecursive(int node, const Eigen::Vector3f& q, int& best, float& bestD2) const {
    if (node < 0) return;
    const Node& nd = m_nodes[static_cast<size_t>(node)];
    const int pi = nd.pointIndex;
    const float d2 = sqDist(q, (*m_pts)[static_cast<size_t>(pi)]);
    if (d2 < bestD2) {
        bestD2 = d2;
        best = pi;
    }

    const float diff = q[nd.axis] - nd.split;
    const int nearChild = diff < 0.0f ? nd.left : nd.right;
    const int farChild = diff < 0.0f ? nd.right : nd.left;

    nearestRecursive(nearChild, q, best, bestD2);
    if (diff * diff < bestD2) nearestRecursive(farChild, q, best, bestD2);
}

int KdTree::nearest(const Eigen::Vector3f& query) const {
    if (m_n == 0) return -1;
    int best = -1;
    float bestD2 = std::numeric_limits<float>::max();
    nearestRecursive(0, query, best, bestD2);
    return best;
}

float KdTree::nearestDistance2(const Eigen::Vector3f& query) const {
    if (m_n == 0) return std::numeric_limits<float>::max();
    int best = -1;
    float bestD2 = std::numeric_limits<float>::max();
    nearestRecursive(0, query, best, bestD2);
    return bestD2;
}

int KdTree::nearestWithin(const Eigen::Vector3f& query, float radius) const {
    if (m_n == 0 || radius <= 0.0f) return -1;
    int best = -1;
    float bestD2 = radius * radius;
    nearestRecursive(0, query, best, bestD2);
    /* nearestRecursive 以 bestD2 为剪枝上界，初值即半径平方：
       返回的 best 必然落在半径内（或 -1）。 */
    return best;
}

}  // namespace pcdv
