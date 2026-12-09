/**
 * Open3dMlBackend.cpp — Open3D 内置 ML 完整实现（源码编译 BUILD_PYTORCH_OPS=ON，非当前环境）。
 * 经典基线 SOR/ICP/法向异常用 Open3D 原生几何算子（无需外部模型）。
 * 后端就绪硬条件：Open3D.dll + open3d_torch_ops.dll（由 Stub/ReadyPolicy 判定）。
 * 本类负责 TorchScript op 会话绑定；几何基线由 algorithms DLL 直接调 Open3D，
 * 二者共用 PcdvAlgoRequest/Output 契约，不引入第二套推理逻辑（ARCH §12.1）。
 */

#include "Open3dMlBackend.h"

#include "../common/Log.h"

#include <torch/script.h>

#include <memory>

namespace pcdv {

class Open3dMlBackendImpl {
public:
    torch::jit::Module module;
    bool loaded = false;
    std::vector<torch::Tensor> lastOutputs;
};

Open3dMlBackend::Open3dMlBackend()
    : BackendBase("open3d", ReadyPolicy::NeedOpsDll, true, "",
                  "Windows 不支持 TensorFlow ops，仅 PyTorch ops 可用"),
      m_impl(std::make_unique<Open3dMlBackendImpl>()) {}
Open3dMlBackend::~Open3dMlBackend() = default;

PcdvStatus Open3dMlBackend::loadModel(const ModelSpec& spec) {
    // 经典基线无需外部模型文件：空 weightPath 视为 OK（几何算子由 DLL 侧承载）
    if (spec.weightPath.empty()) { markLoaded(true); return PCDV_OK; }
    try {
        m_impl->module = torch::jit::load(spec.weightPath);
        m_impl->loaded = true;
        markLoaded(true);
        refreshStatus(&spec);
        return PCDV_OK;
    } catch (const c10::Error& e) {
        Log::error("Open3dMlBackend", std::string("loadModel 失败: ") + e.what());
        return PCDV_ERR_EXEC_FAILED;
    }
}

PcdvStatus Open3dMlBackend::runAsync() {
    if (!loaded()) return PCDV_ERR_EXEC_FAILED;
    if (!m_impl->loaded) return PCDV_OK;  // 几何基线：DLL 侧已算完
    try {
        m_impl->lastOutputs.clear();
        auto opts = torch::TensorOptions().dtype(torch::kFloat32);
        torch::Tensor t = torch::from_blob(m_in.data, m_in.shape, opts);
        auto result = m_impl->module.forward({t});
        if (!result.isTensor()) return PCDV_ERR_EXEC_FAILED;
        torch::Tensor out = result.toTensor().contiguous().cpu();
        m_impl->lastOutputs.push_back(out);
        m_out.data = out.data_ptr();
        m_out.shape.assign(out.sizes().begin(), out.sizes().end());
        return PCDV_OK;
    } catch (const c10::Error&) {
        return PCDV_ERR_EXEC_FAILED;
    }
}

PcdvStatus Open3dMlBackend::wait(int) {
    return loaded() ? PCDV_OK : PCDV_ERR_EXEC_FAILED;
}

}  // namespace pcdv
