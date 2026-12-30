#pragma once

/**
 * AlgoDsNet.h — DSNet「Routing on Demand」渐进点云去噪的 C++ 解析移植。
 *
 * 上游：cz-61/DSNet（论文 Routing on Demand: DSNet for Efficient Progressive Point Cloud
 * Denoising）。上游发布的是 PyTorch/CUDA 训练与推理代码（PointOps/Chamfer3D 扩展），
 * 噪声判别器（ScaleNet）与 4 个 FeatureExtraction 去噪模块的权重、以及仓库许可均尚未发布，
 * 因此本实现按其公开流程与常量做「无权重」解析复现（全部几何算子为确定性 CPU 计算）：
 *
 *   1. 单位球归一（bbox 中心 + 最大半径）→ 反归一化输出（对应 test.py 的 NormalizeUnitSphere）；
 *   2. FPS 选种子 → 种子 KNN 补丁（patch_size、seed_k）→ 补丁以种子为中心；
 *   3. 法向相似噪声判别器：每点 kNN PCA 法向两两夹角 θ，ρ = mean exp(-θ⁴/γ_ρ)
 *      （对应上游 calculate_rho_pow4_factor 的四次方角惩罚与 γ=0.003）；
 *   4. 反向单调对数决策函数 Γ：layer = round(L − (L−N_min)·log(γρ+1)/log(γ+1))
 *      （逐字对应上游 get_layer_depth；ρ 越高越干净 → 起始层越低 → 用到的级数越少）；
 *   5. 多级去噪：层号 ℓ=4→1 逐级下降，每级为 MLS 二次曲面（jet）局部拟合 + 沿法向投影，
 *      邻域 k_ℓ = stage_knn·1.5^(ℓ−1)、迭代 ℓ 次（层号越高 = 支撑越大/迭代越多 = 越强）；
 *      每级结束后重算 ρ 并以 Γ(ρ, ℓ−1) 决定下一层（允许跨级跳过，层号严格下降）；
 *   6. 指数权补丁拼接：点距种子归一化距离 d/d_max → w=exp(−d/d_max)，每点取权重最大的
 *      补丁中的去噪位置（对应上游 patch_based_denoise 的拼接段）。
 *
 * 与上游的差异：上游每级为学习型模块（权重未公开），本实现以 jet 投影算子替代；补丁内 kNN
 * 拓扑在路由过程中复用（点位移小、拓扑稳定），距离权重仍按当前坐标实时计算。
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <string>

namespace pcdv::algo {

/** 可调参数（与 DenoiseProvider 的 denoise.dsnet/v1 schema 一一对应；越界值在实现内裁剪）。 */
struct DsNetParams {
    int patchSize = 1000;     ///< 补丁点数 K（上游 --patch_size 默认 1000）
    int seedK = 5;            ///< 种子密度系数：num_patches = max(1, seed_k·N/patch_size)（上游默认 5）
    int numModules = 4;       ///< 最大路由层数 L（上游 --num_modules 默认 4）
    int minDepth = 1;         ///< 最小处理深度 N_min（上游硬编码 1）
    double gamma = 0.1;       ///< 路由决策曲线形状 γ（上游硬编码 0.1）
    int stageKnn = 16;        ///< 第 1 级 jet 邻域点数（每升级 ×1.5，上限 96）
    double kernelSigma = 0.8; ///< 局部拟合高斯核宽（× 到第 k 邻居距离）
};

/** 路由/执行统计（写入 metrics_json 的 rho_mean / stage_mean 与 log_text，供验证与审计）。 */
struct DsNetStats {
    int points = 0;           ///< 输入点数
    int patches = 0;          ///< 实际处理补丁数
    int hist[5] = {0, 0, 0, 0, 0};  ///< 初始起始层直方图（下标 1..4；numModules<=4）
    int skipped = 0;          ///< 路由过程中被跳过的层数（跨级跳过次数之和）
    double rhoMean = 0.0;     ///< 各补丁初始 ρ 的均值
    double stageMean = 0.0;   ///< 平均实际执行层数
    double scale = 1.0;       ///< 单位球归一尺度（仅诊断）
    double rhoSum = 0.0;      ///< 累加用（ρ 之和）
    double stageSum = 0.0;    ///< 累加用（实际层数之和）
};

/** 执行 DSNet 解析移植去噪；失败返回对应错误码（out 由调用方 free）。 */
PcdvStatus runDsNet(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                    const DsNetParams& params, DsNetStats* stats = nullptr);

}  // namespace pcdv::algo
