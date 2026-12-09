#pragma once

/**
 * AlgoOutput.h — DLL 侧输出缓冲分配与指标 JSON 构造（DLL 分配、经 free_output 释放）。
 * 三 DLL 共用此静态库，避免重复实现 C ABI 内存所有权（ALGO_SDK §5）。
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

#include <cstddef>
#include <string>
#include <vector>

namespace pcdv::algo {

/** 全 NULL 初始化 + 单位阵 transform（非配准算法写单位阵，ALGO_SDK §4）。 */
void initOutput(PcdvAlgoOutput& out);

/** 失败路径清理：释放所有 DLL 分配指针并置 NULL（幂等）。 */
void freeOutput(PcdvAlgoOutput& out);

/** 分配并写 out_xyz（3M float）；返回 false 表示 OOM。 */
bool allocXyz(PcdvAlgoOutput& out, uint64_t count);

/** 分配 out_scalar[M]（逐点标量，残差/置信度/异常分）。 */
bool allocScalar(PcdvAlgoOutput& out, uint64_t count);

/** 分配 out_labels[M]（逐点类别）。 */
bool allocLabels(PcdvAlgoOutput& out, uint64_t count);

struct MetricEntry {
    std::string key;
    double value = 0.0;
    std::string unit = "none";
    bool hasThreshold = false;
    double threshold = 0.0;
    bool higherIsBetter = false;
    bool hasPass = false;   // false → pass:null（报告值）
    bool pass = false;
};

/**
 * 按 ALGO_SDK §9 形状构造 metrics_json（通用 KV 容器，不写死指标名）。
 * params/dev/data 以原始 JSON 片段注入（调用方已用 rapidjson 转义）。
 */
std::string makeMetricsJson(const std::string& algoId, const std::string& paramsJsonObj,
                            const std::string& deviceJsonObj, const std::string& dataJsonObj,
                            const std::vector<MetricEntry>& metrics);

/** 写 DLL 分配的 C 字符串（metrics_json / log_text）。 */
void setCStr(char*& field, const std::string& text);

}  // namespace pcdv::algo
