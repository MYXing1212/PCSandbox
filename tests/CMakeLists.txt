# tests/ — gtest 套件（ABI 握手/6 algo_id/指标/中止令牌/字节布局）
#
# 用 TubeInspectSimu 3rdparty googletest 1.16 源码（本仓库未内置，落 E 盘复用）。
# 三 DLL 的 ABI 通过 LoadLibrary 动态加载验证（真 DLL 或链接同构导出桩）。

set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)  # /MD 与项目一致，避免 CRT 边界问题
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)

set(GTEST_SRC "${PCDV_TUBEINSPECT_3RDPARTY}/googletest")
if(NOT EXISTS "${GTEST_SRC}/CMakeLists.txt")
    message(WARNING "PCDV: googletest 源码未找到（${GTEST_SRC}）—— pcdv_tests 跳过")
    return()
endif()
add_subdirectory("${GTEST_SRC}" "${CMAKE_CURRENT_BINARY_DIR}/googletest" EXCLUDE_FROM_ALL)

# run 工单化相关测试（EvalVerdict / RunStore / Manifest）依赖 Qt6::Core 与 pcdv_pipeline，仅在 Qt 可用时编入。
set(PCDV_TEST_RUN_SRCS "")
set(PCDV_TEST_RUN_LIBS "")
if(PCDV_HAVE_QT)
    list(APPEND PCDV_TEST_RUN_SRCS
        test_eval_verdict.cpp
        test_run_store.cpp
        test_manifest.cpp
    )
    list(APPEND PCDV_TEST_RUN_LIBS pcdv_pipeline pcdv_algo_loader Qt6::Core)
endif()

add_executable(pcdv_tests
    test_abi_layout.cpp
    test_algo_registry.cpp
    test_metrics.cpp
    test_model_scan.cpp
    test_normal_estimator.cpp
    test_mesh_reader.cpp
    test_depth_image.cpp
    test_image_segmentation.cpp
    test_provider_execute.cpp
    test_command_intent.cpp
    ${PCDV_TEST_RUN_SRCS}
    # 指标实现直接编入测试（与 DLL 共享同源，避免为测试单独建 DLL 依赖）
    ${CMAKE_SOURCE_DIR}/algorithms/pcdv_denoise/DenoiseMetrics.cpp
    ${CMAKE_SOURCE_DIR}/algorithms/pcdv_register/RegistrationMetrics.cpp
    ${CMAKE_SOURCE_DIR}/algorithms/pcdv_defect/DefectMetrics.cpp
)
target_link_libraries(pcdv_tests PRIVATE
    pcdv_common
    pcdv_algo_common
    pcdv_io
    pcdv_inference
    ${PCDV_TEST_RUN_LIBS}
    GTest::gtest
    GTest::gtest_main
)
target_compile_definitions(pcdv_tests PRIVATE PCDV_TEST_MODE=1 PCDV_REPO_ROOT="${CMAKE_SOURCE_DIR}")

include(GoogleTest)
# PRE_TEST：pcdv_tests 现链接 Qt6::Core/pcdv_pipeline，构建期无 Qt PATH 时直接运行会 0xc0000135；
# 用例清单推迟到 ctest 运行时发现（门禁直接跑 exe，不依赖 ctest）。
gtest_discover_tests(pcdv_tests DISCOVERY_MODE PRE_TEST)
