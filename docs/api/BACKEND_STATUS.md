# BACKEND_STATUS — 推理后端就绪查询实现级契约

> 版本：v1.0 | 架构师：高见远（Bob）| 日期：2026-12-04
> 唯一依据：`docs/SPEC.md` v1.0 §5.4（推理后端抽象）、§5.5（模型格式链路）、§9 AC-08/AC-09/AC-11（回退/Open3D-ML/CPU 回退）、§11（内嵌已知坑）。
> 本文件把 Spec §5.4 的 `backend_status()` / `BackendStatus` 契约转成实现级文档。**UI 后端下拉的就绪灯与灰化（UIUX §6.6）只依赖此接口，不做硬编码探测。**

---

## 1. 接口定位

`IInferenceBackend::status()` 与 `InferenceManager::backend_status()` 是 UI 状态灯的**唯一数据源**。UI 不得自行检查文件是否存在、不得硬编码"哪个后端可用"，一切就绪态经此接口查询。

```cpp
// inference/IInferenceBackend.h  —— Spec §5.4 五方法精简契约（实现级）
class IInferenceBackend {
public:
    virtual BackendStatus status() const = 0;                 // 就绪查询（UI 状态灯唯一数据源）
    virtual PcdvStatus    loadModel(const ModelSpec& spec) = 0; // 模型/engine 加载
    virtual PcdvStatus    bind(cudaStream_t stream, TensorView in, TensorView out) = 0; // 共享主 stream，零拷贝
    virtual PcdvStatus    runAsync() = 0;
    virtual PcdvStatus    wait(int timeoutMs = -1) = 0;
    virtual ~IInferenceBackend() = default;
};
// 四实现：OrtBackend / LibTorchBackend / TensorRTBackend / Open3dMlBackend
// device_hint_json.backend ∈ {ort, torch, trt, open3d}；默认 ort

// inference/InferenceManager.h
class InferenceManager {
public:
    std::vector<BackendStatus> backend_status(); // 切换后端/启动/训练完成后刷新
};
```

> **与 ARCHITECTURE v2.0 §5 的差异裁决**：ARCH §5 的 `IInferenceBackend` 为 8 方法版（`name/available/probeGpu/load/bind/run/runAsync/wait/queryGpuMemory`），Spec §5.4 给出 5 方法精简版（`status/loadModel/bind/runAsync/wait`）。**以 Spec 为准**用 5 方法：`status()` 取代 `available()+probeGpu()`，`loadModel()` 对应 `load()`，同步 `run()` 由 `runAsync()+wait()` 组合覆盖，显存查询归入 `status()` 的扩展字段。四后端不得四套重复业务逻辑——共用 `TensorView` + 主 CUDA stream + 显存池，仅各后端实现 `bind/run` 差异。

---

## 2. BackendStatus 数据结构

```cpp
struct BackendStatus {
    const char* id;              // "ort" | "torch" | "trt" | "open3d"
    bool        ready;           // 可选用（UI 就绪灯）
    const char* reason;          // 未就绪原因（UTF-8，进 UI tooltip / Console WARN）
    bool        cudaAvailable;   // cudaGetDeviceCount() > 0
    bool        modelFilePresent;// 对应格式模型文件存在（.onnx/.pt/engine）
    bool        engineFilePresent; // TRT engine 已构建（仅 trt 有意义，其余恒 false）
    const char* device;          // "GPU" | "CPU"
};
std::vector<BackendStatus> backend_status();  // 恒返回 4 项，顺序固定 ort,torch,trt,open3d
```

**字段约束**：
- `backend_status()` 恒返回 4 个元素，顺序固定 `ort → torch → trt → open3d`，UI 按 `id` 匹配而非下标。
- `reason` 在 `ready=true` 时为空串 `""`；`ready=false` 时给出人类可读中文原因。
- 所有 `const char*` 指向 `InferenceManager` 持有的静态/内部存储，调用方不得释放、不得缓存跨刷新。
- `device` 反映当前后端实际运行设备；CPU EP 时为 `"CPU"`。

---

## 3. 四后端就绪判定条件（实现级）

判定按"与门"逐项检查，任一项不满足则 `ready=false` 并给出对应 `reason`。下表是 UI 就绪灯的判定真值来源。

### 3.1 ORT（`id="ort"`，默认后端）

| 条件 | 检查方式 | 不满足时 reason |
|---|---|---|
| ORT 库可加载 | `LoadLibrary("onnxruntime.dll")` 成功 | "ONNX Runtime 库缺失" |
| CUDA 可用（GPU 路径） | `cudaGetDeviceCount() > 0` | 有 CUDA 时无此问题；无 CUDA 时走 CPU EP，`cudaAvailable=false` 但 `ready` 仍可为 true |
| 模型文件存在 | `models/<algo_id>/<ver>/model.onnx` 存在（取自 model.json 的 `model_files.onnx`） | "模型 ONNX 文件缺失" |
| engine（可选） | ORT TRT EP 内建，无需独立 engine 文件 | — |

**判定逻辑**：`ready = ORT库在 && onnx文件在`。GPU 凭 `cudaAvailable` 决定 `device="GPU"` 还是 `"CPU"`；无 CUDA 时 CPU EP 仍 `ready=true`（Spec AC-11）。ORT TRT EP 不支持算子落 CUDA/CPU EP 时，`ORT_LOG_SEVERITY_LEVEL=0` 记录 fallback 进 Console（Spec §11），此情况不置 `ready=false`，仅日志告警。

### 3.2 LibTorch（`id="torch"`，兜底后端）

| 条件 | 检查方式 | 不满足时 reason |
|---|---|---|
| libtorch 可加载 | `LoadLibrary("torch_cpu.dll"/"torch_cuda.dll")` 成功 | "LibTorch 库缺失" |
| TorchScript 文件存在 | `model.json` 的 `model_files.torchscript`（`*.pt`）存在 | "TorchScript 模型文件缺失" |
| CUDA 可用（GPU 路径） | `cudaGetDeviceCount() > 0` | 无 CUDA 时 CPU 路径仍可用，`ready=true` |

**判定逻辑**：`ready = libtorch库在 && .pt文件在`；`engineFilePresent` 恒 false。定位是难导出 ONNX 的自定义算子模型兜底（如 DMR-Denoise 的 EMD CUDA 算子路径）。

### 3.3 TensorRT（`id="trt"`，低延迟后端）

| 条件 | 检查方式 | 不满足时 reason |
|---|---|---|
| NVIDIA 驱动可用 | `cudaGetDeviceCount() > 0` | "NVIDIA 驱动/CUDA 不可用" |
| TRT 库可加载 | `LoadLibrary("nvinfer.dll")` 成功 | "TensorRT 库缺失" |
| engine 已构建 | `model.json` 的 `model_files.engine`（`*.engine`）存在且 sha256 匹配 | "engine 未构建" |
| 模型文件存在 | ONNX 源在（首次构建 engine 用） | "模型 ONNX 源文件缺失" |

**判定逻辑**：`ready = 驱动可用 && TRT库在 && engineFilePresent`。engine 未构建时 `ready=false`、`reason="engine 未构建"`，UI 显示 warn 而非禁用——执行时给首次构建进度（Spec §5.5、AC-08 回退链）。engine 与 GPU/驱动/版本绑定，缓存 E 盘。

### 3.4 Open3D 内置 ML（`id="open3d"`，经典基线 + PyTorch ops）

| 条件 | 检查方式 | 不满足时 reason |
|---|---|---|
| Open3D 模块可加载 | `LoadLibrary("Open3D.dll")` 成功 | "Open3D 模块缺失" |
| PyTorch ops 产物存在 | **`external/Open3D/open3d_torch_ops.dll` 存在**（MVP 源码编译 `BUILD_PYTORCH_OPS=ON` 的产物） | "Open3D-ML 算子产物 open3d_torch_ops.dll 缺失" |
| 模型文件 | 经典基线 SOR/ICP/法向异常用 Open3D 原生算子，无需外部模型文件 | — |

**判定逻辑**：`ready = Open3D.dll在 && open3d_torch_ops.dll在`。这是 Spec §5.4 明确的第四个就绪判定条件——**Open3D-ML 编译产物 `open3d_torch_ops.dll` 存在**正是本次 Spec 相对 ARCH §5.5（仅写"模块可用"）新增的硬条件，本文件按 Spec 落地。

**Windows TF ops 限制**：`BUILD_TENSORFLOW_OPS=OFF`，Windows 下 TensorFlow ops 明确不支持。选中 `open3d` 后端且用户调用 TF 算子路径时，`status().reason` 追加提示 "Windows 不支持 TensorFlow ops，仅 PyTorch ops 可用"（Spec AC-09）；这不改变 `ready`（PyTorch ops 就绪即为 ready），仅给提示。若源码编译失败（CUDA/Torch ABI/依赖缺失），`open3d_torch_ops.dll` 不存在 → `ready=false`，回退链跳过该后端，第四方向由经典基线承载（ARCH §12 A10/ADR-006）。

### 3.5 判定汇总表

| 后端 | ready 与门条件 | cudaAvailable 作用 | modelFilePresent 含义 | engineFilePresent |
|---|---|---|---|---|
| ort | ORT库 + onnx文件 | 决定 device=GPU/CPU，不影响 ready | `.onnx` 存在 | 恒 false |
| torch | libtorch库 + .pt文件 | 决定 device，无 CUDA 走 CPU | `.pt` 存在 | 恒 false |
| trt | 驱动 + TRT库 + engine | 必要条件（无 CUDA 则 false） | `.onnx` 源存在 | engine 存在且匹配 |
| open3d | Open3D.dll + open3d_torch_ops.dll | 决定 device | 基线无需模型，可为 N/A | 恒 false |

---

## 4. 刷新时机与回退链

**刷新触发**（`InferenceManager::backend_status()` 重算）：
1. 程序启动（ProviderRegistry 自检后，Spec §12 步骤 1）。
2. 用户切换后端下拉时。
3. 训练完成 / 模型入库（ModelRegistry rescan）后。
4. 首次 TRT engine 构建完成后（`engineFilePresent` 由 false 变 true）。
5. Open3D-ML 源码编译产物落盘后。

**回退链**（Spec AC-08）：所选后端 `ready=false` 时，按 `ort → torch → trt → open3d` 顺序寻找下一个 `ready=true` 的后端；全部不可用而算法可走 CPU 时落 `ort` 的 CPU EP（Spec AC-11）；Console 以 `ORT_LOG_SEVERITY_LEVEL=0` 记录 WARN 明示 fallback 原因，保证可复现。**任何情况不得因后端不可用而崩溃。**

---

## 5. UI 状态灯映射（UIUX §6.6 依赖）

| ready | reason | device | UI 呈现 |
|---|---|---|---|
| true | `""` | GPU | 就绪灯绿，可选 |
| true | `""` | CPU | 就绪灯绿 + "CPU" 角标，可选（性能不保证） |
| false | engine 未构建 | — | 就绪灯黄（warn），显示"首次推理将构建 engine"，执行时给进度 |
| false | 其他原因 | — | 就绪灯灰（禁用），tooltip 显示 reason，走回退链 |

UI 只消费 `BackendStatus` 四个字段（`ready`/`reason`/`device`/`id`），不读取文件系统、不解析 `device_hint_json` 自行判断。

---

## 6. 端到端验证（对应 Spec §12 步骤 5 与 AC-08/09/11）

```text
前置：三 DLL selftest 通过，models/ 下 6 个算法模型就位。
1. 启动刷新：backend_status() 返回 4 项，顺序 ort,torch,trt,open3d，各字段非 NULL。
2. ORT 就绪：有 onnx 文件 → ort.ready=true，device="GPU"（有 CUDA 机器）。
3. CPU 回退：cpu-only 预设启动 → ort.cudaAvailable=false 但 ort.ready=true，device="CPU"（AC-11）。
4. TRT warn：未构建 engine → trt.ready=false、reason="engine 未构建"；执行时给首次构建进度（AC-08）。
5. Open3D-ML：external/Open3D/open3d_torch_ops.dll 存在 → open3d.ready=true；删去该 dll → ready=false、
   reason 提示缺失，回退链跳过（AC-09）。TF ops 调用时 reason 追加"Windows 不支持 TensorFlow ops"。
6. 回退链：强制禁用 ort → 执行推理落 torch 且 Console WARN 明示，不崩溃（AC-08）。
7. UI 一致性：状态灯颜色与 backend_status() 的 ready/reason/device 逐项对照，无硬编码探测。
```

完成定义：7 步全过 + `docs/api/ALGO_SDK.md` §8 的 device_hint_json 契约一致 + P0 门禁（emoji 0 命中）通过。
