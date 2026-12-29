# common/ — 公共数据层（Qt-free，主程序与三个算法 DLL 共用）
#
# 工程决策：类图中的 QString/QList 字段在此实现为 std::string/std::vector——
# 保证 pcdv_common 可被算法 DLL 静态链接且不带 Qt 依赖（§4.1 AOI 集成方
# 拿 DLL 即用），Qt 侧（app）自行做 QString 转换。

add_library(pcdv_common STATIC
    PointCloud.cpp
    ScalarField.cpp
    DepthImage.cpp
    AlgorithmResult.cpp
    MetricsContainer.cpp
    JsonParam.cpp
    Log.cpp
    KdTree.cpp
    NormalEstimator.cpp
    CommandIntent.cpp
    Telemetry.cpp
    ImageFrame.cpp
    ImageSegmentation.cpp
)

target_include_directories(pcdv_common PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/..        # include "../algo_sdk/PcdvAlgoTypes.h" 相对包含
)

target_include_directories(pcdv_common PUBLIC
    ${PCDV_EIGEN_INCLUDE}
    ${PCDV_RAPIDJSON_INCLUDE})
target_include_directories(pcdv_common SYSTEM PUBLIC ${PCDV_SPDLOG_INCLUDE})

set_target_properties(pcdv_common PROPERTIES UNITY_BUILD ON)
# 分割引擎/图像帧单独编译：Unity 合并编译会隐藏 .cpp 自身时间戳（/showIncludes 中文前缀导致
# 依赖追踪失效），这两份高频迭代文件跳过 Unity 才能被增量构建正确感知。
set_source_files_properties(ImageSegmentation.cpp ImageFrame.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)

# 安装：头文件供算法 DLL 外部集成（AOI 集成方）
install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/ DESTINATION include/pcdv/common
        FILES_MATCHING PATTERN "*.h")
