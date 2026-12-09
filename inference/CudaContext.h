#pragma once

/**
 * CudaContext.h — 四后端共享的单例主 CUDA stream + GPU 探测 + 显存池（§5.3/§5.3.1）。
 *
 * 设计要点：
 *   - 单例 non-blocking 主 stream，四后端推理与前后处理 kernel 串行保序；
 *   - 动态加载 cudart/nvml（LoadLibrary + GetProcAddress），无 CUDA 头文件硬依赖——
 *     CPU-only 构建照常编译，探测失败即 available=false；
 *   - 共享 device buffer：cudaMalloc 一次、四后端 bind 复用同一指针（TensorView 零拷贝）；
 *   - 剩余显存 < 2GB 时 ChunkedRunner 自动减半 BLOCK（AC-14）。
 */

#include "IInferenceBackend.h"

#include <cstddef>
#include <mutex>

namespace pcdv {

class CudaContext {
public:
    static CudaContext& instance();

    /** GPU 探测（NVML 动态；无 CUDA 返回 available=false）。 */
    GpuInfo probeGpu() const;

    /** 剩余显存查询（cudaMemGetInfo 动态；无 CUDA 返回 false）。 */
    bool queryGpuMemory(GpuInfo& out) const;

    /** 单例主 stream（cudaStreamNonBlocking）；无 CUDA 返回 nullptr。 */
    PcdvStream mainStream();

    /**
     * 取得/扩容共享 device buffer（至少 bytes 字节）。
     * 四后端共用同一指针，bind 时零拷贝；无 CUDA 时返回 nullptr（CPU 路径用 pinned host）。
     */
    void* deviceBuffer(size_t bytes);

    /** 释放共享 device buffer（程序退出或模型切换时）。 */
    void releaseDeviceBuffer();

    CudaContext(const CudaContext&) = delete;
    CudaContext& operator=(const CudaContext&) = delete;

private:
    CudaContext() = default;
    ~CudaContext();

    mutable std::mutex m_mutex;
    PcdvStream m_stream = nullptr;
    void* m_buffer = nullptr;
    size_t m_bufferBytes = 0;
    bool m_streamTried = false;
};

}  // namespace pcdv
