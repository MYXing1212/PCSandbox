#pragma once

/**
 * LibTorchBackend.h — LibTorch 兜底后端（Spec §5.4 / BACKEND_STATUS §3.2）。
 * 难导出 ONNX 的自定义算子（如 DMR EMD）走此路径；惰性加载，未用零显存/零库。
 */

#include "BackendBase.h"

#include <memory>

namespace pcdv {

class LibTorchBackendImpl;

class LibTorchBackend final : public BackendBase {
public:
    LibTorchBackend();
    ~LibTorchBackend() override;

    PcdvStatus loadModel(const ModelSpec& spec) override;
    PcdvStatus runAsync() override;
    PcdvStatus wait(int timeoutMs = -1) override;

private:
    std::unique_ptr<LibTorchBackendImpl> m_impl;
};

}  // namespace pcdv
