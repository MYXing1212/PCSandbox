# ALGO_SDK — 算法 DLL ABI 头文件级契约

> 版本：v1.0 | 架构师：高见远（Bob）| 日期：2026-12-04
> 唯一依据：`docs/SPEC.md` v1.0 §5.1（导出函数族）、§5.2（关键数据结构）、§5.3（算法 ID 注册表）、§10（边界与约束）、§11（内嵌已知坑）。
> 本文件是三份 DLL（`pcdv_denoise.dll` / `pcdv_register.dll` / `pcdv_defect.dll`）与主程序之间的 ABI 实现级契约。工程师按此头文件实现，QA 按此做握手测试。冲突时以 Spec 为准，先改 Spec 与本文件再改代码。
> 工程代号 PCDV（文件名、导出符号、CMake 目标用 `pcdv` 前缀），产品显示名鉴云 CloudSentry。

---

## 1. 适用范围与硬约束

| 约束 | 落地条款 |
|---|---|
| C ABI 跨界 | 只导出 `extern "C"` 函数 + POD 结构；STL 容器、`std::string`、`std::vector`、C++ 异常、C++ 类一律不得跨 DLL 边界（Spec §11「STL 跨 DLL 边界」坑） |
| 字节对齐 | 单一基线：Windows x64 / MSVC v143 / `#pragma pack(push, 8)`；所有结构在 §6 用 `static_assert(offsetof)` 编译期锁定布局 |
| 内存所有权 | 输入内存主程序持有只读借用；输出内存 DLL 分配、调用方经 `pcdv_algo_free_output` 释放；元信息字符串 DLL 持有静态存储（详见 §5） |
| ABI 握手 | `pcdv_algo_abi_version()` 必须等于 `PCDV_ALGO_ABI_VERSION`，否则返回 `PCDV_ERR_INVALID_ARG` 且主程序不崩溃（Spec AC-03） |
| 算法 ID | 仅 §7 的 6 个 id 有效；现行 SOTA 为 DMR-Denoise / GeoTransformer / PointNet++，PointCleanNet 与 PointCore 禁止进入任何构建（Spec §10） |
| 无 CUDA 回退 | `PcdvDevice` 的 `AUTO` 语义为 GPU 优先、失败自动 CPU EP；`GPU` 强指定失败返回 `PCDV_ERR_BACKEND_UNAVAILABLE`（Spec AC-11/AC-08） |

---

## 2. 文件组织

```
algo_sdk/
  PcdvAlgoTypes.h   # 纯 C POD：枚举、结构体、函数指针、ABI 常量（主程序与 3 DLL 共用）
  PcdvAlgoApi.h     # 导出函数族声明 + PCDV_API 导出宏（依赖 PcdvAlgoTypes.h）
```

两个头文件必须能被 C 编译器直接包含（纯 C POD，无 C++ 特性），仅 §6 的编译期断言段需要 C++11 以上。头文件全部使用 ASCII 标识符，注释可中文。

---

## 3. PcdvAlgoTypes.h 完整定义

```c
// ===== algo_sdk/PcdvAlgoTypes.h =====
#pragma once
#include <stdint.h>   // uint8_t / uint16_t / uint32_t / uint64_t / int32_t
#include <stddef.h>   // size_t

/* 单一 ABI 版本常量。任何结构体字段增删、枚举值重排、函数签名变更都必须 +1，
   并要求主程序与三 DLL 同步重编。违反此规则即破坏 ABI 握手（Spec AC-03）。 */
#define PCDV_ALGO_ABI_VERSION 1u

/* 显式锁定 pack=8：Windows x64 / MSVC v143 默认对齐，避免不同编译选项导致布局漂移。 */
#if defined(_MSC_VER)
#  pragma pack(push, 8)
#endif

/* ---------- 错误码（Spec §5.2 六值枚举，以 Spec 为准） ---------- */
typedef enum PcdvStatus {
    PCDV_OK                     = 0,  /* 执行成功 */
    PCDV_ERR_INVALID_ARG        = 1,  /* abi_version 不符 / params_json 不符 schema / 空指针 */
    PCDV_ERR_NO_MODEL           = 2,  /* models/<algo_id>/<ver>/ 下无 model.json 或权重文件 */
    PCDV_ERR_BACKEND_UNAVAILABLE= 3,  /* 所选后端不可用且无 CPU 回退路径（AC-08/09） */
    PCDV_ERR_EXEC_FAILED        = 4,  /* 推理内核异常、OOM、数值错误等运行时失败 */
    PCDV_ERR_ABORTED            = 5   /* cancel_flag 被置 1，分块边界主动中止（AC-10） */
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
    const volatile int32_t*  cancel_flag;      /* 主程序置 1 请求中止；DLL 分块边界轮询（<=2s 生效） */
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
    float*      out_xyz;       /* [3M] 输出点云，非配准算法可与输入等长；无可输出点为 NULL */
    float*      out_scalar;    /* [M]  逐点标量场（残差/置信度/异常分）；无则 NULL */
    uint8_t*    out_labels;    /* [M]  逐点类别；无则 NULL */
    uint64_t    out_count;     /* 输出点数 M */
    float       transform[16]; /* 4x4 行主序；配准为 GeoTransformer+ICP 结果，非配准为单位阵 */
    char*       metrics_json;  /* 指标+运行记录，通用 KV 容器（见 §9），UTF-8，DLL 分配 */
    char*       log_text;      /* 算法过程日志（进 Console）；可 NULL，DLL 分配 */
} PcdvAlgoOutput;                          /* sizeof = 112, align = 8 */

#if defined(_MSC_VER)
#  pragma pack(pop)
#endif
```

---

## 4. 字段语义补充

| 字段 | 取值与行为约定 |
|---|---|
| `PcdvPointBuffer.count` | 0 表示该输入槽位空（用于 `secondary`/不需要的输入）；`input.count=0` 为非法参数 |
| `PcdvAlgoRequest.abi_version` | 与 DLL 内 `PCDV_ALGO_ABI_VERSION` 不等 → 立即返回 `PCDV_ERR_INVALID_ARG`，不访问其余指针 |
| `transform[16]` | 行主序 `m[row*4+col]`；平移分量在 `m[3]/m[7]/m[11]`；非配准算法写单位阵（对角 1，其余 0） |
| `device_hint_json` | 后端字段取值 `ort`/`torch`/`trt`/`open3d`；缺省 `ort`；与 `InferenceManager` 的 `BackendStatus` 对齐（见 `docs/api/BACKEND_STATUS.md`） |
| `cancel_flag` | `volatile int32_t` 保证跨线程可见性；DLL 仅在分块/层边界轮询，不在紧循环内轮询 |
| `metrics_json` | 通用 KV 容器（Spec §5.2），不写死指标名；实际 key 由算法元信息 `metrics_def` 声明（见 `models/schema/model.schema.json`） |

---

## 5. 内存所有权契约

| 内存块 | 分配方 | 释放方 | 生命周期 | DLL 约束 |
|---|---|---|---|---|
| `PcdvAlgoRequest` 结构本身 | 调用方（栈/堆） | 调用方 | 本次 `execute` 调用 | 只读 |
| `input/secondary` 的 `xyz/normals/scalar/labels` | 调用方 | 调用方 | 覆盖整个 `execute` 调用 | 只读借用，禁止释放、禁止缓存跨调用 |
| `depth.depth` | 调用方 | 调用方 | 覆盖整个 `execute` 调用 | 只读借用 |
| `params_json` / `algorithm_id` / `job_dir` / `model_dir` / `device_hint_json` | 调用方 | 调用方 | 覆盖整个 `execute` 调用 | 只读，按 UTF-8 解析；不得写入 |
| `cancel_flag` | 调用方 | 调用方 | 覆盖整个 `execute` 调用 | 只读轮询 |
| `progress` 回调与 `progress_user` | 调用方 | 调用方 | 覆盖整个 `execute` 调用 | 工作线程调用；回调内禁止重入同一 DLL |
| `PcdvAlgoOutput` 结构本身 | 调用方（栈/堆） | 调用方 | 本次调用 | DLL 只写字段 |
| `out_xyz` / `out_scalar` / `out_labels` / `metrics_json` / `log_text` | **DLL 分配** | **调用方经 `pcdv_algo_free_output`** | `execute` 成功后至 `free_output` | DLL 用自身分配器分配；必须能被 `free_output` 同一分配器释放（禁止跨分配器） |
| `pcdv_provider_id` / `pcdv_list_algorithms` / `pcdv_param_schema` 返回值 | DLL（静态存储） | 调用方**不得释放** | DLL 加载期间常驻 | 返回只读静态字符串；下次调用可覆盖前次返回值 |
| `pcdv_provider_selftest` 的 `report` | 调用方（分配 `cap` 字节） | 调用方 | 本次调用 | DLL 只写，最多写 `cap-1` 字节并保证 NUL 结尾 |

**失败路径所有权**：`pcdv_algo_execute` 返回非 `PCDV_OK` 时，`out` 的所有指针字段必须为 NULL（DLL 负责清理已分配的内存），调用方仍可安全调用 `pcdv_algo_free_output`（对全 NULL 结构是幂等的）。

---

## 6. 字节布局校验（编译期锁定）

在 `PcdvAlgoTypes.h` 末尾追加以下 C++ 断言（仅 C++ 编译单元生效），任何字段增删/重排导致布局变化都会编译失败，从而强制 ABI 版本升级评审：

```cpp
#if defined(__cplusplus)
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
static_assert(offsetof(PcdvJobContext, progress_user)     == 0,  "ABI offset");
static_assert(offsetof(PcdvJobContext, progress)          == 8,  "ABI offset");
static_assert(offsetof(PcdvJobContext, cancel_flag)       == 16, "ABI offset");
static_assert(offsetof(PcdvJobContext, job_dir)           == 24, "ABI offset");
static_assert(offsetof(PcdvJobContext, model_dir)         == 32, "ABI offset");
static_assert(offsetof(PcdvJobContext, device_hint_json)  == 40, "ABI offset");

static_assert(sizeof(PcdvAlgoRequest)  == 184, "ABI: PcdvAlgoRequest layout changed");
static_assert(offsetof(PcdvAlgoRequest, abi_version)   == 0,   "ABI offset");
static_assert(offsetof(PcdvAlgoRequest, algorithm_id)  == 8,   "ABI offset");
static_assert(offsetof(PcdvAlgoRequest, params_json)   == 16,  "ABI offset");
static_assert(offsetof(PcdvAlgoRequest, device)        == 24,  "ABI offset");
static_assert(offsetof(PcdvAlgoRequest, input)         == 32,  "ABI offset");
static_assert(offsetof(PcdvAlgoRequest, secondary)     == 72,  "ABI offset");
static_assert(offsetof(PcdvAlgoRequest, depth)         == 112, "ABI offset");
static_assert(offsetof(PcdvAlgoRequest, ctx)           == 136, "ABI offset");

static_assert(sizeof(PcdvAlgoOutput)   == 112, "ABI: PcdvAlgoOutput layout changed");
static_assert(offsetof(PcdvAlgoOutput, out_xyz)      == 0,   "ABI offset");
static_assert(offsetof(PcdvAlgoOutput, out_scalar)   == 8,   "ABI offset");
static_assert(offsetof(PcdvAlgoOutput, out_labels)   == 16,  "ABI offset");
static_assert(offsetof(PcdvAlgoOutput, out_count)    == 24,  "ABI offset");
static_assert(offsetof(PcdvAlgoOutput, transform)    == 32,  "ABI offset");
static_assert(offsetof(PcdvAlgoOutput, metrics_json) == 96,  "ABI offset");
static_assert(offsetof(PcdvAlgoOutput, log_text)     == 104, "ABI offset");
#endif
```

布局对照表（便于人工复核，与断言一致）：

| 结构 | size | align | 字段 offset |
|---|---|---|---|
| `PcdvPointBuffer` | 40 | 8 | xyz 0, normals 8, scalar 16, labels 24, count 32 |
| `PcdvImageBuffer` | 24 | 8 | depth 0, w 8, h 12, scale 16, offset 20 |
| `PcdvJobContext` | 48 | 8 | user 0, progress 8, cancel 16, job_dir 24, model_dir 32, hint 40 |
| `PcdvAlgoRequest` | 184 | 8 | abi 0, id 8, params 16, device 24, input 32, secondary 72, depth 112, ctx 136 |
| `PcdvAlgoOutput` | 112 | 8 | xyz 0, scalar 8, labels 16, count 24, transform 32, metrics 96, log 104 |

---

## 7. 算法 ID 注册表（仅此 6 个有效，Spec §5.3）

| 类型 | algo_id | 显示名 | 所属 DLL |
|---|---|---|---|
| SOTA | `denoise.dmrdenoise` | DMR-Denoise | `pcdv_denoise.dll` |
| SOTA | `register.geotrans-icp` | GeoTransformer+ICP | `pcdv_register.dll` |
| SOTA | `defect.pointnet2-seg` | PointNet++ 语义分割 | `pcdv_defect.dll` |
| 经典基线 | `denoise.sor` | 统计离群点移除（SOR） | `pcdv_denoise.dll` |
| 经典基线 | `register.icp` | ICP 精配 | `pcdv_register.dll` |
| 经典基线 | `defect.normal-anomaly` | 法向量异常检测 | `pcdv_defect.dll` |

`pcdv_list_algorithms()` 返回的 JSON 数组必须覆盖该 DLL 的 2 个 id，字段形状见 `docs/ARCHITECTURE.md` §4.3。`denoise.dmrdenoise` 的元信息片段（示例，其余 5 个同构）：

```json
{
  "id": "denoise.dmrdenoise",
  "name": "DMR-Denoise（深度学习）",
  "kind": "denoise",
  "type": "dl",
  "description": "可微流形重建去噪，回归干净曲面",
  "backend": "ort",
  "input_kinds": ["pointcloud"],
  "needs_secondary": false,
  "param_schema_ref": "denoise.dmrdenoise/v1",
  "model_dir": "denoise.dmrdenoise",
  "metrics": ["chamfer", "p2p_mse", "residual_std", "point_ratio", "elapsed_ms"]
}
```

经典基线（如 `denoise.sor`）的 `backend` 为 `open3d`、`type` 为 `classic`、无需外部模型文件；二者均走同一 `IInferenceBackend` 契约，不引入第二套推理逻辑（Spec §2）。

---

## 8. PcdvAlgoApi.h 完整定义与函数契约

```c
// ===== algo_sdk/PcdvAlgoApi.h =====
#pragma once
#include "PcdvAlgoTypes.h"

/* 每个 DLL 只定义一个 BUILDING 宏以切换导出/导入；.def 文件同时精确列出 7 个导出符号。 */
#if defined(PCDV_BUILDING_DENOISE_DLL) || \
    defined(PCDV_BUILDING_REGISTER_DLL) || \
    defined(PCDV_BUILDING_DEFECT_DLL)
#  define PCDV_API extern "C" __declspec(dllexport)
#else
#  define PCDV_API extern "C" __declspec(dllimport)
#endif

PCDV_API uint32_t    pcdv_algo_abi_version(void);
PCDV_API const char* pcdv_provider_id(void);
PCDV_API const char* pcdv_list_algorithms(void);
PCDV_API const char* pcdv_param_schema(const char* algo_id);
PCDV_API PcdvStatus  pcdv_algo_execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out);
PCDV_API void        pcdv_algo_free_output(PcdvAlgoOutput* out);
PCDV_API PcdvStatus  pcdv_provider_selftest(const char* model_dir, char* report, size_t cap);
```

| 函数 | 返回 | 线程 | 参数与行为 |
|---|---|---|---|
| `pcdv_algo_abi_version` | `uint32_t` | 任意 | 无参数；返回 `PCDV_ALGO_ABI_VERSION`。主程序加载后第一个调用，不等值则拒绝加载（AC-03） |
| `pcdv_provider_id` | `const char*` | 任意 | 返回 `"pcdv.denoise"` / `"pcdv.register"` / `"pcdv.defect"` 之一，静态存储不可释放 |
| `pcdv_list_algorithms` | `const char*` | 任意 | 返回该 DLL 2 个算法的元信息 JSON 数组（§7），静态存储不可释放 |
| `pcdv_param_schema` | `const char*` | 任意 | 入参为 §7 的 id；返回该算法参数 JSON schema（rapidjson 兼容子集）；未知 id 返回空字符串 `""`，不返回 NULL |
| `pcdv_algo_execute` | `PcdvStatus` | 工作线程 | `req` 与 `out` 均不可为 NULL；按 §5 所有权约定；DLL 内捕获所有 C++ 异常并转为状态码，禁止异常跨边界 |
| `pcdv_algo_free_output` | `void` | 任意 | 释放 `out` 内所有 DLL 分配指针并置 NULL；对全 NULL 结构幂等；调用方在每次 `execute` 后必须调用 |
| `pcdv_provider_selftest` | `PcdvStatus` | 启动主线程 | `model_dir` 可读、`report` 由调用方分配 `cap` 字节；探测设备/清点模型/列出缺失依赖，报告 NUL 结尾；缺依赖返回 `PCDV_ERR_BACKEND_UNAVAILABLE` 但报告仍写入（供 Console WARN） |

**调用时序（主程序侧）**：

```
QLibrary::load → pcdv_algo_abi_version 握手 → pcdv_provider_id / pcdv_list_algorithms 注册
  → pcdv_provider_selftest（启动时一次，缺依赖进 Console WARN）
  → 每次执行：构造 PcdvAlgoRequest → pcdv_algo_execute（工作线程，progress/cancel 契约）
  → 读取 PcdvAlgoOutput → pcdv_algo_free_output → 结果入 DB Tree
```

---

## 9. metrics_json 与 device_hint_json 形状

`metrics_json` 是通用 KV 容器，不写死指标名（Spec §5.2），每条记录形状：

```json
{
  "algorithm_id": "denoise.dmrdenoise",
  "params": { "sigma": 0.03 },
  "device": { "backend": "ort", "device": "gpu", "name": "RTX 4070 Ti SUPER" },
  "data": { "input": "pointcloud_0042.ply", "points_in": 48235902, "points_out": 48100022 },
  "metrics": [
    { "key": "chamfer", "value": 0.0231, "unit": "mm", "threshold": 0.0500,
      "pass": true, "higher_is_better": false },
    { "key": "elapsed_ms", "value": 18432, "unit": "ms", "pass": null }
  ]
}
```

`pass: null` 表示仅报告、不参与达标判定。`key` 的合法集合由对应模型的 `model.json` 的 `metrics_def` 声明，校验 schema 见 `models/schema/model.schema.json`。

`device_hint_json` 形状：`{"backend":"ort|torch|trt|open3d","device":"gpu|cpu"}`；`backend` 四值含义与就绪判定见 `docs/api/BACKEND_STATUS.md`。

---

## 10. 与 ARCHITECTURE v2.0 §4/§5 的差异裁决

复核 ARCHITECTURE.md §4.2/§4.3/§5.5 后，以下差异以 Spec 为准，本文件按 Spec 落地：

| # | 项 | ARCHITECTURE v2.0 | SPEC v1.0（本文件采用） | 裁决 |
|---|---|---|---|---|
| 1 | `PcdvStatus` 枚举 | 9 值（含 UNSUPPORTED_INPUT / DEVICE_UNAVAILABLE / OUT_OF_MEMORY / INTERNAL / TIMED_OUT） | 6 值（OK / INVALID_ARG / NO_MODEL / BACKEND_UNAVAILABLE / EXEC_FAILED / ABORTED） | 以 Spec 6 值为准；原 `MODEL_NOT_FOUND` 并入 `NO_MODEL`，`DEVICE_UNAVAILABLE` 并入 `BACKEND_UNAVAILABLE`，`INTERNAL`/`OUT_OF_MEMORY` 并入 `EXEC_FAILED`，`CANCELLED` 改名 `ABORTED`；`TIMED_OUT`/`UNSUPPORTED_INPUT` 归入 `INVALID_ARG` |
| 2 | selftest 参数名 | `size_t report_cap` | `size_t cap` | 以 Spec 为准用 `cap`；仅参数名差异，ABI 布局不变 |
| 3 | `PcdvAlgoRequest.abi_version` 类型 | `uint32_t` | `uint32_t` | 一致，无差异 |
| 4 | 导出函数族 | 7 个 | 7 个 | 一致，无差异 |
| 5 | `PcdvAlgoOutput` 字段 | 7 字段 | 7 字段 | 一致，无差异 |
| 6 | `PcdvPointBuffer/ImageBuffer/JobContext` | §4.2 已定义 | §5.2 未列细节 | 以 ARCH §4.2 补全 Spec 未列细节，字节布局按 §6 锁定 |
| 7 | algo_id 数量 | 6（§11.1） | 6（§5.3） | 一致，无差异 |

> 说明：ARCHITECTURE.md §4.2 仍保留 9 值枚举作为历史记录。本文件是开发实现级契约，工程师按本文件的 6 值实现；后续如更新 ARCHITECTURE，应将 §4.2 同步为本文件口径（先改 Spec 再改架构与代码）。

---

## 11. 端到端验证（ABI 握手，对应 Spec §12 步骤 1 与 AC-03）

```text
前置：三 DLL 与 app 用同一 PcdvAlgoTypes.h 编译（pack=8）。
1. 正常握手：加载 pcdv_denoise.dll → pcdv_algo_abi_version() == 1 → pcdv_provider_id() == "pcdv.denoise"
   → pcdv_list_algorithms() 返回 2 个 id（denoise.dmrdenoise / denoise.sor）。
2. 参数 schema：pcdv_param_schema("denoise.dmrdenoise") 返回非空 JSON；未知 id 返回 ""。
3. ABI 失配：注入把 ABI 常量改为 2 重编的假 DLL → 握手阶段返回 PCDV_ERR_INVALID_ARG，
   主程序拒绝加载且不崩溃（AC-03）。
4. 布局断言：编译含 §6 static_assert 的测试 TU，三 DLL 与主程序均编译通过（布局一致）。
5. selftest：三 DLL 依次 pcdv_provider_selftest(models/, report, 4096)，报告清点 6 个算法模型与缺失依赖。
6. 中止路径：长任务置 cancel_flag=1 → execute 返回 PCDV_ERR_ABORTED，free_output 后无泄漏（AC-10）。
```

完成定义：以上 6 步全过 + `docs/ARCHITECTURE.md` §4/§5 一致性复核记录（§10）已确认 + P0 门禁（emoji 0 命中）通过。
