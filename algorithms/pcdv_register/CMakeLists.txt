# pcdv_register.dll — 配准 Provider（GeoTransformer+ICP + ICP 基线）
add_library(pcdv_register SHARED
    RegisterProvider.cpp
    AlgoIcp.cpp
    AlgoQualityEval.cpp
    AlgoGeoTransformer.cpp
    RegisterPreprocess.cpp
    RegistrationMetrics.cpp
    pcdv_register.def
)
target_compile_definitions(pcdv_register PRIVATE PCDV_BUILDING_REGISTER_DLL)
target_link_libraries(pcdv_register PRIVATE pcdv_algo_common pcdv_algo_sdk pcdv_common pcdv_inference)
set_target_properties(pcdv_register PROPERTIES OUTPUT_NAME pcdv_register PREFIX "")
