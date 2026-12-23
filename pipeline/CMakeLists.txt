# pipeline/ — 无 GUI 依赖的执行复用层（Qt6::Core only）
#
# AlgoInvoke ：一次算法执行的唯一实现（GUI 工作线程 / pcdv_cli 共用）
# EvalVerdict：运行判定（消费 MetricsContainer::pass 三态；run.json.verdict 快照）
# Manifest   ：算法任务级清单加载与校验（models/algorithms.manifest.json）
# CloudHash  ：输入点云确定性哈希（full / sampled）
# RunStore   ：运行记录 out/runs/<run_id>/run.json + instances.jsonl + index.jsonl
add_library(pcdv_pipeline STATIC
    AlgoInvoke.cpp
    EvalVerdict.cpp
    Manifest.cpp
    CloudHash.cpp
    RunStore.cpp
)

target_include_directories(pcdv_pipeline PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}
)

target_link_libraries(pcdv_pipeline PUBLIC
    Qt6::Core
    pcdv_common
    pcdv_algo_loader
    pcdv_algo_sdk
)
