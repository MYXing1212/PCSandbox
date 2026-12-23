#pragma once

/**
 * AlgoInvoke.h — 一次算法执行的唯一实现（Qt 无 GUI 依赖，仅 QtCore）。
 *
 * 从 app/AlgoJobRunner.cpp 的 runJob 抽离而来（借鉴 CloudCompare 命令行与批处理
 * 共用同一执行路径、CVAT 自动标注函数契诃：一份实现，GUI / CLI / MCP / Agent 共用）：
 *   - 查 Provider → 组装 PcdvAlgoRequest → execute → 包装 AlgorithmResult
 *   - fallback=true 注入 metricsJson（Provider 日志含“回退”时）
 *   - 输出标量场设为 activeScalarIdx（视口 LUT 与导出才能取到）
 *   - transform 行主序 4x4
 * 不触碰任何 Qt Widgets / GUI 状态，工作线程或 CLI 主线程均可调用。
 */

#include "../common/AlgorithmResult.h"
#include "../common/CancellationToken.h"
#include "../common/DepthImage.h"
#include "../common/PointCloud.h"

#include <functional>
#include <memory>
#include <string>

namespace pcdv {

struct AlgoInvokeInput {
    std::string algoId;
    std::string backend = "ort";              // ort | torch | trt | open3d（空则 ort）
    std::shared_ptr<PointCloud> input;
    std::shared_ptr<PointCloud> secondary;    // 配准目标 / GT 标签云（可空）
    std::shared_ptr<DepthImage> depth;        // 多模态深度图（可空）
    std::string paramsJson = "{}";            // 紧凑 JSON 对象
    std::string jobDir = "out/jobs";
    std::string modelDir = "models";
    const CancellationToken* cancel = nullptr;  // 可空
    std::function<void(double, const char*)> progress;  // 可空，ratio 0..1 + stage
};

/** 执行算法：成功返回 true 并填充 result；失败返回 false，message 为原因。 */
bool invokeAlgorithm(const AlgoInvokeInput& in, AlgorithmResult& result, std::string& message);

}  // namespace pcdv
