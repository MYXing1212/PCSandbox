#pragma once

/**
 * PcdvAlgoApi.h — 每个 DLL 导出同一 extern "C" 函数族（docs/api/ALGO_SDK.md §8）。
 *
 * 导出策略：CMake WINDOWS_EXPORT_ALL_SYMBOLS=OFF + .def 精确导出 7 个符号，
 * 禁止导出其他符号（Spec §11.1 / ARCH §4.1）。DLL 侧定义各自
 * PCDV_BUILDING_<NAME>_DLL 宏切换导出/导入。
 */

#include "PcdvAlgoTypes.h"

#if defined(PCDV_BUILDING_DENOISE_DLL) || \
    defined(PCDV_BUILDING_REGISTER_DLL) || \
    defined(PCDV_BUILDING_DEFECT_DLL)
#  define PCDV_API extern "C" __declspec(dllexport)
#else
#  define PCDV_API extern "C" __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* 必须 == PCDV_ALGO_ABI_VERSION，否则主程序拒绝加载且返回 INVALID_ARG（AC-03）。 */
PCDV_API uint32_t    pcdv_algo_abi_version(void);

/* "pcdv.denoise" / "pcdv.register" / "pcdv.defect"（静态串，DLL 生命周期内有效）。 */
PCDV_API const char* pcdv_provider_id(void);

/* 该 DLL 2 个算法的元信息 JSON 数组（ARCH §4.3 schema，静态串，不可释放）。 */
PCDV_API const char* pcdv_list_algorithms(void);

/* 指定算法的参数 schema JSON（rapidjson 兼容子集）；未知 id 返回 "" 而非 NULL。 */
PCDV_API const char* pcdv_param_schema(const char* algo_id);

/* 同步执行；异步/中止由主程序 AlgoJobRunner 包装（工作线程 + cancel_flag）。
   DLL 内捕获所有 C++ 异常转为状态码，禁止异常跨边界；失败路径 out 全 NULL。 */
PCDV_API PcdvStatus  pcdv_algo_execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out);

/* 释放 DLL 分配的输出缓冲（唯一合法释放通道，对全 NULL 结构幂等，§5 所有权）。 */
PCDV_API void        pcdv_algo_free_output(PcdvAlgoOutput* out);

/* 启动自检：探测设备/清点模型/报告缺失依赖。report 由调用方分配 cap 字节，
   DLL 最多写 cap-1 字节并保证 NUL 结尾；缺依赖返回 BACKEND_UNAVAILABLE 但报告仍写入。 */
PCDV_API PcdvStatus  pcdv_provider_selftest(const char* model_dir, char* report, size_t cap);

#ifdef __cplusplus
}  /* extern "C" */
#endif
