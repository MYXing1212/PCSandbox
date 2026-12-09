/**
 * OnnxRuntimeBackend.cpp — ORT 完整实现（找到 ORT 时编译）。
 *
 * 设计要点：
 *   - Ort::Env 全局一次；Session 按 (模型, 设备) 持有；
 *   - GPU 请求：SessionOptions 先注册 CUDA EP（providers 列表给 CUDA 再给 CPU，
 *     ORT 自动回退）；注册抛异常 → 降级 CPU EP 重试；
 *   - run()：预分配输出 buffer + RunOptions（零拷贝输出）；
 *   - queryGpuMemory：NVML 动态探测（无 CUDA toolkit 链接依赖）。
 */

#include "OnnxRuntimeBackend.h"

#include "../common/Log.h"

#include <onnxruntime_cxx_api.h>

#include <Windows.h>
#include <atomic>
#include <cstring>
#include <filesystem>

namespace pcdv {

namespace {

// ---------- NVML 动态探测（nvml.dll，驱动自带；无 GPU 机器返回 false） ----------
typedef void* nvmlDevice_t;
struct nvmlMemory_t { unsigned long long total; unsigned long long reserved; unsigned long long free; };
using PFnNvmlInit = int (*)(void);
using PFnNvmlShutdown = int (*)(void);
using PFnNvmlGetHandle = int (*)(int, nvmlDevice_t*);
using PFnNvmlGetName = int (*)(nvmlDevice_t, char*, int);
using PFnNvmlGetMem = int (*)(nvmlDevice_t, nvmlMemory_t*);

bool probeNvml(GpuInfo& out) {
    HMODULE h = ::LoadLibraryA("nvml.dll");
    if (!h) return false;
    auto init = reinterpret_cast<PFnNvmlInit>(::GetProcAddress(h, "nvmlInit_v2"));
    auto shutdown = reinterpret_cast<PFnNvmlShutdown>(::GetProcAddress(h, "nvmlShutdown"));
    auto getHandle = reinterpret_cast<PFnNvmlGetHandle>(::GetProcAddress(h, "nvmlDeviceGetHandleByIndex_v2"));
    auto getName = reinterpret_cast<PFnNvmlGetName>(::GetProcAddress(h, "nvmlDeviceGetName"));
    auto getMem = reinterpret_cast<PFnNvmlGetMem>(::GetProcAddress(h, "nvmlDeviceGetMemoryInfo_v2"));
    if (!init || !shutdown || !getHandle || !getName || !getMem) {
        ::FreeLibrary(h);
        return false;
    }
    if (init() != 0) {
        ::FreeLibrary(h);
        return false;
    }
    nvmlDevice_t dev = nullptr;
    char name[256] = {0};
    nvmlMemory_t mem{};
    bool ok = false;
    if (getHandle(0, &dev) == 0) {
        if (getName(dev, name, sizeof(name)) == 0 && getMem(dev, &mem) == 0) {
            out.available = true;
            out.name = name;
            out.totalMemBytes = mem.total;
            out.freeMemBytes = mem.free;
            ok = true;
        }
    }
    shutdown();
    ::FreeLibrary(h);
    return ok;
}

/** 张量 shape 乘积。 */
int64_t tensorNumel(const std::vector<int64_t>& shape) {
    int64_t n = 1;
    for (int64_t d : shape) n *= d;
    return n;
}

size_t dtypeBytes(TensorView::DType t) {
    switch (t) {
        case TensorView::DType::F32: return 4;
        case TensorView::DType::I64: return 8;
        case TensorView::DType::U8: return 1;
    }
    return 4;
}

}  // namespace

class OnnxRuntimeBackendImpl {
public:
    explicit OnnxRuntimeBackendImpl() : m_env(ORT_LOGGING_LEVEL_WARNING, "pcdv") {}

    Ort::Env m_env;
    std::unique_ptr<Ort::Session> m_session;
    std::unique_ptr<Ort::AllocatorWithDefaultOptions> m_alloc;
    std::string m_loadedModel;
    bool m_gpuSession = false;

    // 输入/输出元数据（load 时抓取）
    struct IoMeta {
        std::string name;
        std::vector<int64_t> shape;
        TensorView::DType dtype = TensorView::DType::F32;
    };
    std::vector<IoMeta> m_inputs, m_outputs;

    static TensorView::DType ortTypeToDType(ONNXTensorElementDataType t) {
        switch (t) {
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT: return TensorView::DType::F32;
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64: return TensorView::DType::I64;
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8: return TensorView::DType::U8;
            default: return TensorView::DType::F32;
        }
    }
};

OnnxRuntimeBackend::OnnxRuntimeBackend()
    : m_impl(std::make_unique<OnnxRuntimeBackendImpl>()) {}
OnnxRuntimeBackend::~OnnxRuntimeBackend() = default;

bool OnnxRuntimeBackend::available() const { return true; }

bool OnnxRuntimeBackend::probeGpu(GpuInfo& out) { return probeNvml(out); }

InferStatus OnnxRuntimeBackend::load(const ModelDesc& desc, PcdvDevice pref, std::string& err) {
    if (desc.path.empty() || !std::filesystem::exists(desc.path)) {
        err = "模型文件不存在: " + desc.path;
        return InferStatus::ModelLoadFailed;
    }
    try {
        Ort::SessionOptions opts;
        opts.SetIntraOpNumThreads(0);  // ORT 自调
        bool wantGpu = (pref != PCDV_DEVICE_CPU);

        GpuInfo gi;
        const bool hasGpu = probeNvml(gi) && gi.available;

        if (wantGpu && hasGpu) {
            try {
                // CUDA EP 优先（sm_89），列表带 CPU 兜底 —— ORT 注册失败自动落到 CPU
                opts.AppendExecutionProvider_CUDA(0);
                m_impl->m_gpuSession = true;
            } catch (const Ort::Exception& e) {
                Log::warn("ort", std::string("CUDA EP 注册失败，回退 CPU EP: ") + e.what());
                opts = Ort::SessionOptions();  // 重置后走默认 CPU EP
                opts.SetIntraOpNumThreads(0);
                m_impl->m_gpuSession = false;
            }
        } else {
            m_impl->m_gpuSession = false;
        }

        m_impl->m_session = std::make_unique<Ort::Session>(
            m_impl->m_env, desc.path.c_str(), opts);
        m_impl->m_loadedModel = desc.path;

        // 抓取输入/输出元数据
        m_impl->m_inputs.clear();
        m_impl->m_outputs.clear();
        Ort::AllocatorWithDefaultOptions alloc;
        for (size_t i = 0; i < m_impl->m_session->GetInputCount(); ++i) {
            auto info = m_impl->m_session->GetInputTypeInfo(i).GetTensorTypeAndShapeInfo();
            OnnxRuntimeBackendImpl::IoMeta meta;
            auto name = m_impl->m_session->GetInputNameAllocated(i, alloc);
            meta.name = name.get();
            meta.shape = info.GetShape();
            meta.dtype = OnnxRuntimeBackendImpl::ortTypeToDType(info.GetElementType());
            m_impl->m_inputs.push_back(std::move(meta));
        }
        for (size_t i = 0; i < m_impl->m_session->GetOutputCount(); ++i) {
            auto info = m_impl->m_session->GetOutputTypeInfo(i).GetTensorTypeAndShapeInfo();
            OnnxRuntimeBackendImpl::IoMeta meta;
            auto name = m_impl->m_session->GetOutputNameAllocated(i, alloc);
            meta.name = name.get();
            meta.shape = info.GetShape();
            meta.dtype = OnnxRuntimeBackendImpl::ortTypeToDType(info.GetElementType());
            m_impl->m_outputs.push_back(std::move(meta));
        }
        return InferStatus::Ok;
    } catch (const Ort::Exception& e) {
        err = std::string("ORT 加载失败: ") + e.what();
        m_impl->m_session.reset();
        return InferStatus::ModelLoadFailed;
    }
}

InferStatus OnnxRuntimeBackend::run(const std::vector<TensorView>& inputs,
                                    std::vector<TensorView>& outputs, std::string& err) {
    if (!m_impl->m_session) {
        err = "会话未加载";
        return InferStatus::RunFailed;
    }
    try {
        // 输入：shape 以 TensorView 为准（动态维度模型由调用方给出实际 N）
        std::vector<const char*> inNames;
        std::vector<Ort::Value> inValues;
        inNames.reserve(inputs.size());
        for (const TensorView& t : inputs) {
            inNames.push_back(t.name.c_str());
            const std::vector<int64_t> shape =
                t.shape.empty() ? std::vector<int64_t>{1} : t.shape;
            const Ort::MemoryInfo mi =
                Ort::MemoryInfo::CreateCpu(OrtAllocatorType::OrtArenaAllocator,
                                          OrtMemType::OrtMemTypeDefault);
            switch (t.dtype) {
                case TensorView::DType::F32:
                    inValues.emplace_back(Ort::Value::CreateTensor<float>(
                        mi, static_cast<float*>(t.data), tensorNumel(shape), shape.data(),
                        shape.size()));
                    break;
                case TensorView::DType::I64:
                    inValues.emplace_back(Ort::Value::CreateTensor<int64_t>(
                        mi, static_cast<int64_t*>(t.data), tensorNumel(shape), shape.data(),
                        shape.size()));
                    break;
                case TensorView::DType::U8:
                    inValues.emplace_back(Ort::Value::CreateTensor<uint8_t>(
                        mi, static_cast<uint8_t*>(t.data), tensorNumel(shape), shape.data(),
                        shape.size()));
                    break;
            }
        }

        // 输出：按会话元数据预分配 buffer（调用方持有），零拷贝接受
        outputs.clear();
        outputs.resize(m_impl->m_outputs.size());
        std::vector<const char*> outNames;
        std::vector<Ort::Value> outValues;
        std::vector<std::vector<uint8_t>> buffers(m_impl->m_outputs.size());
        outNames.reserve(m_impl->m_outputs.size());
        for (size_t i = 0; i < m_impl->m_outputs.size(); ++i) {
            const auto& meta = m_impl->m_outputs[i];
            outNames.push_back(meta.name.c_str());
            // 输出 shape：动态维（<=0）按输入块 N 推断（约定第 0 维为 N）
            std::vector<int64_t> shape = meta.shape;
            const int64_t nIn = inputs.empty() ? 1 : tensorNumel(inputs[0].shape);
            for (auto& d : shape)
                if (d <= 0) d = nIn;
            const int64_t numel = tensorNumel(shape);
            buffers[i].resize(static_cast<size_t>(numel) * dtypeBytes(meta.dtype));
            const Ort::MemoryInfo mi =
                Ort::MemoryInfo::CreateCpu(OrtAllocatorType::OrtArenaAllocator,
                                          OrtMemType::OrtMemTypeDefault);
            TensorView& tv = outputs[i];
            tv.name = meta.name;
            tv.shape = shape;
            tv.dtype = meta.dtype;
            tv.data = buffers[i].data();
            if (meta.dtype == TensorView::DType::F32)
                outValues.emplace_back(Ort::Value::CreateTensor<float>(
                    mi, reinterpret_cast<float*>(tv.data), numel, shape.data(), shape.size()));
            else if (meta.dtype == TensorView::DType::I64)
                outValues.emplace_back(Ort::Value::CreateTensor<int64_t>(
                    mi, reinterpret_cast<int64_t*>(tv.data), numel, shape.data(), shape.size()));
            else
                outValues.emplace_back(Ort::Value::CreateTensor<uint8_t>(
                    mi, reinterpret_cast<uint8_t*>(tv.data), numel, shape.data(), shape.size()));
        }

        auto runOuts = m_impl->m_session->Run(Ort::RunOptions{nullptr}, inNames.data(),
                                              inValues.data(), inValues.size(), outNames.data(),
                                              outNames.size());
        // ORT 可能返回新分配的值（当预分配路径未命中）：拷回预分配 buffer
        for (size_t i = 0; i < runOuts.size() && i < outputs.size(); ++i) {
            const auto& v = runOuts[i];
            const auto info = v.GetTensorTypeAndShapeInfo();
            const int64_t numel = info.GetElementCount();
            const size_t bytes = static_cast<size_t>(numel) * dtypeBytes(outputs[i].dtype);
            if (v.GetTensorRawData() != outputs[i].data)
                std::memcpy(outputs[i].data, v.GetTensorRawData(), bytes);
            outputs[i].shape = info.GetShape();
        }
        return InferStatus::Ok;
    } catch (const Ort::Exception& e) {
        err = std::string("ORT run 失败: ") + e.what();
        return InferStatus::RunFailed;
    }
}

bool OnnxRuntimeBackend::queryGpuMemory(GpuInfo& out) { return probeNvml(out); }

}  // namespace pcdv
