# inference/ — 推理后端抽象层（Spec §5.4 / BACKEND_STATUS.md，四后端统一契约）
#
# Qt-free：算法 DLL 与主程序都链接本库。
# 四后端共享 BackendBase + CudaContext（单例主 stream + 同一 device buffer），
# 禁四套重复业务逻辑。外部库缺失时编桩（status.ready=false，回退链跳过）。

add_library(pcdv_inference STATIC
    InferenceManager.cpp
    ModelRegistry.cpp
    CudaContext.cpp
    BackendBase.cpp
)

target_include_directories(pcdv_inference PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)
target_link_libraries(pcdv_inference PUBLIC pcdv_common pcdv_algo_sdk)

# ---- OrtBackend：完整实现 or 缺失桩 ----
if(PCDV_ONNXRUNTIME_FOUND)
    target_sources(pcdv_inference PRIVATE OrtBackend.cpp SegOnnxRunner.cpp)
    if(PCDV_ONNXRUNTIME_INCLUDE)
        target_include_directories(pcdv_inference PRIVATE ${PCDV_ONNXRUNTIME_INCLUDE})
    endif()
    if(PCDV_ONNXRUNTIME_LIB)
        target_link_libraries(pcdv_inference PRIVATE ${PCDV_ONNXRUNTIME_LIB})
        if(PCDV_ONNXRUNTIME_DLL_DIR)
            file(GLOB _ort_dlls "${PCDV_ONNXRUNTIME_DLL_DIR}/*.dll")
            # pcdv_inference 是静态库，$<TARGET_FILE_DIR> 指向 out/lib；
            # 运行时 DLL 必须落到 out/bin（可执行文件同目录），否则 CUDA EP 加载失败。
            set(_ort_deploy_dir "${PCDV_OUTPUT_DIR}/bin")
            file(MAKE_DIRECTORY "${_ort_deploy_dir}")
            foreach(_d IN LISTS _ort_dlls)
                add_custom_command(TARGET pcdv_inference POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_d}" "${_ort_deploy_dir}/"
                    COMMENT "Deploy ORT runtime dll to out/bin")
            endforeach()
        endif()
    endif()
    message(STATUS "PCDV: OrtBackend = 完整实现")
else()
    target_sources(pcdv_inference PRIVATE OrtBackendStub.cpp SegOnnxRunnerStub.cpp)
    message(STATUS "PCDV: OrtBackend = 缺失桩（fetch_deps -OnnxRuntime 后重编）")
endif()

# ---- LibTorchBackend：完整实现 or 缺失桩 ----
if(PCDV_LIBTORCH_FOUND)
    target_sources(pcdv_inference PRIVATE LibTorchBackend.cpp)
    if(PCDV_LIBTORCH_INCLUDE)
        target_include_directories(pcdv_inference PRIVATE ${PCDV_LIBTORCH_INCLUDE} ${PCDV_LIBTORCH_INCLUDE2})
    endif()
    if(PCDV_LIBTORCH_LIBDIR)
        # torch.dll 的符号分散在 c10/torch_cpu/torch_cuda 等导入库中，只链 torch.lib 会 unresolved。
        file(GLOB _torch_import_libs "${PCDV_LIBTORCH_LIBDIR}/*.lib")
        if(_torch_import_libs)
            target_link_libraries(pcdv_inference PRIVATE ${_torch_import_libs})
        endif()
        # c10/cuda 头文件需要 CUDA toolkit 头文件；项目已通过 find_package(CUDAToolkit) 探测。
        if(CUDAToolkit_INCLUDE_DIRS)
            target_include_directories(pcdv_inference PRIVATE ${CUDAToolkit_INCLUDE_DIRS})
        endif()
        target_link_options(pcdv_inference PRIVATE "/DELAYLOAD:torch.dll" "delayimp.lib")
        # 与 ORT 同理：pcdv_inference 是静态库，运行时 DLL 需落到 out/bin。
        if(PCDV_LIBTORCH_DLL_DIR)
            file(GLOB _torch_dlls "${PCDV_LIBTORCH_DLL_DIR}/*.dll")
            set(_torch_deploy_dir "${PCDV_OUTPUT_DIR}/bin")
            file(MAKE_DIRECTORY "${_torch_deploy_dir}")
            foreach(_d IN LISTS _torch_dlls)
                add_custom_command(TARGET pcdv_inference POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_d}" "${_torch_deploy_dir}/"
                    COMMENT "Deploy LibTorch dll to out/bin")
            endforeach()
        endif()
    endif()
    message(STATUS "PCDV: LibTorchBackend = 完整实现")
else()
    target_sources(pcdv_inference PRIVATE LibTorchBackendStub.cpp)
    message(STATUS "PCDV: LibTorchBackend = 缺失桩（fetch_deps -LibTorch 后重编）")
endif()

# ---- TensorRTBackend：完整实现 or 缺失桩（ORT TRT EP 或 nvinfer.dll） ----
if(PCDV_ONNXRUNTIME_FOUND AND PCDV_TENSORRT_FOUND)
    target_sources(pcdv_inference PRIVATE TensorRTBackend.cpp)
    message(STATUS "PCDV: TensorRTBackend = 完整实现")
else()
    target_sources(pcdv_inference PRIVATE TensorRTBackendStub.cpp)
    message(STATUS "PCDV: TensorRTBackend = 缺失桩")
endif()

# ---- Open3dMlBackend：完整实现 or 缺失桩（需 Open3D.dll + open3d_torch_ops.dll） ----
if(PCDV_OPEN3D_FOUND AND PCDV_OPEN3D_TORCH_OPS_FOUND)
    target_sources(pcdv_inference PRIVATE Open3dMlBackend.cpp)
    if(PCDV_OPEN3D_INCLUDE_DIR)
        target_include_directories(pcdv_inference PRIVATE ${PCDV_OPEN3D_INCLUDE_DIR})
    endif()
    message(STATUS "PCDV: Open3dMlBackend = 完整实现")
else()
    target_sources(pcdv_inference PRIVATE Open3dMlBackendStub.cpp)
    message(STATUS "PCDV: Open3dMlBackend = 缺失桩（open3d_torch_ops.dll）")
endif()
