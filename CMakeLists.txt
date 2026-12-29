# 最低版本对齐用户交付环境（D:/InstallPack/cmake-3.23.0）。
# 全仓未使用 3.24+ 特性：仅 SYSTEM PUBLIC(3.1+)、$<TARGET_FILE_DIR>(2.8.12+)、
# FindCUDAToolkit(3.17+)、gtest_discover_tests(3.10+)，故 3.23 足够。
cmake_minimum_required(VERSION 3.23)

project(pcdv
    VERSION 0.1.0
    DESCRIPTION "PCDV / 鉴云 CloudSentry — 点云深度学习算法验证平台"
    LANGUAGES CXX)

# ============================== 全局约定 ==============================
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS OFF)   # §11.1 DLL 只经 .def 精确导出
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    # 多进程编译 + UTF-8 源码（无 BOM 中文注释）
    add_compile_options(/MP /utf-8 /W3 /permissive- /Zc:__cplusplus)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
endif()

set(PCDV_ROOT ${CMAKE_CURRENT_SOURCE_DIR} CACHE INTERNAL "仓库根")
set(PCDV_OUTPUT_DIR ${PCDV_ROOT}/out CACHE PATH "构建/安装输出根（必须 E 盘）")

if(PCDV_OUTPUT_DIR MATCHES "^[Cc]:")
    message(WARNING "PCDV_OUTPUT_DIR 指向 C 盘：${PCDV_OUTPUT_DIR} —— 本机 C 盘空间紧张，建议改到 E 盘")
endif()

# ============================== 依赖路径 ==============================
# TubeInspectSimu 3rdparty 复用（eigen/glm/spdlog/rapidjson/SARibbon/OpenCV/googletest）
set(PCDV_TUBEINSPECT_3RDPARTY "E:/Hexagon/TubeInspectSimu/3rdparty" CACHE PATH
    "TubeInspectSimu 3rdparty 目录（可复用的轻量依赖来源）")
# 官方预编译重依赖落盘目录（fetch_deps.ps1 管理，不入 git）
set(PCDV_EXTERNAL_DIR "${PCDV_ROOT}/external" CACHE PATH
    "重依赖（ORT/LibTorch/Open3D/OpenCV）解压目录")
# 模型仓库根
set(PCDV_MODEL_DIR "${PCDV_ROOT}/models" CACHE PATH "模型仓库根 models/")

list(APPEND CMAKE_MODULE_PATH "${PCDV_ROOT}/cmake")

# 选项
option(PCDV_WITH_CUDA        "启用 CUDA LOD 建树加速目标（无 CUDA 自动跳过）" ON)
option(PCDV_BUILD_TESTS      "构建 gtest 测试套件" ON)
option(PCDV_BUILD_APP        "构建主程序 pcdv_app（需要 Qt 6.5.3 开发库）" ON)
option(PCDV_BUILD_ALGO_DLLS  "构建算法 DLL（去噪/配准/缺陷/测量；推理后端缺失时以桩后端降级构建）" ON)
# 训练管道属 PRD P1，MVP 默认不构建；目录缺失时由下方 EXISTS 守卫跳过。
option(PCDV_BUILD_TRAINING   "Build training pipeline (P1)" OFF)

# ============================== 轻量依赖（本仓库 3rdparty 优先，TubeInspectSimu 兜底） ==============================
# pcdv_dep(<name> <subdir-with-headers>)：探测复用逻辑——先本仓库 3rdparty/，再 TubeInspectSimu 3rdparty/
set(TIS3R ${PCDV_TUBEINSPECT_3RDPARTY})
function(pcdv_dep name subdir)
    if(EXISTS "${PCDV_ROOT}/3rdparty/${name}/${subdir}")
        set(PCDV_DEP_${name}_ROOT "${PCDV_ROOT}/3rdparty/${name}" CACHE INTERNAL "")
    elseif(EXISTS "${TIS3R}/${name}/${subdir}")
        set(PCDV_DEP_${name}_ROOT "${TIS3R}/${name}" CACHE INTERNAL "")
    else()
        message(FATAL_ERROR "依赖 ${name} 未找到（先查 3rdparty/${name}，再查 ${TIS3R}/${name}）")
    endif()
endfunction()

pcdv_dep(eigen     Eigen)
pcdv_dep(glm       glm)
pcdv_dep(spdlog    include)
pcdv_dep(rapidjson include)
pcdv_dep(SARibbon  include)

set(PCDV_EIGEN_INCLUDE     "${PCDV_DEP_eigen_ROOT}" CACHE INTERNAL "")
set(PCDV_GLM_INCLUDE       "${PCDV_DEP_glm_ROOT}" CACHE INTERNAL "")
set(PCDV_SPDLOG_INCLUDE    "${PCDV_DEP_spdlog_ROOT}/include" CACHE INTERNAL "")
set(PCDV_RAPIDJSON_INCLUDE "${PCDV_DEP_rapidjson_ROOT}/include" CACHE INTERNAL "")
set(PCDV_SARIBBON_DIR      "${PCDV_DEP_SARibbon_ROOT}" CACHE INTERNAL "")

# spdlog 以 header-only 方式使用（避免与 TubeInspectSimu 编译库版本耦合）
add_compile_definitions(SPDLOG_HEADER_ONLY SPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_INFO)

# ============================== Qt 6.5.3 ==============================
find_package(Qt6 QUIET COMPONENTS Core Gui Widgets OpenGL OpenGLWidgets)
if(Qt6_FOUND)
    message(STATUS "PCDV: Qt6 ${Qt6Core_VERSION} 已找到 -> ${Qt6_DIR}")
    set(PCDV_HAVE_QT ON)
else()
    set(PCDV_HAVE_QT OFF)
    message(WARNING "PCDV: 未找到 Qt6 —— app/renderer/测试目标将被跳过。"
        "请安装 Qt 6.5.3 msvc2019_64（建议 E 盘，CMAKE_PREFIX_PATH 指向其 cmake 目录），"
        "或运行 tools/fetch_deps.ps1 -Qt 用 aqtinstall 安装。")
endif()

# ============================== OpenCV（优先复用 4.12 world） ==============================
set(PCDV_OPENCV_FOUND OFF)
if(EXISTS "${TIS3R}/OpenCV/lib/opencv_world4120.lib")
    set(PCDV_OPENCV_FOUND ON)
    set(PCDV_OPENCV_INCLUDE "${TIS3R}/OpenCV/include" CACHE INTERNAL "")
    set(PCDV_OPENCV_LIB "${TIS3R}/OpenCV/lib/opencv_world4120.lib" CACHE INTERNAL "")
    set(PCDV_OPENCV_DLL "${TIS3R}/OpenCV/opencv_world4120.dll" CACHE INTERNAL "")
    message(STATUS "PCDV: 复用 OpenCV world4120（TubeInspectSimu）")
else()
    find_package(OpenCV QUIET COMPONENTS core imgproc imgcodecs)
    if(OpenCV_FOUND)
        set(PCDV_OPENCV_FOUND ON)
        set(PCDV_OPENCV_INCLUDE "${OpenCV_INCLUDE_DIRS}" CACHE INTERNAL "")
        set(PCDV_OPENCV_LIB "" CACHE INTERNAL "")
        message(STATUS "PCDV: OpenCV ${OpenCV_VERSION} 已找到")
    endif()
endif()

# ============================== Open3D（重依赖，可选） ==============================
# 先查本仓库 external/Open3D（fetch_deps.ps1 落盘），再查系统安装
find_package(Open3D QUIET HINTS "${PCDV_EXTERNAL_DIR}/Open3D/lib/cmake" "${PCDV_EXTERNAL_DIR}/Open3D/CMake")
set(PCDV_OPEN3D_FOUND OFF)
if(Open3D_FOUND)
    set(PCDV_OPEN3D_FOUND ON)
    message(STATUS "PCDV: Open3D ${Open3D_VERSION} 已找到（LAS/E57 读入可用）")
else()
    message(STATUS "PCDV: Open3D 未安装 —— LAS/E57 读入不可用（PLY/PCD 由自研 IO 覆盖）；"
        "运行 tools/fetch_deps.ps1 -Open3D 获取")
endif()

# ============================== ONNX Runtime（主推理后端；缺失则编桩） ==============================
include(${PCDV_ROOT}/cmake/FindOnnxRuntime.cmake)

# ============================== LibTorch（兜底后端；缺失则编桩） ==============================
# 可选禁用：不链接 LibTorch 导入库（编为缺失桩），避免 exe 加载 c10/torch_cpu 等 1.1GB DLL；
# 适用于磁盘紧张或只用 ORT 的部署环境（-DPCDV_DISABLE_LIBTORCH=ON）。
option(PCDV_DISABLE_LIBTORCH "禁用 LibTorch 后端（编译为缺失桩，仅保留 ORT/TensorRT/Open3D）" OFF)
if(PCDV_DISABLE_LIBTORCH)
    set(PCDV_LIBTORCH_FOUND OFF)
    message(STATUS "PCDV: LibTorch 已按 PCDV_DISABLE_LIBTORCH=ON 禁用（编桩）")
else()
    include(${PCDV_ROOT}/cmake/FindLibTorch.cmake)
endif()

# ============================== CUDA（完全可选） ==============================
set(PCDV_CUDA_FOUND OFF)
if(PCDV_WITH_CUDA)
    find_package(CUDAToolkit QUIET)
    if(CUDAToolkit_FOUND)
        set(PCDV_CUDA_FOUND ON)
        # 已知坑（Spec §11）：4070 Ti SUPER = sm_89；原工程仅 sm_75/86 会报 no kernel image。
        # gencode 强制含 compute_89/sm_89（CUDA 12.6 主线，向下兼容 12.8）。
        set(CMAKE_CUDA_FLAGS "${CMAKE_CUDA_FLAGS} -gencode=arch=compute_86,code=sm_86 -gencode=arch=compute_89,code=sm_89")
        message(STATUS "PCDV: CUDA Toolkit ${CUDAToolkit_VERSION} 已找到（gencode 86;89 含 sm_89）")
    else()
        message(STATUS "PCDV: CUDA Toolkit 未找到 —— CPU-only 构建（std::execution::par 建树）")
    endif()
endif()

# TensorRT 探测（ORT TRT EP 或 nvinfer.dll；缺失时 TensorRTBackend 编桩）
set(PCDV_TENSORRT_FOUND OFF)
if(EXISTS "${PCDV_EXTERNAL_DIR}/TensorRT/lib/nvinfer.lib" OR
   EXISTS "${PCDV_EXTERNAL_DIR}/TensorRT/lib/nvinfer.dll")
    set(PCDV_TENSORRT_FOUND ON)
    message(STATUS "PCDV: TensorRT 已找到（external/TensorRT/）")
endif()

# Open3D PyTorch ops 产物（BACKEND_STATUS §3.4 硬条件）
set(PCDV_OPEN3D_TORCH_OPS_FOUND OFF)
if(EXISTS "${PCDV_EXTERNAL_DIR}/Open3D/open3d_torch_ops.dll" OR
   EXISTS "${PCDV_EXTERNAL_DIR}/Open3D/bin/open3d_torch_ops.dll")
    set(PCDV_OPEN3D_TORCH_OPS_FOUND ON)
    message(STATUS "PCDV: open3d_torch_ops.dll 已找到")
endif()

# ============================== 输出布局（必须在 add_subdirectory 之前，子目标创建时即捕获） ==============================
set(PCDV_INSTALL_DIR ${PCDV_OUTPUT_DIR}/install)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PCDV_OUTPUT_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${PCDV_OUTPUT_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${PCDV_OUTPUT_DIR}/lib)

# ============================== 子目录（按架构 §2.3 依赖方向） ==============================
add_subdirectory(common)          # 公共数据层（无 Qt 依赖项仅 Core）
add_subdirectory(algo_sdk)        # 契约 + Provider 加载器
add_subdirectory(inference)       # 推理后端抽象
add_subdirectory(io)              # 点云/深度图 IO
if(PCDV_HAVE_QT)
    add_subdirectory(renderer)    # OpenGL 渲染引擎
    add_subdirectory(pipeline)    # 执行复用层（AlgoInvoke + RunStore，仅 Qt6::Core）
endif()
# 训练管道 P1：默认关闭；EXISTS 守卫保证 training/ 尚未落地时 configure 不硬失败。
if(PCDV_BUILD_TRAINING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/training/cpp/CMakeLists.txt")
    add_subdirectory(training/cpp)
endif()
if(PCDV_BUILD_ALGO_DLLS)
    add_subdirectory(algorithms/algo_common)
    add_subdirectory(algorithms/pcdv_denoise)
    add_subdirectory(algorithms/pcdv_register)
    add_subdirectory(algorithms/pcdv_defect)
    add_subdirectory(algorithms/pcdv_measure)
endif()
if(PCDV_HAVE_QT AND PCDV_BUILD_APP)
    add_subdirectory(app)         # 主程序
    add_subdirectory(cli)         # 无界面命令行 pcdv_cli.exe（批处理/MCP/Agent 共用）
endif()
if(PCDV_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# ============================== 运行期布局（ARCH §2.5） ==============================
# pcdv.exe 启动时扫 <exe>/plugins 找算法 DLL、扫 <exe>/../models 找模型仓库。
# 这两处都不是编译产物目录（DLL 默认落 out/bin、模型只在源码树 models/），
# 不显式铺一遍就是"能编不能跑"：插件列表空、后端全部显示"模型缺失"。
if(PCDV_BUILD_ALGO_DLLS)
    add_custom_target(pcdv_runtime_layout ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${PCDV_OUTPUT_DIR}/bin/plugins"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:pcdv_denoise>
                $<TARGET_FILE:pcdv_register>
                $<TARGET_FILE:pcdv_defect>
                $<TARGET_FILE:pcdv_measure>
                "${PCDV_OUTPUT_DIR}/bin/plugins/"
        DEPENDS pcdv_denoise pcdv_register pcdv_defect pcdv_measure
        COMMENT "铺运行期布局：out/bin/plugins")
    # 模型仓库：Windows 用目录联接（out/models → models/），避免每次构建把上百 MB 权重
    # （含 SOTA ONNX）再复制一份占满磁盘；其他平台仍整目录复制。
    if(WIN32)
        file(TO_NATIVE_PATH "${PCDV_OUTPUT_DIR}/models" _pcdv_models_dst)
        file(TO_NATIVE_PATH "${PCDV_MODEL_DIR}" _pcdv_models_src)
        add_custom_command(TARGET pcdv_runtime_layout POST_BUILD
            COMMAND powershell -NoProfile -ExecutionPolicy Bypass -Command "if (-not (Test-Path -LiteralPath '${_pcdv_models_dst}')) { New-Item -ItemType Junction -Path '${_pcdv_models_dst}' -Target '${_pcdv_models_src}' | Out-Null }"
            COMMENT "铺运行期布局：out/models 目录联接 → ${PCDV_MODEL_DIR}")
    else()
        add_custom_command(TARGET pcdv_runtime_layout POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                    "${PCDV_MODEL_DIR}" "${PCDV_OUTPUT_DIR}/models"
            COMMENT "铺运行期布局：out/models")
    endif()
endif()

# ============================== 安装布局 ==============================
# out/install/pcdv.exe + out/install/plugins/pcdv_*.dll（§2.5）
# 注：输出目录变量已在 add_subdirectory 之前设置（见上），此处不再重复。

# ============================== 汇总报告 ==============================
message(STATUS "==================== PCDV 构建配置汇总 ====================")
message(STATUS " Qt6          : ${PCDV_HAVE_QT}")
message(STATUS " OpenCV       : ${PCDV_OPENCV_FOUND}")
message(STATUS " Open3D       : ${PCDV_OPEN3D_FOUND}")
message(STATUS " ORT          : ${PCDV_ONNXRUNTIME_FOUND}")
message(STATUS " LibTorch     : ${PCDV_LIBTORCH_FOUND}")
message(STATUS " CUDA         : ${PCDV_CUDA_FOUND}")
message(STATUS " 输出目录     : ${PCDV_OUTPUT_DIR}（E 盘硬约束）")
message(STATUS "=============================================================")
