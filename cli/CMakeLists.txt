# cli/ — pcdv_cli.exe：无界面命令行（console 子系统，QCoreApplication）
# 与 GUI 共用 pipeline/AlgoInvoke 与 RunStore，供批处理 / MCP / Agent / CI 调用。
add_executable(pcdv_cli main.cpp)

target_include_directories(pcdv_cli PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}
)

target_link_libraries(pcdv_cli PRIVATE
    pcdv_pipeline
    pcdv_algo_loader
    pcdv_io
    pcdv_common
    pcdv_algo_sdk
    Qt6::Core
)
