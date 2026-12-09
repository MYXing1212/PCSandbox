#pragma once

/**
 * Open3dMlBackend.h — Open3D 内置 ML 后端（Spec §5.4 / BACKEND_STATUS §3.4）。
 * 经典基线 SOR/ICP/法向异常用 Open3D 原生算子（无外部模型）；
 * MVP 源码编译 BUILD_PYTORCH_OPS=ON → PyTorch ops 可用，TF ops 不支持（AC-09）。
 * 硬就绪条件：Open3D.dll + external/Open3D/open3d_torch_ops.dll 均存在。
 */

#include "BackendBase.h"

#include <memory>

namespace pcdv {

class Open3dMlBackendImpl;

class Open3dMlBackend final : public BackendBase {
public:
    Open3dMlBackend();
    ~Open3dMlBackend() override;

    PcdvStatus loadModel(const ModelSpec& spec) override;
    PcdvStatus runAsync() override;
    PcdvStatus wait(int timeoutMs = -1) override;

private:
    std::unique_ptr<Open3dMlBackendImpl> m_impl;
};

}  // namespace pcdv
