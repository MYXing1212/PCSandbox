#pragma once

/**
 * PcdvAlgoTypes.h — 算法 DLL 契约 POD 结构 + 错误码 + ABI 版本。
 *
 * 本文件是 ABI 唯一事实源，实现级契约见 docs/api/ALGO_SDK.md §3/§6。
 * 纯 C POD：主程序与三个 DLL 共用；任何字段变更必须升 PCDV_ALGO_ABI_VERSION。
 * 禁止 STL 容器、C++ 类、异常跨 DLL 边界（Spec §11）。
 *
 * 单位约定（ARCH §11.4）：几何量 mm；变换 4x4 行主序，目标 = source × T；
 * 深度图 depth_mm = raw * scale + offset（scale=offset=0 表示未标定）。
 */

#include <stdint.h>   /* uint8_t / uint16_t / uint32_t / uint64_t / int32_t */
#include <stddef.h>   /* size_t */

#ifdef __cplusplus
extern "C" {
#endif

/* 任何结构体字段增删、枚举值重排、函数签名变更都必须 +1 并同步重编（Spec AC-03）。 */
#define PCDV_ALGO_ABI_VERSION 1u

/* 显式锁定 pack=8：Windows x64 / MSVC v143 默认对齐，避免编译选项导致布局漂移。 */
#if defined(_MSC_VER)
#  pragma pack(push, 8)
#endif

/* ---------- 错误码（Spec §5.2 六值枚举，以 ALGO_SDK.md 为准） ---------- */
typedef enum PcdvStatus {
    PCDV_OK                      = 0,  /* 执行成功 */
    PCDV_ERR_INVALID_ARG         = 1,  /* abi_version 不符 / params_json 不符 schema / 空指针 */
    PCDV_ERR_NO_MODEL            = 2,  /* models/<algo_id>/<ver>/ 下无 model.json 或权重 */
    PCDV_ERR_BACKEND_UNAVAILABLE = 3,  /* 所选后端不可用且无 CPU 回退路径（AC-08/09） */
    PCDV_ERR_EXEC_FAILED         = 4,  /* 推理内核异常 / OOM / 数值错误 */
    PCDV_ERR_ABORTED             = 5   /* cancel_flag 置 1，分块边界主动中止（AC-10） */
} PcdvStatus;                          /* sizeof = 4 */

/* ---------- 设备偏好 ---------- */
typedef enum PcdvDevice {
    PCDV_DEVICE_AUTO = 0,  /* GPU 优先，失败自动落 CPU EP（默认） */
    PCDV_DEVICE_GPU  = 1,  /* 强指定 GPU；不可用返回 PCDV_ERR_BACKEND_UNAVAILABLE */
    PCDV_DEVICE_CPU  = 2   /* 强指定 CPU EP；用于无 CUDA 机器（AC-11） */
} PcdvDevice;                          /* sizeof = 4 */

/* ---------- 点云输入缓冲（SoA 裸指针，主程序内存，DLL 只读） ---------- */
typedef struct PcdvPointBuffer {
    const float*    xyz;      /* [3N] x,y,z 交错，非 NULL；N = count */
    const float*    normals;  /* [3N] 或 NULL；NULL 时算法内部按需估计 */
    const float*    scalar;   /* [N]  或 NULL；逐点标量场（GT 或已有属性） */
    const uint8_t*  labels;   /* [N]  或 NULL；逐点类别/GT 标签 */
    uint64_t        count;    /* 点数 N；50M 点场景由调用方保证分块送入（Spec §10） */
} PcdvPointBuffer;                     /* sizeof = 40, align = 8 */

/* ---------- 深度图输入缓冲（16bit，可空） ---------- */
typedef struct PcdvImageBuffer {
    const uint16_t* depth;    /* [w*h] 16bit 原始深度；NULL 表示无深度图 */
    uint32_t        w;        /* 宽（像素） */
    uint32_t        h;        /* 高（像素） */
    float           scale;    /* 物理换算：depth_mm = raw * scale + offset */
    float           offset;   /* scale=offset=0 表示未知标定，算法按归一化 [0,1] 处理 */
} PcdvImageBuffer;                     /* sizeof = 24, align = 8 */

/* ---------- 进度回调（主程序实现，工作线程调用；回调内不得重入 DLL） ---------- */
typedef void (*PcdvProgressFn)(void* user, double ratio /* 0..1 */, const char* stage);

/* ---------- 任务上下文（中止、进度、路径、后端提示） ---------- */
typedef struct PcdvJobContext {
    void*                    progress_user;    /* 透传给 progress 的 user 指针 */
    PcdvProgressFn           progress;         /* 可为 NULL；非 NULL 时在分块边界调用 */
    const volatile int32_t*  cancel_flag;      /* 主程序置 1 请求中止；DLL 分块边界轮询（<=2s） */
    const char*              job_dir;          /* 本次任务工作目录（中间文件，UTF-8） */
    const char*              model_dir;        /* 模型仓库根路径（models/，UTF-8） */
    const char*              device_hint_json; /* {"backend":"ort|torch|trt|open3d","device":"gpu|cpu"}；NULL=AUTO */
} PcdvJobContext;                              /* sizeof = 48, align = 8 */

/* ---------- 请求：一次算法执行的全部输入 ---------- */
typedef struct PcdvAlgoRequest {
    uint32_t        abi_version;   /* 必填 = PCDV_ALGO_ABI_VERSION；不符返回 PCDV_ERR_INVALID_ARG */
    const char*     algorithm_id;  /* 必须为 §7 六 id 之一，如 "denoise.dmrdenoise" */
    const char*     params_json;   /* 已按 pcdv_param_schema(algo_id) 校验的参数串，UTF-8 */
    PcdvDevice      device;        /* 设备偏好；AUTO = GPU 优先失败回 CPU */
    PcdvPointBuffer input;         /* 主输入（源点云）；xyz 非 NULL */
    PcdvPointBuffer secondary;     /* 配准目标 / 去噪 GT；不需要时 count=0 且各指针 NULL */
    PcdvImageBuffer depth;         /* 深度图；不需要时 depth.depth=NULL */
    PcdvJobContext  ctx;           /* 中止/进度/路径/后端提示 */
} PcdvAlgoRequest;                         /* sizeof = 184, align = 8 */

/* ---------- 输出：DLL 分配，调用方经 pcdv_algo_free_output 释放 ---------- */
typedef struct PcdvAlgoOutput {
    float*      out_xyz;       /* [3M] 输出点云；非配准算法可与输入等长；无可输出点为 NULL */
    float*      out_scalar;    /* [M]  逐点标量场（残差/置信度/异常分）；无则 NULL */
    uint8_t*    out_labels;    /* [M]  逐点类别；无则 NULL */
    uint64_t    out_count;     /* 输出点数 M */
    float       transform[16]; /* 4x4 行主序；配准为 GeoTransformer+ICP 结果，非配准为单位阵 */
    char*       metrics_json;  /* 指标+运行记录，通用 KV 容器（ALGO_SDK §9），UTF-8，DLL 分配 */
    char*       log_text;      /* 算法过程日志（进 Console）；可 NULL，DLL 分配 */
} PcdvAlgoOutput;                          /* sizeof = 112, align = 8 */

#if defined(_MSC_VER)
#  pragma pack(pop)
#endif

#ifdef __cplusplus
}  /* extern "C" */

/* ---------- 字节布局编译期锁定（ALGO_SDK.md §6，仅 C++ 编译单元生效） ---------- */
#include <stddef.h>
static_assert(sizeof(PcdvStatus)       == 4,   "ABI: PcdvStatus must be 4 bytes");
static_assert(sizeof(PcdvDevice)       == 4,   "ABI: PcdvDevice must be 4 bytes");
static_assert(sizeof(PcdvPointBuffer)  == 40,  "ABI: PcdvPointBuffer layout changed");
static_assert(offsetof(PcdvPointBuffer, xyz)     == 0,  "ABI offset");
static_assert(offsetof(PcdvPointBuffer, normals) == 8,  "ABI offset");
static_assert(offsetof(PcdvPointBuffer, scalar)  == 16, "ABI offset");
static_assert(offsetof(PcdvPointBuffer, labels)  == 24, "ABI offset");
static_assert(offsetof(PcdvPointBuffer, count)   == 32, "ABI offset");

static_assert(sizeof(PcdvImageBuffer)  == 24,  "ABI: PcdvImageBuffer layout changed");
static_assert(offsetof(PcdvImageBuffer, depth)  == 0,  "ABI offset");
static_assert(offsetof(PcdvImageBuffer, w)      == 8,  "ABI offset");
static_assert(offsetof(PcdvImageBuffer, h)      == 12, "ABI offset");
static_assert(offsetof(PcdvImageBuffer, scale)  == 16, "ABI offset");
static_assert(offsetof(PcdvImageBuffer, offset) == 20, "ABI offset");

static_assert(sizeof(PcdvJobContext)   == 48,  "ABI: PcdvJobContext layout changed");
static_assert(offsetof(PcdvJobContext, progress_user)    == 0,  "ABI offset");
static_assert(offsetof(PcdvJobContext, progress)         == 8,  "ABI offset");
static_assert(offsetof(PcdvJobContext, cancel_flag)      == 16, "ABI offset");
static_assert(offsetof(PcdvJobContext, job_dir)          == 24, "ABI offset");
static_assert(offsetof(PcdvJobContext, model_dir)        == 32, "ABI offset");
static_assert(offsetof(PcdvJobContext, device_hint_json) == 40, "ABI offset");

static_assert(sizeof(PcdvAlgoRequest)  == 184, "ABI: PcdvAlgoRequest layout changed");
static_assert(offsetof(PcdvAlgoRequest, abi_version)  == 0,   "ABI offset");
static_assert(offsetof(PcdvAlgoRequest, algorithm_id) == 8,   "ABI offset");
static_assert(offsetof(PcdvAlgoRequest, params_json)  == 16,  "ABI offset");
static_assert(offsetof(PcdvAlgoRequest, device)       == 24,  "ABI offset");
static_assert(offsetof(PcdvAlgoRequest, input)        == 32,  "ABI offset");
static_assert(offsetof(PcdvAlgoRequest, secondary)    == 72,  "ABI offset");
static_assert(offsetof(PcdvAlgoRequest, depth)        == 112, "ABI offset");
static_assert(offsetof(PcdvAlgoRequest, ctx)          == 136, "ABI offset");

static_assert(sizeof(PcdvAlgoOutput)   == 112, "ABI: PcdvAlgoOutput layout changed");
static_assert(offsetof(PcdvAlgoOutput, out_xyz)      == 0,   "ABI offset");
static_assert(offsetof(PcdvAlgoOutput, out_scalar)   == 8,   "ABI offset");
static_assert(offsetof(PcdvAlgoOutput, out_labels)   == 16,  "ABI offset");
static_assert(offsetof(PcdvAlgoOutput, out_count)    == 24,  "ABI offset");
static_assert(offsetof(PcdvAlgoOutput, transform)    == 32,  "ABI offset");
static_assert(offsetof(PcdvAlgoOutput, metrics_json) == 96,  "ABI offset");
static_assert(offsetof(PcdvAlgoOutput, log_text)     == 104, "ABI offset");
#endif
