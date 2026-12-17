# pcdv_defect.dll — 缺陷 Provider（PointNet++ + 法向异常基线）
add_library(pcdv_defect SHARED
    DefectProvider.cpp
    AlgoNormalAnomaly.cpp
    AlgoPointNet2Seg.cpp
    AlgoAnomaly3D.cpp
    AlgoPtv3Seg.cpp
    AlgoInstanceSeg.cpp
    AlgoMultimodalSeg.cpp
    AlgoTextPromptSeg.cpp
    AlgoSurfaceResidual.cpp
    DefectAlgoCommon.cpp
    DefectMetrics.cpp
    pcdv_defect.def
)
target_compile_definitions(pcdv_defect PRIVATE PCDV_BUILDING_DEFECT_DLL)
target_link_libraries(pcdv_defect PRIVATE pcdv_algo_common pcdv_algo_sdk pcdv_common pcdv_inference)
set_target_properties(pcdv_defect PROPERTIES OUTPUT_NAME pcdv_defect PREFIX "")
