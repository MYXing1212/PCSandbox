# FindLibTorch.cmake — PCDV LibTorch（兜底推理后端）探测，惰性使用
#
# 结果变量：
#   PCDV_LIBTORCH_FOUND / PCDV_LIBTORCH_INCLUDE / PCDV_LIBTORCH_LIBDIR
#
# 约定目录布局（fetch_deps.ps1 落盘）：
#   external/libtorch/libtorch-win-shared-with-deps-2.6.0+cu126/{include,lib}

set(PCDV_LIBTORCH_FOUND OFF)

file(GLOB _pcdv_torch_dirs "${PCDV_EXTERNAL_DIR}/libtorch/libtorch-win-shared-with-deps-*")
list(SORT _pcdv_torch_dirs ORDER DESCENDING)

foreach(_root IN LISTS _pcdv_torch_dirs)
    if(EXISTS "${_root}/include/torch/script.h" AND EXISTS "${_root}/lib/torch.lib")
        set(PCDV_LIBTORCH_FOUND ON)
        set(PCDV_LIBTORCH_ROOT "${_root}" CACHE INTERNAL "")
        set(PCDV_LIBTORCH_INCLUDE "${_root}/include" CACHE INTERNAL "")
        set(PCDV_LIBTORCH_INCLUDE2 "${_root}/include/torch/csrc/api/include" CACHE INTERNAL "")
        set(PCDV_LIBTORCH_LIBDIR "${_root}/lib" CACHE INTERNAL "")
        # LibTorch Windows 包把 DLL 与导入库都放在 lib/（bin/ 只有 protoc.exe）
        set(PCDV_LIBTORCH_DLL_DIR "${_root}/lib" CACHE INTERNAL "")
        message(STATUS "PCDV: LibTorch 已找到 -> ${_root}")
        break()
    endif()
endforeach()

if(NOT PCDV_LIBTORCH_FOUND)
    find_package(Torch QUIET HINTS "${PCDV_EXTERNAL_DIR}/libtorch")
    if(Torch_FOUND)
        set(PCDV_LIBTORCH_FOUND ON)
        set(PCDV_LIBTORCH_INCLUDE "" CACHE INTERNAL "")
        set(PCDV_LIBTORCH_LIBDIR "" CACHE INTERNAL "")
        message(STATUS "PCDV: LibTorch（系统 find_package）已找到")
    else()
        message(STATUS "PCDV: LibTorch 未找到 —— 兜底后端编译为缺失桩；"
            "运行 tools/fetch_deps.ps1 -LibTorch 获取")
    endif()
endif()
