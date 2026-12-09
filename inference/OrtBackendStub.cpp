/**
 * OrtBackendStub.cpp — ORT 缺失桩（cmake 未找到 ORT 时编译）。
 * status.ready=false → InferenceManager 回退链跳过；不伪造推理结果（可复现要求）。
 */

#include "OrtBackend.h"

#include <Windows.h>

namespace pcdv {

namespace {
bool ortLibraryPresent() {
    HMODULE h = ::LoadLibraryA("onnxruntime.dll");
    if (!h) return false;
    ::FreeLibrary(h);
    return true;
}
}  // namespace

class OrtBackendImpl {};

OrtBackend::OrtBackend()
    : BackendBase("ort", ReadyPolicy::NeedModelAndLib, ortLibraryPresent(),
                  "ONNX Runtime 库缺失（运行 tools/fetch_deps.ps1 -OnnxRuntime）"),
      m_impl(std::make_unique<OrtBackendImpl>()) {}
OrtBackend::~OrtBackend() = default;

PcdvStatus OrtBackend::loadModel(const ModelSpec&) {
    return PCDV_ERR_BACKEND_UNAVAILABLE;
}
PcdvStatus OrtBackend::runAsync() {
    return PCDV_ERR_BACKEND_UNAVAILABLE;
}
PcdvStatus OrtBackend::wait(int) {
    return PCDV_ERR_BACKEND_UNAVAILABLE;
}

}  // namespace pcdv
