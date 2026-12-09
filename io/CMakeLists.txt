# io/ — 点云/深度图 IO（格式注册表扩展点，§1.3）
add_library(pcdv_io STATIC
    PointCloudIO.cpp
    formats/PlyReader.cpp
    formats/PcdReader.cpp
    formats/AsciiReader.cpp
    PlyWriter.cpp
    PcdWriter.cpp
    MeshWriter.cpp
    DepthImageIO.cpp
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
