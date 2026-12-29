# io/ — 点云/深度图 IO（格式注册表扩展点，§1.3）
add_library(pcdv_io STATIC
    PointCloudIO.cpp
    formats/PlyReader.cpp
    formats/PcdReader.cpp
    formats/AsciiReader.cpp
    formats/MeshReader.cpp
    PlyWriter.cpp
    PcdWriter.cpp
    MeshWriter.cpp
    DepthImageIO.cpp
    ImageIO.cpp
    SegmentationIO.cpp
    CsvExporter.cpp
)
target_include_directories(pcdv_io PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_include_directories(pcdv_io PRIVATE ${PCDV_RAPIDJSON_INCLUDE})
target_link_libraries(pcdv_io PUBLIC pcdv_common)

if(PCDV_OPENCV_FOUND)
    target_include_directories(pcdv_io PRIVATE ${PCDV_OPENCV_INCLUDE})
    if(PCDV_OPENCV_LIB)
        target_link_libraries(pcdv_io PRIVATE ${PCDV_OPENCV_LIB})
    endif()
    target_compile_definitions(pcdv_io PUBLIC PCDV_HAVE_OPENCV)
    # OpenCV 运行库部署到 out/bin：pcdv.exe / pcdv_tests.exe 现在真正调用 imread，
    # 不把 DLL 放到 exe 同目录会直接在启动时报 0xc0000135（找不到 DLL）。
    if(PCDV_OPENCV_DLL AND EXISTS "${PCDV_OPENCV_DLL}")
        add_custom_command(TARGET pcdv_io POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${PCDV_OUTPUT_DIR}/bin"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${PCDV_OPENCV_DLL}" "${PCDV_OUTPUT_DIR}/bin/opencv_world4120.dll"
            COMMENT "Deploy opencv_world4120.dll 到 out/bin")
    endif()
    message(STATUS "PCDV: io 深度图读 = OpenCV")
else()
    message(STATUS "PCDV: io 深度图读不可用（OpenCV 缺失）；PLY/PCD 读写不受影响")
endif()

if(PCDV_OPEN3D_FOUND)
    target_compile_definitions(pcdv_io PUBLIC PCDV_HAVE_OPEN3D)
    if(PCDV_OPEN3D_INCLUDE_DIR)
        target_include_directories(pcdv_io PRIVATE ${PCDV_OPEN3D_INCLUDE_DIR})
    endif()
    if(PCDV_OPEN3D_LIB_DIR)
        target_link_directories(pcdv_io PRIVATE ${PCDV_OPEN3D_LIB_DIR})
        target_link_libraries(pcdv_io PRIVATE Open3D)
    endif()
endif()
