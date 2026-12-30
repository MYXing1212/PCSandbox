# pcdv_denoise.dll — 去噪 Provider（DMR-Denoise + DSNet 解析移植 + SOR 基线）
add_library(pcdv_denoise SHARED
    DenoiseProvider.cpp
    AlgoSor.cpp
    AlgoDmr.cpp
    AlgoScoreDenoise.cpp
    AlgoUpsample.cpp
    AlgoDsNet.cpp
    DenoiseMetrics.cpp
    pcdv_denoise.def
)
target_compile_definitions(pcdv_denoise PRIVATE PCDV_BUILDING_DENOISE_DLL)
target_link_libraries(pcdv_denoise PRIVATE pcdv_algo_common pcdv_algo_sdk pcdv_common pcdv_inference)
set_target_properties(pcdv_denoise PROPERTIES OUTPUT_NAME pcdv_denoise PREFIX "")
