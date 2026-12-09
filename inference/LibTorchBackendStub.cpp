/**
 * LibTorchBackendStub.cpp — LibTorch 缺失桩（cmake 未找到 LibTorch 时编译）。
 */

#include "LibTorchBackend.h"

#include <Windows.h>

namespace pcdv {

namespace {
bool torchLibraryPresent() {
    // torch_cpu.dll / torch_cuda.dll 任一存在即可（惰性加载语义）
    for (const char* dll : {"torch_cpu.dll", "torch_cuda.dll"}) {
        if (HMODULE h = ::LoadLibraryA(dll)) { ::FreeLibrary(h); return true; }
    }
    return false;
}
}  // namespace

class LibTorchBackendImpl {};

LibTorchBackend::LibTorchBackend()
    : BackendBase("torch", ReadyPolicy::NeedModelAndLib, torchLibraryPresent(),
                  "LibTorch 库缺失（运行 tools/fetch_deps.ps1 -LibTorch）"),
      m_impl(std::make_unique<LibTorchBackendImpl>()) {}
LibTorchBackend::~LibTorchBackend() = default;

PcdvStatus LibTorchBackend::loadModel(const ModelSpec&) {
    return PCDV_ERR_BACKEND_UNAVAILABLE;
}
PcdvStatus LibTorchBackend::runAsync() {
    return PCDV_ERR_BACKEND_UNAVAILABLE;
}
PcdvStatus LibTorchBackend::wait(int) {
    return PCDV_ERR_BACKEND_UNAVAILABLE;
}

}  // namespace pcdv
