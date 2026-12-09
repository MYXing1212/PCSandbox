#pragma once

/**
 * TensorRTBackend.h — TensorRT 低延迟后端（Spec §5.4 / BACKEND_STATUS §3.3）。
 * 默认经 ORT TRT EP 落地，engine 首次构建缓存 E 盘；原生 enqueueV3(stream) 按需启用。
 * 无 CUDA / engine 未构建 → status.ready=false（warn），回退链跳过。
 */

#include "BackendBase.h"

#include <memory>

namespace pcdv {

class TensorRTBackendImpl;

class TensorRTBackend final : public BackendBase {
public:
    TensorRTBackend();
    ~TensorRTBackend() override;

    PcdvStatus loadModel(const ModelSpec& spec) override;
    PcdvStatus runAsync() override;
    PcdvStatus wait(int timeoutMs = -1) override;

private:
    std::unique_ptr<TensorRTBackendImpl> m_impl;
};

}  // namespace pcdv
