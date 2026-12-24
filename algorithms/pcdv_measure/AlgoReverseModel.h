#pragma once

/**
 * AlgoReverseModel.h — 由特征识别结果构造 OCCT 拓扑（平面/圆柱/圆孔/球面面片）并导出 STEP。
 * 流程：runFeatureExtract（经典+DL）→ 为每个 FeatureInstance 生成解析曲面面片 →
 *       OCCT 缝合（BRepBuilderAPI_Sewing）→ 闭合壳转实体 → STEP 写出（STEPControl_Writer）→
 *       BRep 三角化采样重建点云用于视口预览。
 * 未配置 OCCT（无 PCDV_WITH_OCCT）时返回 PCDV_ERR_BACKEND_UNAVAILABLE 并说明原因。
 */

#include "AlgoFeatureExtract.h"

#include <string>

namespace pcdv::algo {

struct ReverseModelOptions {
    FeatureExtractOptions fe;      ///< 特征识别参数（与 measure.feature-extract 一致）
    int exportStep = 1;            ///< 1=写出 STEP 文件到 job_dir/reverse_model.step
    int makeSolid = 1;             ///< 1=缝合后对闭合壳尝试生成实体
    double sewTolerance = 0.08;    ///< 缝合公差（mm）
    double meshDeflection = 0.05;  ///< 预览三角化弦高偏差（mm）
    int previewPoints = 6000;      ///< 重建曲面采样预览点数
};

struct ReverseModelInfo {
    int features = 0;
    int planes = 0;
    int cylinders = 0;
    int holes = 0;
    int spheres = 0;
    int faces = 0;
    int edges = 0;
    int wires = 0;
    int shells = 0;
    int solids = 0;
    bool closed = false;        ///< 是否存在闭合壳
    bool solid = false;         ///< 是否生成了实体
    bool stepWritten = false;   ///< STEP 是否写出成功
    bool occtAvailable = false; ///< 构建期是否链接 OCCT
    long long stepBytes = 0;
    int previewPoints = 0;      ///< 实际输出预览点数
    std::string stepFile = "reverse_model.step";
    std::string occtVersion;
    double coverage = 0.0;
    double meanConfidence = 0.0;
    double rootRms = 0.0;
    double dlMeanSupport = 0.0;
    bool dlUsed = false;
    int dlCompletedPoints = 0;
    std::string source = "classic";
    std::string deviceBackend = "classic";
    std::string deviceName = "cpu";
    std::vector<FeatureInstance> featureList;  ///< 供 Provider 写 data.features
    std::string logText;
};

PcdvStatus runReverseModel(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                           const ReverseModelOptions& opts, ReverseModelInfo* info = nullptr);

}  // namespace pcdv::algo
