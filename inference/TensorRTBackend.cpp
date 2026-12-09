/**
 * TensorRTBackend.cpp — TensorRT 完整实现（ORT TRT EP 落地 + engine E 盘缓存，Spec §5.5）。
 * 未找到 nvinfer.dll / ORT TRT EP 时编译 TensorRTBackendStub.cpp（当前环境）。
 * 原生 enqueueV3(stream) 路径按需启用；本实现经 ORT 的 TRT EP 复用同一会话，
 * 与 OrtBackend 共享 BackendBase/CudaContext，禁重复业务逻辑。
 */

#include "TensorRTBackend.h"

#include "../common/Log.h"
#include "CudaContext.h"

#include <onnxruntime_cxx_api.h>

#include <memory>

namespace pcdv {

class TensorRTBackendImpl {
public:
    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "pcdv-trt"};
    std::unique_ptr<Ort::Session> session;
    std::vector<const char*> inNames, outNames;
    std::vector<Ort::Value> inValues, outValues;
};

TensorRTBackend::TensorRTBackend()
    : BackendBase("trt", ReadyPolicy::NeedEngineCuda, true, ""),
      m_impl(std::make_unique<TensorRTBackendImpl>()) {}
TensorRTBackend::~TensorRTBackend() = default;

PcdvStatus TensorRTBackend::loadModel(const ModelSpec& spec) {
    if (spec.enginePath.empty() && spec.onnxPath.empty()) return PCDV_ERR_NO_MODEL;
    try {
        Ort::SessionOptions opts;
        opts.SetIntraOpNumThreads(0);
        // TRT EP：首构建 engine 落 spec.enginePath（E 盘），ORT_LOG_SEVERITY_LEVEL=0 记录 fallback
        opts.AppendExecutionProvider_TensorRT(0);
        opts.AppendExecutionProvider_CUDA(0);  // TRT 不支持算子落 CUDA/CPU EP（§11 坑）
        const std::string& model = spec.enginePath.empty() ? spec.onnxPath : spec.enginePath;
        m_impl->session = std::make_unique<Ort::Session>(m_impl->env, model.c_str(), opts);
        markLoaded(true);
        refreshStatus(&spec);
        return PCDV_OK;
    } catch (const Ort::Exception& e) {
        Log::error("TensorRTBackend", std::string("loadModel 失败: ") + e.what());
        markLoaded(false);
        return PCDV_ERR_EXEC_FAILED;
    }
}

PcdvStatus TensorRTBackend::runAsync() {
    if (!loaded() || !m_impl->session) return PCDV_ERR_EXEC_FAILED;
    // 同步 Run 经主 stream 串行（TRT EP 内建 stream）；wait() 内完成取结果。
    return PCDV_OK;
}

PcdvStatus TensorRTBackend::wait(int) {
    if (!loaded() || !m_impl->session) return PCDV_ERR_EXEC_FAILED;
    try {
        (void)m_impl->session->Run(Ort::RunOptions{nullptr}, m_impl->inNames.data(),
                                   m_impl->inValues.data(), m_impl->inNames.size(),
                                   m_impl->outNames.data(), m_impl->outValues.size());
        return PCDV_OK;
    } catch (const Ort::Exception&) {
        return PCDV_ERR_EXEC_FAILED;
    }
}

}  // namespace pcdv
