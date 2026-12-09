/**
 * LibTorchBackend.cpp — LibTorch 完整实现（找到 LibTorch 时编译）。
 * 惰性加载：仅当所选算法声明 backend=="torch" 才构造（§5.2）；/DELAYLOAD:torch.dll。
 * from_blob 包装共享 TensorView（零拷贝），torch::jit::Module 前向，异步走 CUDA stream。
 */

#include "LibTorchBackend.h"

#include "../common/Log.h"

#include <torch/script.h>
#include <torch/cuda.h>          // torch::cuda::is_available() 真实声明所在头文件
#include <c10/cuda/CUDAStream.h>

#include <memory>
#include <vector>

namespace pcdv {

class LibTorchBackendImpl {
public:
    torch::jit::Module module;
    bool loaded = false;
    bool gpu = false;
    std::vector<torch::Tensor> lastOutputs;  // 延长到下一次 run，防止 TensorView 悬垂
};

LibTorchBackend::LibTorchBackend()
    : BackendBase("torch", ReadyPolicy::NeedModelAndLib, true, ""),
      m_impl(std::make_unique<LibTorchBackendImpl>()) {}
LibTorchBackend::~LibTorchBackend() = default;

PcdvStatus LibTorchBackend::loadModel(const ModelSpec& spec) {
    if (spec.weightPath.empty()) return PCDV_ERR_NO_MODEL;
    try {
        m_impl->module = torch::jit::load(spec.weightPath);
        m_impl->gpu = torch::cuda::is_available();
        m_impl->module.to(m_impl->gpu ? torch::kCUDA : torch::kCPU);
        m_impl->loaded = true;
        markLoaded(true);
        refreshStatus(&spec);
        return PCDV_OK;
    } catch (const c10::Error& e) {
        Log::error("LibTorchBackend", std::string("loadModel 失败: ") + e.what());
        m_impl->loaded = false;
        return PCDV_ERR_EXEC_FAILED;
    }
}

PcdvStatus LibTorchBackend::runAsync() {
    if (!m_impl->loaded) return PCDV_ERR_EXEC_FAILED;
    try {
        m_impl->lastOutputs.clear();
        std::vector<torch::jit::IValue> ivals;
        const auto opts = torch::TensorOptions().dtype(torch::kFloat32).device(
            m_impl->gpu ? torch::kCUDA : torch::kCPU);
        torch::Tensor t = torch::from_blob(m_in.data, m_in.shape, opts);
        ivals.push_back(t);
        auto result = m_impl->module.forward(ivals);
        if (!result.isTensor()) return PCDV_ERR_EXEC_FAILED;
        torch::Tensor out = result.toTensor().contiguous().cpu();
        m_impl->lastOutputs.push_back(out);
        m_out.data = out.data_ptr();  // 零拷贝输出视图
        m_out.shape.assign(out.sizes().begin(), out.sizes().end());
        return PCDV_OK;
    } catch (const c10::Error& e) {
        Log::error("LibTorchBackend", std::string("runAsync 失败: ") + e.what());
        return PCDV_ERR_EXEC_FAILED;
    }
}

PcdvStatus LibTorchBackend::wait(int) {
    if (!m_impl->loaded) return PCDV_ERR_EXEC_FAILED;
    if (m_impl->gpu) {
        try { at::cuda::getCurrentCUDAStream().synchronize(); }
        catch (const c10::Error&) { return PCDV_ERR_EXEC_FAILED; }
    }
    return PCDV_OK;
}

}  // namespace pcdv
