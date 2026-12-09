#pragma once

/**
 * InferenceManager.h — 推理管理器单例（Spec §5.4 / BACKEND_STATUS.md）。
 *
 *   backend_status() → 4 项固定顺序 ort,torch,trt,open3d（UI 状态灯唯一数据源）
 *   load()           → 按偏好选后端 + 回退链 [ort→torch→trt→open3d]，失败不崩溃
 *   GPU 探测/显存水位 → CudaContext（1Hz 轮询；ChunkedRunner 自适应减块）
 * Qt-free。
 */

#include "IInferenceBackend.h"
#include "LibTorchBackend.h"
#include "ModelRegistry.h"
#include "OrtBackend.h"
#include "Open3dMlBackend.h"
#include "TensorRTBackend.h"

#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace pcdv {

class InferenceManager {
public:
    static InferenceManager& instance();

    /** 四后端就绪状态，固定顺序 ort,torch,trt,open3d；UI 按 id 匹配。 */
    std::vector<BackendStatus> backend_status();

    /** GPU 探测（CPU-only 机器 available=false）。 */
    GpuInfo gpuInfo() const;

    /** 显存水位（ChunkedRunner 用；剩余 < 2GB 自动减半 BLOCK）。 */
    bool queryGpuMemory(GpuInfo& out);

    /**
     * 依 ModelSpec.backend 选后端并加载，失败沿回退链；
     * usedBackend/usedDevice 回显；返回 nullptr 表示全部不可用（调用方走 NO_MODEL/CPU 报告）。
     */
    IInferenceBackend* load(const ModelSpec& spec, PcdvDevice pref,
                            std::string& usedBackend, std::string& usedDevice, std::string& err);

    /** 当前主 CUDA stream（四后端共享）。 */
    PcdvStream mainStream();

private:
    InferenceManager();

    /** 依 model.json 的 backend  Four 项模型存在性注入 backend 内部状态。 */
    void refreshAllStatus();

    std::mutex m_mutex;
    OrtBackend m_ort;
    LibTorchBackend m_torch;
    TensorRTBackend m_trt;
    Open3dMlBackend m_open3d;
    IInferenceBackend* m_lastBackend = nullptr;
};

}  // namespace pcdv
