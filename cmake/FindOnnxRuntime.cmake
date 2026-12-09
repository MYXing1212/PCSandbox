# FindOnnxRuntime.cmake — PCDV ONNX Runtime 探测（external/ 优先，系统兜底）
#
# 结果变量：
#   PCDV_ONNXRUNTIME_FOUND  / PCDV_ONNXRUNTIME_INCLUDE / PCDV_ONNXRUNTIME_LIB
#   PCDV_ONNXRUNTIME_DLL_DIR（运行时 DLL 部署用）
#
# 兼容两种落盘布局：
#   1) 官方 release zip（fetch_deps.ps1 约定）：
#      external/onnxruntime/onnxruntime-win-x64-gpu-1.20.1/{include,lib}
#   2) NuGet 原生包 Microsoft.ML.OnnxRuntime.Gpu.Windows：
#      external/onnxruntime/onnxruntime-win-x64-gpu-1.20.1/
#        buildTransitive/native/include/*.h
#        runtimes/win-x64/native/onnxruntime.lib + *.dll
# 任一布局都不存在时走系统 find_package；再不存在则 PCDV_ONNXRUNTIME_FOUND=OFF，
# inference/CMakeLists.txt 据此编 OrtBackendStub.cpp（降级契约不变）。

set(PCDV_ONNXRUNTIME_FOUND OFF)

function(_pcdv_try_ort_root root)
    set(_inc_dir "")
    foreach(_cand
            "${root}/include/onnxruntime"
            "${root}/buildTransitive/native/include"
            "${root}/build/native/include/onnxruntime"
            "${root}/build/native/include"
            "${root}/include")
        if(EXISTS "${_cand}/onnxruntime_cxx_api.h")
            set(_inc_dir "${_cand}")
            break()
        endif()
    endforeach()
    if(NOT _inc_dir)
        return()
    endif()

    set(_lib_file "")
    foreach(_cand
            "${root}/lib/onnxruntime.lib"
            "${root}/runtimes/win-x64/native/onnxruntime.lib"
            "${root}/build/native/lib/onnxruntime.lib")
        if(EXISTS "${_cand}")
            set(_lib_file "${_cand}")
            break()
        endif()
    endforeach()
    if(NOT _lib_file)
        return()
    endif()

    get_filename_component(_dll_dir "${_lib_file}" DIRECTORY)
    set(PCDV_ONNXRUNTIME_FOUND ON PARENT_SCOPE)
    set(PCDV_ONNXRUNTIME_INCLUDE "${_inc_dir}" PARENT_SCOPE)
    set(PCDV_ONNXRUNTIME_LIB "${_lib_file}" PARENT_SCOPE)
    set(PCDV_ONNXRUNTIME_DLL_DIR "${_dll_dir}" PARENT_SCOPE)
    message(STATUS "PCDV: ONNX Runtime 已找到 -> ${root}（include=${_inc_dir}; lib=${_lib_file}）")
endfunction()

# 1) external/ 下的 GPU 包（含 CUDA EP）
file(GLOB _pcdv_ort_gpu_dirs "${PCDV_EXTERNAL_DIR}/onnxruntime/onnxruntime-win-x64-gpu-*")
list(SORT _pcdv_ort_gpu_dirs ORDER DESCENDING)
foreach(_root IN LISTS _pcdv_ort_gpu_dirs)
    if(NOT PCDV_ONNXRUNTIME_FOUND)
        _pcdv_try_ort_root("${_root}")
    endif()
endforeach()

# 2) external/ 下的 CPU 包
if(NOT PCDV_ONNXRUNTIME_FOUND)
    file(GLOB _pcdv_ort_cpu_dirs "${PCDV_EXTERNAL_DIR}/onnxruntime/onnxruntime-win-x64-*")
    list(FILTER _pcdv_ort_cpu_dirs EXCLUDE REGEX "gpu")
    list(SORT _pcdv_ort_cpu_dirs ORDER DESCENDING)
    foreach(_root IN LISTS _pcdv_ort_cpu_dirs)
        if(NOT PCDV_ONNXRUNTIME_FOUND)
            _pcdv_try_ort_root("${_root}")
        endif()
    endforeach()
endif()

# 3) 系统安装（onnxruntime cmake 包）兜底
if(NOT PCDV_ONNXRUNTIME_FOUND)
    find_package(onnxruntime QUIET CONFIG)
    if(onnxruntime_FOUND)
        set(PCDV_ONNXRUNTIME_FOUND ON)
        set(PCDV_ONNXRUNTIME_INCLUDE "")
        set(PCDV_ONNXRUNTIME_LIB "")
        set(PCDV_ONNXRUNTIME_DLL_DIR "")
        message(STATUS "PCDV: ONNX Runtime（系统 find_package）已找到")
    else()
        message(STATUS "PCDV: ONNX Runtime 未找到 —— 推理后端将编译为缺失桩（运行时 selftest 报告缺失）；"
            "运行 tools/fetch_deps.ps1 -OnnxRuntime 获取")
    endif()
endif()
