/**
 * Open3dMlBackendStub.cpp — Open3D 缺失桩（未找到 Open3D.dll / open3d_torch_ops.dll 时编译）。
 * status.reason 追加 Windows TF ops 不支持提示（AC-09），不伪造推理结果。
 */

#include "Open3dMlBackend.h"

#include <Windows.h>

namespace pcdv {

namespace {
bool open3dLibrariesPresent() {
    // 硬条件（BACKEND_STATUS §3.4）：Open3D.dll + open3d_torch_ops.dll 均在
    HMODULE a = ::LoadLibraryA("Open3D.dll");
    HMODULE b = ::LoadLibraryA("open3d_torch_ops.dll");
    const bool ok = (a && b);
    if (a) ::FreeLibrary(a);
    if (b) ::FreeLibrary(b);
    return ok;
}
}  // namespace

class Open3dMlBackendImpl {};

Open3dMlBackend::Open3dMlBackend()
    : BackendBase("open3d", ReadyPolicy::NeedOpsDll, open3dLibrariesPresent(),
                  "Open3D-ML 算子产物 open3d_torch_ops.dll 缺失（MVP 源码编译 BUILD_PYTORCH_OPS=ON）",
                  "Windows 不支持 TensorFlow ops，仅 PyTorch ops 可用"),
      m_impl(std::make_unique<Open3dMlBackendImpl>()) {}
Open3dMlBackend::~Open3dMlBackend() = default;

PcdvStatus Open3dMlBackend::loadModel(const ModelSpec&) {
    return PCDV_ERR_BACKEND_UNAVAILABLE;
}
PcdvStatus Open3dMlBackend::runAsync() {
    return PCDV_ERR_BACKEND_UNAVAILABLE;
}
PcdvStatus Open3dMlBackend::wait(int) {
    return PCDV_ERR_BACKEND_UNAVAILABLE;
}

}  // namespace pcdv
