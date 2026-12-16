# pcdv_measure.dll — 测量 Provider（基元分割 + 尺寸测量，纯 CPU 经典基线）
add_library(pcdv_measure SHARED
    MeasureProvider.cpp
    AlgoPrimitiveSeg.cpp
    AlgoDimensions.cpp
    pcdv_measure.def
)
target_compile_definitions(pcdv_measure PRIVATE PCDV_BUILDING_MEASURE_DLL)
target_link_libraries(pcdv_measure PRIVATE pcdv_algo_common pcdv_algo_sdk pcdv_common pcdv_inference)
set_target_properties(pcdv_measure PROPERTIES OUTPUT_NAME pcdv_measure PREFIX "")
