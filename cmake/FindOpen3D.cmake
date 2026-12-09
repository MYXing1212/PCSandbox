# FindOpen3D.cmake — PCDV Open3D 0.19 C++ 探测（external/ 优先，系统兜底）
#
# 结果变量：
#   PCDV_OPEN3D_FOUND / PCDV_OPEN3D_INCLUDE / PCDV_OPEN3D_LIB
#   PCDV_OPEN3D_DLL_DIR
#
# 约定目录布局（fetch_deps.ps1 落盘）：
#   external/Open3D/open3d-0.19.0/{include,bin,lib}

set(PCDV_OPEN3D_FOUND OFF)

function(_pcdv_try_o3d_root root)
    if(NOT EXISTS "${root}/include/Open3D/Open3D.h" AND NOT EXISTS "${root}/include/Open3D.h")
        return()
    endif()
    file(GLOB _o3d_libs
        "${root}/lib/Open3D.lib"
        "${root}/lib/open3d.lib"
        "${root}/bin/Open3D.lib")
    if(NOT _o3d_libs)
        return()
    endif()
    set(PCDV_OPEN3D_FOUND ON PARENT_SCOPE)
    set(PCDV_OPEN3D_INCLUDE "${root}/include" PARENT_SCOPE)
    set(PCDV_OPEN3D_LIB "${_o3d_libs}" PARENT_SCOPE)
    if(EXISTS "${root}/bin")
        set(PCDV_OPEN3D_DLL_DIR "${root}/bin" PARENT_SCOPE)
    else()
        set(PCDV_OPEN3D_DLL_DIR "${root}/lib" PARENT_SCOPE)
    endif()
    message(STATUS "PCDV: Open3D 已找到 -> ${root}")
endfunction()

file(GLOB _pcdv_o3d_dirs "${PCDV_EXTERNAL_DIR}/Open3D/open3d-*")
list(SORT _pcdv_o3d_dirs ORDER DESCENDING)
foreach(_root IN LISTS _pcdv_o3d_dirs)
    if(NOT PCDV_OPEN3D_FOUND)
        _pcdv_try_o3d_root("${_root}")
    endif()
endforeach()

if(NOT PCDV_OPEN3D_FOUND)
    # CONFIG 模式回退（Open3D 官方以 CMake config 包分发；MODULE 模式已在上面执行）
    find_package(Open3D QUIET CONFIG HINTS "${PCDV_EXTERNAL_DIR}/Open3D")
    if(Open3D_FOUND)
        set(PCDV_OPEN3D_FOUND ON)
        message(STATUS "PCDV: Open3D ${Open3D_VERSION}（系统 config 包）已找到")
    endif()
endif()
