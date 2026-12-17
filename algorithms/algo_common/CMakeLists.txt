# algo_common — 三 DLL 共享的 C ABI 分配/校验/指标 JSON + DLL 侧模型扫描（Qt-free）
add_library(pcdv_algo_common STATIC AlgoOutput.cpp AlgoValidate.cpp AlgoModelScan.cpp PrimitiveFit.cpp)
target_include_directories(pcdv_algo_common PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../..)
# AlgoModelScan 依赖 ModelRegistry（pcdv_inference）；pcdv_inference 不反向依赖本目标，无环。
target_link_libraries(pcdv_algo_common PUBLIC pcdv_common pcdv_inference)
