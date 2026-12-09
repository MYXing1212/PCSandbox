#pragma once

/**
 * OnnxRuntimeBackend.h — ONNX Runtime 主后端（§5.2）。
 *
 * ORT 不可用时编译为缺失桩（OnnxRuntimeBackendStub.cpp）：
 * available()=false、load 返回 BackendUnavailable —— 上层沿回退链降级。
 * CUDA EP 可用则注册（sm_89），失败自动 CPU EP（ORT 内建行为）。
 */

#include "IInferenceBackend.h"

#include <memory>

namespace pcdv {

class OnnxRuntimeBackendImpl;  // ORT API 细节隔离（Impl 模式，避免头泄漏 onnxruntime 头）

class OnnxRuntimeBackend final : public IInferenceBackend {
public:
    OnnxRuntimeBackend();
    ~OnnxRuntimeBackend() override;

    const char* name() const override { return "ort"; }
    bool available() const override;
    bool probeGpu(GpuInfo& out) override;
    InferStatus load(const ModelDesc& desc, PcdvDevice pref, std::string& err) override;
    InferStatus run(const std::vector<TensorView>& inputs, std::vector<TensorView>& outputs,
                    std::string& err) override;
    bool queryGpuMemory(GpuInfo& out) override;

private:
    std::unique_ptr<OnnxRuntimeBackendImpl> m_impl;
};

}  // namespace pcdv
