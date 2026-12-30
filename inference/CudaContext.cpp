/**
 * CudaContext.cpp — 动态加载 cudart/nvml 实现单例主 stream + GPU 探测 + 显存池。
 * 无 CUDA 机器全部 API 走空实现，CPU-only 构建可编译、全功能可用（AC-11）。
 */

#include "CudaContext.h"

#include "../common/Log.h"

#include <Windows.h>

#include <algorithm>

namespace pcdv {

namespace {

// ---------- NVML（驱动自带，用于设备名/显存；无 GPU 返回 false） ----------
typedef void* nvmlDevice_t;
struct NvmlMem { unsigned long long total, reserved, free; };
using PFnInit = int (*)();
using PFnShutdown = int (*)();
using PFnHandle = int (*)(int, nvmlDevice_t*);
using PFnName = int (*)(nvmlDevice_t, char*, int);
using PFnMem = int (*)(nvmlDevice_t, NvmlMem*);

bool probeNvml(GpuInfo& out) {
    HMODULE h = ::LoadLibraryA("nvml.dll");
    if (!h) return false;
    auto init = reinterpret_cast<PFnInit>(::GetProcAddress(h, "nvmlInit_v2"));
    auto shutdown = reinterpret_cast<PFnShutdown>(::GetProcAddress(h, "nvmlShutdown"));
    auto handle = reinterpret_cast<PFnHandle>(::GetProcAddress(h, "nvmlDeviceGetHandleByIndex_v2"));
    auto name = reinterpret_cast<PFnName>(::GetProcAddress(h, "nvmlDeviceGetName"));
    auto mem = reinterpret_cast<PFnMem>(::GetProcAddress(h, "nvmlDeviceGetMemoryInfo_v2"));
    if (!init || !shutdown || !handle || !name || !mem) { ::FreeLibrary(h); return false; }
    if (init() != 0) { ::FreeLibrary(h); return false; }
    bool ok = false;
    nvmlDevice_t dev = nullptr;
    char buf[256] = {0};
    NvmlMem m{};
    if (handle(0, &dev) == 0 && name(dev, buf, sizeof(buf)) == 0 && mem(dev, &m) == 0) {
        out.available = true;
        out.name = buf;
        out.totalMemBytes = m.total;
        out.freeMemBytes = m.free;
        ok = true;
    }
    shutdown();
    ::FreeLibrary(h);
    return ok;
}

// ---------- cudart（CUDA Runtime，动态加载；用于 main stream / 显存池） ----------
using PFnMemGetInfo = int (*)(size_t*, size_t*);
using PFnStreamCreate = int (*)(void**, int);
using PFnMalloc = int (*)(void**, size_t);
using PFnFree = int (*)(void*);

HMODULE loadCudart() {
    // CUDA 12.x 运行时 DLL；按版本从新到旧尝试。
    static const char* kNames[] = {"cudart64_12.dll", "cudart64_11.dll", "cudart64_110.dll"};
    for (const char* n : kNames) {
        if (HMODULE h = ::LoadLibraryA(n)) return h;
    }
    return nullptr;
}

}  // namespace

CudaContext& CudaContext::instance() {
    static CudaContext ctx;
    return ctx;
}

CudaContext::~CudaContext() {
    releaseDeviceBuffer();
}

GpuInfo CudaContext::probeGpu() const {
    GpuInfo gi;
    probeNvml(gi);
    return gi;
}

bool CudaContext::queryGpuMemory(GpuInfo& out) const {
    GpuInfo gi = probeGpu();  // NVML 优先，毫秒级，1Hz 轮询足够
    if (gi.available) { out = gi; return true; }
    HMODULE h = loadCudart();
    if (!h) return false;
    auto memGetInfo = reinterpret_cast<PFnMemGetInfo>(::GetProcAddress(h, "cudaMemGetInfo"));
    if (!memGetInfo) { ::FreeLibrary(h); return false; }
    size_t freeB = 0, totalB = 0;
    const bool ok = memGetInfo(&freeB, &totalB) == 0;
    if (ok) {
        out.available = true;
        out.totalMemBytes = totalB;
        out.freeMemBytes = freeB;
    }
    ::FreeLibrary(h);
    return ok;
}

PcdvStream CudaContext::mainStream() {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (m_streamTried) return m_stream;
    m_streamTried = true;
    HMODULE h = loadCudart();
    if (!h) return nullptr;  // CPU-only：nullptr stream，后端走 host 路径
    auto create = reinterpret_cast<PFnStreamCreate>(::GetProcAddress(h, "cudaStreamCreateWithFlags"));
    void* s = nullptr;
    if (create && create(&s, 1 /* cudaStreamNonBlocking */) == 0) {
        m_stream = s;
        Log::info("CudaContext", "单例主 CUDA stream 已创建（non-blocking）");
    }
    return m_stream;
}

void* CudaContext::deviceBuffer(size_t bytes) {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (bytes == 0) return m_buffer;
    if (m_buffer && m_bufferBytes >= bytes) return m_buffer;
    HMODULE h = loadCudart();
    if (!h) return nullptr;
    auto mallocFn = reinterpret_cast<PFnMalloc>(::GetProcAddress(h, "cudaMalloc"));
    auto freeFn = reinterpret_cast<PFnFree>(::GetProcAddress(h, "cudaFree"));
    if (!mallocFn || !freeFn) { ::FreeLibrary(h); return nullptr; }
    if (m_buffer) freeFn(m_buffer);
    void* p = nullptr;
    if (mallocFn(&p, bytes) != 0) { ::FreeLibrary(h); return nullptr; }
    m_buffer = p;
    m_bufferBytes = bytes;
    Log::info("CudaContext", "共享 device buffer 扩容至 " +
                                 std::to_string(bytes / (1024ull * 1024ull)) + "MB");
    return m_buffer;
}

void CudaContext::releaseDeviceBuffer() {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (!m_buffer) return;
    HMODULE h = loadCudart();
    if (h) {
        auto freeFn = reinterpret_cast<PFnFree>(::GetProcAddress(h, "cudaFree"));
        if (freeFn) freeFn(m_buffer);
        ::FreeLibrary(h);
    }
    m_buffer = nullptr;
    m_bufferBytes = 0;
}

}  // namespace pcdv
