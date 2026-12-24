# pcdv_measure.dll — 测量 Provider（基元分割 + 尺寸测量，纯 CPU 经典基线）
add_library(pcdv_measure SHARED
    MeasureProvider.cpp
    AlgoPrimitiveSeg.cpp
    AlgoDimensions.cpp
    AlgoFeatureExtract.cpp
    AlgoFeatureDl.cpp
    AlgoReverseModel.cpp
    pcdv_measure.def
)
target_compile_definitions(pcdv_measure PRIVATE PCDV_BUILDING_MEASURE_DLL)
target_link_libraries(pcdv_measure PRIVATE pcdv_algo_common pcdv_algo_sdk pcdv_common pcdv_inference)
set_target_properties(pcdv_measure PROPERTIES OUTPUT_NAME pcdv_measure PREFIX "")

# ---- 可选依赖：OpenCascade 7.9（逆向建模 BRep 构造 + STEP 导出）----
set(PCDV_OCCT_ROOT "E:/3rdparty/OpenCascade/occt_vc14-64" CACHE PATH
    "OpenCascade 预编译根目录（inc + win64/vc14/{lib,bin}）")
if(EXISTS "${PCDV_OCCT_ROOT}/inc/STEPControl_Writer.hxx" AND
   EXISTS "${PCDV_OCCT_ROOT}/win64/vc14/lib/TKDESTEP.lib")
    set(PCDV_OCCT_FOUND TRUE)
    message(STATUS "OCCT         : ${PCDV_OCCT_ROOT}（TKDESTEP/OCCT 7.9）")
    target_compile_definitions(pcdv_measure PRIVATE PCDV_WITH_OCCT=1)
    target_include_directories(pcdv_measure SYSTEM PRIVATE "${PCDV_OCCT_ROOT}/inc")
    target_link_directories(pcdv_measure PRIVATE "${PCDV_OCCT_ROOT}/win64/vc14/lib")
    target_link_libraries(pcdv_measure PRIVATE
        TKernel TKMath TKG2d TKG3d TKGeomBase TKGeomAlgo TKBRep TKTopAlgo TKPrim
        TKBO TKBool TKShHealing TKMesh TKDESTEP TKXSBase TKDE)
    # 运行期 DLL 闭包（TKDESTEP/TKMesh 等传递依赖），复制到 pcdv_measure 输出目录（out/bin）
    set(PCDV_OCCT_DLLS
        TKernel TKMath TKG2d TKG3d TKGeomBase TKGeomAlgo TKBRep TKTopAlgo TKPrim
        TKBO TKBool TKShHealing TKMesh TKDESTEP TKXSBase TKDE
        TKService TKHLR TKFillet TKV3d TKCAF TKCDF TKLCAF TKXCAF TKVCAF)
    set(PCDV_OCCT_DLL_FILES "")
    foreach(_occt ${PCDV_OCCT_DLLS})
        list(APPEND PCDV_OCCT_DLL_FILES "${PCDV_OCCT_ROOT}/win64/vc14/bin/${_occt}.dll")
    endforeach()
    # TKernel 依赖 tbb12/jemalloc；TKDESTEP→TKXCAF→TKV3d→TKService 依赖 FreeImage/freetype/ffmpeg/openvr
    set(_occt3 "${PCDV_OCCT_ROOT}/3rdparty-vc14-64")
    list(APPEND PCDV_OCCT_DLL_FILES
        "${_occt3}/tbb-2021.13.0-x64/bin/tbb12.dll"
        "${_occt3}/jemalloc-vc14-64/bin/jemalloc.dll"
        "${_occt3}/freeimage-3.18.0-x64/bin/FreeImage.dll"
        "${_occt3}/freetype-2.13.3-x64/bin/freetype.dll"
        "${_occt3}/ffmpeg-3.3.4-64/bin/avcodec-57.dll"
        "${_occt3}/ffmpeg-3.3.4-64/bin/avformat-57.dll"
        "${_occt3}/ffmpeg-3.3.4-64/bin/avutil-55.dll"
        "${_occt3}/ffmpeg-3.3.4-64/bin/swscale-4.dll"
        "${_occt3}/openvr-1.14.15-64/bin/win64/openvr_api.dll")
    # 插件经 QLibrary(LOAD_WITH_ALTERED_SEARCH_PATH) 加载，DLL 搜索路径优先插件自身目录，
    # 所以 OCCT 运行期 DLL 同时铺到 out/bin 与 out/bin/plugins。
    add_custom_command(TARGET pcdv_measure POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${PCDV_OUTPUT_DIR}/bin/plugins"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PCDV_OCCT_DLL_FILES}
                "$<TARGET_FILE_DIR:pcdv_measure>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PCDV_OCCT_DLL_FILES}
                "${PCDV_OUTPUT_DIR}/bin/plugins"
        COMMENT "复制 OCCT 运行期 DLL 到 out/bin 与 out/bin/plugins")
else()
    message(STATUS "OCCT         : 未找到 ${PCDV_OCCT_ROOT}，measure.reverse-model 以不可用桩构建")
endif()
