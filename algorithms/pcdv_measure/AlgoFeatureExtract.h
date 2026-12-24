#pragma once

/**
 * AlgoFeatureExtract.h — 点云特征自动识别与抽取（实例级 Feature 列表 + 逐点标签 + 残差）。
 * 经典路径：复用 algo_common::fitPrimitives（平面/圆柱/圆孔/球面 RANSAC 拟拟），
 * 汇总为可直接驱动 UI 特征列表 / 逆向建模 / STEP 导出的 FeatureInstance。
 * 迭代 3 起可叠加 DL 局部块分类先验（FeatureDl），无模型/无后端时自动回退纯经典。
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <Eigen/Core>

#include <cstdint>
#include <string>
#include <vector>

namespace pcdv::algo {

struct FeatureInstance {
    int id = 0;                 ///< 实例编号（1 基，特征列表行号）
    int label = 0;              ///< 逐点标签值（与 out_labels 取值对应）
    std::string type;           ///< plane / cylinder / hole / sphere
    std::string name;           ///< 可读名称，如 "平面 #1"
    // 几何（坐标系与输入点云一致）
    float center[3] = {0.0f, 0.0f, 0.0f};  ///< 平面: 原点在面上的投影；圆柱: 轴上最近点；球: 球心
    float axis[3] = {0.0f, 1.0f, 0.0f};    ///< 平面法向 / 圆柱轴向（球面为 0,0,1 占位）
    float radius = 0.0f;                   ///< 圆柱/球半径（平面 0）
    float diameter = 0.0f;                 ///< 圆柱/球直径（平面 0）
    float height = 0.0f;                   ///< 圆柱/孔轴向跨度（平面/球 0）
    float offset = 0.0f;                   ///< 平面：n·p = offset
    float bboxMin[3] = {0.0f, 0.0f, 0.0f};
    float bboxMax[3] = {0.0f, 0.0f, 0.0f};
    // 统计与置信度
    int points = 0;             ///< 归属点数
    float rms = 0.0f;           ///< 内点到基元残差 RMS（mm）
    float maxResidual = 0.0f;   ///< 最大残差（mm）
    float confidence = 0.0f;    ///< 0..1 几何+DL 综合置信度
    float dlSupport = 0.0f;     ///< DL 一致率 0..1（未启用 DL 时 0）
    bool hole = false;          ///< 圆柱是否为孔/内孔特征
};

struct FeatureDlPrior {
    bool used = false;                     ///< 是否成功运行 DL 并参与融合
    std::vector<uint8_t> pointClass;       ///< 0 plane,1 cylinder,2 sphere,3 edge,4 other,255 未知
    std::vector<float> pointProb;          ///< 对应类别概率（softmax 最大项）
    double coverage = 0.0;                 ///< 高置信（≥0.6）点占比
    std::string backend;                   ///< 实际后端名称（ort/cpu 等）
    std::string device;                    ///< cpu / cuda
    std::string note;                      ///< 回退原因等
};

struct FeatureExtractInfo {
    std::vector<FeatureInstance> features;
    int planes = 0;
    int cylinders = 0;
    int holes = 0;
    int spheres = 0;
    int assignedPoints = 0;
    int dlCompletedPoints = 0;   ///< DL 补全归属的未标注点数
    double coverage = 0.0;       ///< 归属率 = assigned / total
    double meanConfidence = 0.0;
    double rootRms = 0.0;
    double dlMeanSupport = 0.0;  ///< 特征 DL 一致率均值
    bool dlUsed = false;
    std::string source = "classic";  ///< classic / classic+dl
    std::string deviceBackend = "classic";
    std::string deviceName = "cpu";
    std::string logText;
};

struct FeatureExtractOptions {
    int maxPlanes = 3;
    int maxCylinders = 6;
    int maxSpheres = 1;
    double distanceThreshold = 0.05;
    int minInliers = 50;
    int iterations = 200;
    int normalK = 16;
    bool useDl = true;   // 是否启用 DL 局部形状先验（模型缺失/后端不可用自动回退纯经典）
};


/**
 * 构建 DL 局部形状先验（measure.feature-extract 的 ONNX 5 类块分类模型）：
 * kNN(K=48) 局部块 → PCA 规范坐标系 + 尺度归一 + 二次单项式增强 [K,9] → 分批 ORT/GPU 推理 → 逐点 {class, prob}。
 * 失败时返回 false 并写 dl.note（“回退”），调用方走纯经典路径。
 */
bool buildFeatureDlPrior(const PcdvAlgoRequest* req, const std::vector<Eigen::Vector3f>& pts,
                         FeatureDlPrior& dl);

/** 构造特征列表 JSON 数组片段（不含外层键名）。 */
std::string featuresJson(const std::vector<FeatureInstance>& features);

/**
 * 执行特征自动识别抽取：经典几何基元 → FeatureInstance 列表 + 逐点标签/残差。
 * 若传入 dl 且 dl.used，则叠加 DL 局部形状先验：融合置信度并补全未归属边界点。
 */
PcdvStatus runFeatureExtract(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                             const FeatureExtractOptions& opts,
                             FeatureDlPrior* dl = nullptr,
                             FeatureExtractInfo* info = nullptr);

}  // namespace pcdv::algo
