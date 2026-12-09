#pragma once

/**
 * OrtBackend.h — ONNX Runtime 主后端（默认，Spec §5.4 / BACKEND_STATUS §3.1）。
 * 共享 BackendBase 的 status/bind/就绪判定，仅实现 5 方法中的 loadModel/runAsync/wait 差异。
 * 库缺失时编译 OrtBackendStub.cpp（status.ready=false，回退链跳过）。
 */

#include "BackendBase.h"

#include <memory>

namespace pcdv {

class OrtBackendImpl;

class OrtBackend final : public BackendBase {
public:
    OrtBackend();
    ~OrtBackend() override;

    PcdvStatus loadModel(const ModelSpec& spec) override;
    PcdvStatus runAsync() override;
    PcdvStatus wait(int timeoutMs = -1) override;

private:
    std::unique_ptr<OrtBackendImpl> m_impl;
};

}  // namespace pcdv
