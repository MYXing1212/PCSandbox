/**
 * OnnxRuntimeBackendStub.cpp — ORT 缺失桩（cmake 未找到 ORT 时编译）。
 * available()=false；load/run 返回 BackendUnavailable —— InferenceManager
 * 沿回退链降级，selftest 报告缺失依赖（不伪造推理结果）。
 */

#include "OnnxRuntimeBackend.h"

namespace pcdv {

class OnnxRuntimeBackendImpl {};  // 空实现占位

OnnxRuntimeBackend::OnnxRuntimeBackend() : m_impl(nullptr) {}
OnnxRuntimeBackend::~OnnxRuntimeBackend() = default;

bool OnnxRuntimeBackend::available() const { return false; }
bool OnnxRuntimeBackend::probeGpu(GpuInfo& out) { (void)out; return false; }

InferStatus OnnxRuntimeBackend::load(const ModelDesc& desc, PcdvDevice pref, std::string& err) {
    (void)desc;
    (void)pref;
    err = "ONNX Runtime 未安装：运行 tools/fetch_deps.ps1 -OnnxRuntime 后重编（或使用 CPU/其他后端）";
    return InferStatus::BackendUnavailable;
}

InferStatus OnnxRuntimeBackend::run(const std::vector<TensorView>& inputs,
                                    std::vector<TensorView>& outputs, std::string& err) {
    (void)inputs;
    (void)outputs;
    err = "ONNX Runtime 未安装";
    return InferStatus::BackendUnavailable;
}

bool OnnxRuntimeBackend::queryGpuMemory(GpuInfo& out) { (void)out; return false; }

}  // namespace pcdv
