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
    buildIterative();
}

void KdTree::buildIterative() {
    struct BuildTask {
        int lo;
        int hi;
        int parent;
        bool isRight;
    };
    std::vector<BuildTask> stack;
    stack.reserve(64);
    stack.push_back({0, m_n, -1, false});

    while (!stack.empty()) {
        const BuildTask t = stack.back();
        stack.pop_back();
        int nodeIdx = -1;
        if (t.lo < t.hi) {
            /* 按包围盒最长轴切分。用最长轴而不是轮换维，是为了避免点云在某一维
               退化成一条线时（例如单层扫描的薄壳）树严重不平衡。 */
            const int axis = [&] {
                int best = 0;
                float bestLen = -1.0f;
                for (int d = 0; d < 3; ++d) {
                    float mn =
                        (*m_pts)[static_cast<size_t>(m_indices[static_cast<size_t>(t.lo)])][d];
                    float mx = mn;
                    for (int i = t.lo + 1; i < t.hi; ++i) {
                        const float v =
                            (*m_pts)[static_cast<size_t>(m_indices[static_cast<size_t>(i)])][d];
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

            const int mid = t.lo + (t.hi - t.lo) / 2;
            std::nth_element(
                m_indices.begin() + t.lo, m_indices.begin() + mid, m_indices.begin() + t.hi,
                [this, axis](int a, int b) {
                    return (*m_pts)[static_cast<size_t>(a)][axis] <
                           (*m_pts)[static_cast<size_t>(b)][axis];
                });

            nodeIdx = static_cast<int>(m_nodes.size());
            Node nd;
            nd.axis = axis;
            nd.pointIndex = m_indices[static_cast<size_t>(mid)];
            nd.split = (*m_pts)[static_cast<size_t>(nd.pointIndex)][axis];
            m_nodes.push_back(nd);

            // 先压右再压左（LIFO 保证左子树先建，节点编号与递归版一致）。
            stack.push_back({mid + 1, t.hi, nodeIdx, true});
            stack.push_back({t.lo, mid, nodeIdx, false});
        }
        if (t.parent >= 0) {
            if (t.isRight) m_nodes[static_cast<size_t>(t.parent)].right = nodeIdx;
            else m_nodes[static_cast<size_t>(t.parent)].left = nodeIdx;
        }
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

    std::vector<StackItem> stack;
    stack.reserve(64);
    stack.push_back({0, 0.0f});
    while (!stack.empty()) {
        const StackItem it = stack.back();
        stack.pop_back();
        if (it.node < 0) continue;
        // 当前子树可能达到的最近平方距离下界已不优于第 k 近 → 整棵子树剪枝。
        if (found >= k && it.bound >= dist2[static_cast<size_t>(k - 1)]) continue;

        const Node& nd = m_nodes[static_cast<size_t>(it.node)];
        const int pi = nd.pointIndex;
        const float d2 = sqDist(query, (*m_pts)[static_cast<size_t>(pi)]);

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
        } else if (d2 < dist2[static_cast<size_t>(k - 1)]) {
            int pos = k - 1;
            while (pos > 0 && dist2[static_cast<size_t>(pos - 1)] > d2) {
                dist2[static_cast<size_t>(pos)] = dist2[static_cast<size_t>(pos - 1)];
                idx[static_cast<size_t>(pos)] = idx[static_cast<size_t>(pos - 1)];
                --pos;
            }
            dist2[static_cast<size_t>(pos)] = d2;
            idx[static_cast<size_t>(pos)] = pi;
        }

        const float diff = query[nd.axis] - nd.split;
        const int nearChild = diff < 0.0f ? nd.left : nd.right;
        const int farChild = diff < 0.0f ? nd.right : nd.left;
        // 远侧子树下界 = max(祖先下界, 到分割平面的距离²)；先压远侧再压近侧，
        // 保持近侧优先的深度优先顺序（与递归版一致）。
        if (farChild >= 0) stack.push_back({farChild, std::max(it.bound, diff * diff)});
        if (nearChild >= 0) stack.push_back({nearChild, it.bound});
    }

    idx.resize(static_cast<size_t>(found));
    dist2.resize(static_cast<size_t>(found));
    return found;
}

void KdTree::knn(const Eigen::Vector3f& query, int k, std::vector<int>& idx) const {
    std::vector<float> d2;
    knn(query, k, idx, d2);
}

void KdTree::radiusSearch(const Eigen::Vector3f& query, float radius, std::vector<int>& idx,
                          int maxCount) const {
    idx.clear();
    if (m_n == 0 || radius <= 0.0f) return;
    const float r2 = radius * radius;

    std::vector<StackItem> stack;
    stack.reserve(64);
    stack.push_back({0, 0.0f});
    while (!stack.empty()) {
        if (maxCount > 0 && static_cast<int>(idx.size()) >= maxCount) break;
        const StackItem it = stack.back();
        stack.pop_back();
        if (it.node < 0) continue;
        if (it.bound > r2) continue;  // 与递归版一致：只有 diff² <= r2 才进入远侧

        const Node& nd = m_nodes[static_cast<size_t>(it.node)];
        const int pi = nd.pointIndex;
        if (sqDist(query, (*m_pts)[static_cast<size_t>(pi)]) <= r2) idx.push_back(pi);

        const float diff = query[nd.axis] - nd.split;
        const int nearChild = diff < 0.0f ? nd.left : nd.right;
        const int farChild = diff < 0.0f ? nd.right : nd.left;
        if (farChild >= 0) stack.push_back({farChild, std::max(it.bound, diff * diff)});
        if (nearChild >= 0) stack.push_back({nearChild, it.bound});
    }
}

void KdTree::nearestIterative(const Eigen::Vector3f& q, int& best, float& bestD2) const {
    if (m_n == 0) return;
    std::vector<StackItem> stack;
    stack.reserve(64);
    stack.push_back({0, 0.0f});
    while (!stack.empty()) {
        const StackItem it = stack.back();
        stack.pop_back();
        if (it.node < 0) continue;
        if (it.bound >= bestD2) continue;

        const Node& nd = m_nodes[static_cast<size_t>(it.node)];
        const int pi = nd.pointIndex;
        const float d2 = sqDist(q, (*m_pts)[static_cast<size_t>(pi)]);
        if (d2 < bestD2) {
            bestD2 = d2;
            best = pi;
        }

        const float diff = q[nd.axis] - nd.split;
        const int nearChild = diff < 0.0f ? nd.left : nd.right;
        const int farChild = diff < 0.0f ? nd.right : nd.left;
        if (farChild >= 0) stack.push_back({farChild, std::max(it.bound, diff * diff)});
        if (nearChild >= 0) stack.push_back({nearChild, it.bound});
    }
}

int KdTree::nearest(const Eigen::Vector3f& query) const {
    if (m_n == 0) return -1;
    int best = -1;
    float bestD2 = std::numeric_limits<float>::max();
    nearestIterative(query, best, bestD2);
    return best;
}

float KdTree::nearestDistance2(const Eigen::Vector3f& query) const {
    if (m_n == 0) return std::numeric_limits<float>::max();
    int best = -1;
    float bestD2 = std::numeric_limits<float>::max();
    nearestIterative(query, best, bestD2);
    return bestD2;
}

int KdTree::nearestWithin(const Eigen::Vector3f& query, float radius) const {
    if (m_n == 0 || radius <= 0.0f) return -1;
    int best = -1;
    float bestD2 = radius * radius;
    nearestIterative(query, best, bestD2);
    /* nearestIterative 以 bestD2 为剪枝上界，初值即半径平方：
       返回的 best 必然落在半径内（或 -1）。 */
    return best;
}

}  // namespace pcdv
