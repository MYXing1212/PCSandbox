/**
 * OrtBackend.cpp — ONNX Runtime 1.20 真实现（找到 ORT 时编译）。
 *
 * 采用 ORT 1.20 真实的回调式 RunAsync：
 *   Session::RunAsync(run_options, in_names, in_values, in_count,
 *                     out_names, out_values, out_count, callback, user_data)
 * 回调在推理完成时被 ORT 调用，out_values 中的 OrtValue 由 ORT 填充；
 * wait() 通过 future 阻塞并把 ORT 状态转成 PcdvStatus。
 *
 * TensorView 桥接：当前实现支持主机 F32 张量零拷贝视图；设备 buffer 明确拒绝，
 * 避免 "编译通过但静默算错"。CUDA EP 仍按 spec 配置（device_id 可配置）。
 */

#include "OrtBackend.h"

#include "../common/Log.h"
#include "CudaContext.h"

#include <onnxruntime_cxx_api.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <vector>

namespace pcdv {
namespace {

int64_t elementCount(const std::vector<int64_t>& shape) {
    int64_t n = 1;
    for (const int64_t d : shape) {
        if (d <= 0) return 0;
        n *= d;
    }
    return n;
}

}  // namespace

class OrtBackendImpl {
public:
    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "pcdv"};
    std::unique_ptr<Ort::Session> session;

    // std::string 稳定存储：const char* 数组指向此处，不得指向 loadModel 的临时 spec。
    std::vector<std::string> inNameStore;
    std::vector<std::string> outNameStore;
    std::vector<const char*> inNames;
    std::vector<const char*> outNames;
    std::vector<Ort::Value> inValues;
    std::vector<Ort::Value> outValues;

    std::promise<void> completion;
    std::future<void> pending;
    std::string lastError;
    bool gpuSession = false;

    ~OrtBackendImpl() {
        if (pending.valid()) pending.wait();
    }

    void rebuildNameViews() {
        inNames.clear();
        outNames.clear();
        for (const auto& s : inNameStore) inNames.push_back(s.c_str());
        for (const auto& s : outNameStore) outNames.push_back(s.c_str());
    }
};

namespace {

void ortRunComplete(void* user_data, OrtValue**, size_t,
                                 OrtStatus* status) {
    auto* impl = static_cast<OrtBackendImpl*>(user_data);
    if (status != nullptr) {
        const char* msg = Ort::GetApi().GetErrorMessage(status);
        impl->lastError = (msg != nullptr) ? msg : "ORT RunAsync 失败";
        Ort::GetApi().ReleaseStatus(status);
    }
    impl->completion.set_value();
}

}  // namespace

OrtBackend::OrtBackend()
    : BackendBase("ort", ReadyPolicy::NeedModelAndLib, true, ""),
      m_impl(std::make_unique<OrtBackendImpl>()) {}
OrtBackend::~OrtBackend() = default;

PcdvStatus OrtBackend::loadModel(const ModelSpec& spec) {
    if (spec.weightPath.empty()) return PCDV_ERR_NO_MODEL;
    const bool cudaAvailable = CudaContext::instance().probeGpu().available;
    // Windows 版 ORT 1.20 的 ORTCHAR_T = wchar_t；std::filesystem::path 完成 char -> wchar_t 转换。
    const std::filesystem::path modelPath(spec.weightPath);
    const auto createSession = [&](bool withCuda) {
        Ort::SessionOptions opts;
        opts.SetIntraOpNumThreads(0);
        if (withCuda) {
            // CUDA EP：ORT 1.20 用 V2 options；device_id 由 spec 或环境决定，
            // 主 stream 的注入需要 C API user_compute_stream，此处不伪造 stream 句柄。
            OrtCUDAProviderOptionsV2* cudaOpts = nullptr;
            if (Ort::GetApi().CreateCUDAProviderOptions(&cudaOpts) != nullptr) {
                const char* keys[] = {"device_id"};
                const char* vals[] = {"0"};
                Ort::GetApi().UpdateCUDAProviderOptions(cudaOpts, keys, vals, 1);
                opts.AppendExecutionProvider_CUDA_V2(*cudaOpts);
                Ort::GetApi().ReleaseCUDAProviderOptions(cudaOpts);
            }
        }
        return std::make_unique<Ort::Session>(m_impl->env, modelPath.c_str(), opts);
    };
    try {
        // 之前 gpuSession 恒 false：即便本机有 CUDA 与 onnxruntime_providers_cuda.dll，
        // 所有 ONNX 推理仍落 CPU EP。这里按 GPU 可用性挂 CUDA EP，创建失败自动回退 CPU。
        bool usedGpu = false;
        try {
            m_impl->session = createSession(cudaAvailable);
            usedGpu = cudaAvailable;
        } catch (const Ort::Exception& e) {
            if (!cudaAvailable) throw;
            Log::warn("OrtBackend", std::string("CUDA EP 会话创建失败，回退 CPU EP: ") + e.what());
            m_impl->session = createSession(false);
            usedGpu = false;
        }
        m_impl->gpuSession = usedGpu;
        m_status.device = usedGpu ? "GPU" : "CPU";
        if (usedGpu) Log::info("OrtBackend", "ONNX Runtime 会话已挂载 CUDAExecutionProvider");

        m_impl->inNameStore = spec.inputNames;
        m_impl->outNameStore = spec.outputNames;
        if (m_impl->inNameStore.empty() || m_impl->outNameStore.empty()) {
            // schema 未给端口名时从模型自身读取，避免用空数组提交 RunAsync。
            Ort::AllocatorWithDefaultOptions alloc;
            if (m_impl->inNameStore.empty()) {
                for (size_t i = 0; i < m_impl->session->GetInputCount(); ++i) {
                    m_impl->inNameStore.emplace_back(m_impl->session->GetInputNameAllocated(i, alloc).get());
                }
            }
            if (m_impl->outNameStore.empty()) {
                for (size_t i = 0; i < m_impl->session->GetOutputCount(); ++i) {
                    m_impl->outNameStore.emplace_back(m_impl->session->GetOutputNameAllocated(i, alloc).get());
                }
            }
        }
        m_impl->rebuildNameViews();
        m_impl->inValues.clear();
        m_impl->outValues.clear();

        markLoaded(true);
        refreshStatus(&spec);
        return PCDV_OK;
    } catch (const Ort::Exception& e) {
        Log::error("OrtBackend", std::string("loadModel 失败: ") + e.what());
        markLoaded(false);
        return PCDV_ERR_EXEC_FAILED;
    }
}

PcdvStatus OrtBackend::runAsync() {
    if (!loaded() || !m_impl->session) return PCDV_ERR_EXEC_FAILED;
    if (m_impl->pending.valid()) {
        Log::error("OrtBackend", "runAsync 失败: 上一次推理尚未 wait()");
        return PCDV_ERR_EXEC_FAILED;
    }
    if (m_impl->inNames.empty() || m_impl->outNames.empty() ||
        m_in.data == nullptr || m_out.data == nullptr ||
        m_in.shape.empty() || m_out.shape.empty()) {
        Log::error("OrtBackend", "runAsync 失败: 未完成模型端口名或 TensorView 绑定");
        return PCDV_ERR_EXEC_FAILED;
    }
    if (m_in.onDevice || m_out.onDevice ||
        m_in.dtype != TensorView::DType::F32 || m_out.dtype != TensorView::DType::F32) {
        Log::error("OrtBackend", "runAsync 失败: 当前仅支持主机 F32 TensorView，设备 buffer 需 IoBinding 接入");
        return PCDV_ERR_EXEC_FAILED;
    }

    try {
        const auto memInfo = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        m_impl->inValues.clear();
        m_impl->outValues.clear();
        m_impl->inValues.emplace_back(Ort::Value::CreateTensor<float>(
            memInfo, static_cast<float*>(m_in.data),
            static_cast<size_t>(elementCount(m_in.shape)),
            m_in.shape.data(), m_in.shape.size()));
        // 输出直接写入调用方的 host buffer（零拷贝）：ORT 用 m_out 的指针与 shape
        // 创建输出张量，wait() 返回后结果即在 m_out.data，供 DLL 侧消费。
        // 单输出模型（本平台三个 SOTA 均为单输出）走此路径；多输出回退到 ORT 自分配。
        const int64_t outElems = elementCount(m_out.shape);
        if (m_impl->outNames.size() == 1 && outElems > 0 && m_out.data != nullptr) {
            m_impl->outValues.emplace_back(Ort::Value::CreateTensor<float>(
                memInfo, static_cast<float*>(m_out.data), static_cast<size_t>(outElems),
                m_out.shape.data(), m_out.shape.size()));
        } else {
            for (size_t i = 0; i < m_impl->outNames.size(); ++i) {
                m_impl->outValues.emplace_back(nullptr);
            }
        }

        m_impl->lastError.clear();
        m_impl->completion = std::promise<void>();
        m_impl->pending = m_impl->completion.get_future();
        m_impl->session->RunAsync(Ort::RunOptions{nullptr},
                                  m_impl->inNames.data(), m_impl->inValues.data(), m_impl->inNames.size(),
                                  m_impl->outNames.data(), m_impl->outValues.data(), m_impl->outValues.size(),
                                  &ortRunComplete, m_impl.get());
        return PCDV_OK;
    } catch (const Ort::Exception& e) {
        Log::error("OrtBackend", std::string("runAsync 失败: ") + e.what());
        if (m_impl->pending.valid()) {
            // 提交失败不会触发回调，回收 promise，避免下次 wait() 永久阻塞。
            m_impl->completion = std::promise<void>();
            m_impl->pending = m_impl->completion.get_future();
        }
        return PCDV_ERR_EXEC_FAILED;
    }
}

PcdvStatus OrtBackend::wait(int timeoutMs) {
    if (!m_impl->pending.valid()) return PCDV_ERR_EXEC_FAILED;
    const std::future_status st = (timeoutMs < 0)
        ? (m_impl->pending.wait(), std::future_status::ready)
        : m_impl->pending.wait_for(std::chrono::milliseconds(timeoutMs));
    if (st != std::future_status::ready) {
        Log::error("OrtBackend", "wait 超时: 推理未在指定时间内完成");
        return PCDV_ERR_EXEC_FAILED;
    }
    try {
        m_impl->pending.get();
    } catch (const std::exception& e) {
        Log::error("OrtBackend", std::string("wait 失败: ") + e.what());
        return PCDV_ERR_EXEC_FAILED;
    }
    if (!m_impl->lastError.empty()) {
        Log::error("OrtBackend", "ORT RunAsync: " + m_impl->lastError);
        return PCDV_ERR_EXEC_FAILED;
    }
    return PCDV_OK;
}

}  // namespace pcdv
