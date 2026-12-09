/**
 * TensorRTBackendStub.cpp — TensorRT 缺失桩（未找到 nvinfer.dll / ORT TRT EP 时编译）。
 */

#include "TensorRTBackend.h"

#include <Windows.h>

namespace pcdv {

namespace {
bool trtLibraryPresent() {
    if (HMODULE h = ::LoadLibraryA("nvinfer.dll")) { ::FreeLibrary(h); return true; }
    return false;
}
}  // namespace

class TensorRTBackendImpl {};

TensorRTBackend::TensorRTBackend()
    : BackendBase("trt", ReadyPolicy::NeedEngineCuda, trtLibraryPresent(),
                  "TensorRT 库缺失（nvinfer.dll）"),
      m_impl(std::make_unique<TensorRTBackendImpl>()) {}
TensorRTBackend::~TensorRTBackend() = default;

PcdvStatus TensorRTBackend::loadModel(const ModelSpec&) {
    return PCDV_ERR_BACKEND_UNAVAILABLE;
}
PcdvStatus TensorRTBackend::runAsync() {
    return PCDV_ERR_BACKEND_UNAVAILABLE;
}
PcdvStatus TensorRTBackend::wait(int) {
    return PCDV_ERR_BACKEND_UNAVAILABLE;
}

}  // namespace pcdv
