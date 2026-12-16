#pragma once

/**
 * NormalEstimator.h — 无法线点云的局部法线拟合（仅供渲染层可视化）。
 *
 * 两条路径：
 *  - 点数 ≤ 150k：KD 树 kNN(12) 逐点 PCA，法线连续、弯曲面上也贴合；
 *  - 更大：均匀体素 + 体素内 PCA，单遍 O(N)。8M 点若逐点拟合要 96MB 临时数组
 *    且 O(N·k)，渲染法线不值得这个代价。
 *
 * 重要：结果**不回写** PointCloud。算法 DLL 拿到的必须仍是原始数据，
 * 不能让拟合出来的法线污染去噪/配准/缺陷检测的输入。
 */

#include "PointCloud.h"

#include <vector>

namespace pcdv {

/**
 * 拟合单位法线（朝外）。
 * @return 长度 3N 的法线数组；未拟合出的点写 (0,0,0)。点云无效时返回空。
 */
std::vector<float> estimateNormals(const PointCloud& cloud);

/**
 * 强化版法向估计：距离加权 kNN-PCA（边缘点权重更低，抗噪与抗离群更稳）。
 * 仅对小/中点云（≤150k）逐点拟合；更大点云退回体素路径（与 estimateNormals 一致）。
 * @param kNeighbors 邻域点数（≥6，内部夹紧到 [6,64]）。
 */
std::vector<float> estimateNormalsWeighted(const PointCloud& cloud, int kNeighbors = 16);

}  // namespace pcdv
