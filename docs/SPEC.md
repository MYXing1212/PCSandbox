# Spec — 鉴云 CloudSentry v1.0（规格契约）

> 生成日期：2026-12-04
> 基于：PRD v1.2 + ARCHITECTURE v2.0（含 ADR-001~020）+ UIUX v1.2
> 状态：**已确认**（三文档用户已确认，Spec 自动生成）
> 内部工程代号：PCDV（exe/DLL/目录/CMake target 用 `pcdv` 前缀；产品显示名用 CloudSentry）
> 本 Spec 是团队内部契约，锁定范围/接口/页面/Token。之后设计、开发、测试均以此为准；冲突时先改 Spec 再改代码（活规格）。

---

## 1. 产品定义

- **一句话描述**：面向工业级 AOI 的点云/Mesh 深度学习算法验证桌面平台（Windows），让算法工程师在真实工件数据上完成"导入 → 推理 → 前后对比 → 误差热力图 → 定量指标 → 导出"的可复现闭环。
- **目标用户**：主用户 = AOI 设备厂/精密制造 3D 视觉算法验证工程师（熟 C++/Python）；次用户 = 质量/工艺工程师（看热力图与报告做上线判定）。
- **核心问题**：SOTA 算法散落在 Python 研究代码里，换推理后端要重写胶水代码，验证靠跨平台人肉比对、结果不可复现、指标口径不一致。
- **成功定义**：拿到一份新点云到得到三方向可量化评估结果，单次 ≤ 30 分钟；任何 SOTA 都能与 1 个经典基线同数据同指标口径对比。

---

## 2. MVP 范围（锁定 — 不在此列表的功能一律不做）

| 优先级 | 功能 | 验收标准摘要 | RICE |
|--------|------|-------------|------|
| P0 | F1 多格式导入 + 自研渲染交互 | PLY/PCD/LAS/LAZ/OBJ/STL + 16bit 深度图；10M 点 ≤30s；≥30fps | 6.00 |
| P0 | F2 GT + 前后对比 + 热力图 + 指标面板 | 双视口分屏 + 相机同步 + 3~4 核心指标 + ColorMap | 5.40 |
| P0 | F3 统一 ABI 三 DLL + 四后端抽象 | 3 DLL 经 C ABI 加载；4 选 1 后端；无 CUDA 全功能 CPU 回退 | 3.75 |
| P0 | F4 配准 SOTA GeoTransformer + ICP | 4×4 变换导出；RMSE/RRE/RTE/重叠率；红绿叠加 | 4.20 |
| P0 | F5 去噪 SOTA DMR-Denoise + SOR | Chamfer/P2P MSE/点数变化；前后对比 | 2.80 |
| P0 | F7 缺陷 SOTA PointNet++ + 法向异常基线 | 逐点类别标量场；每类召回/误检 + GT 附 AUROC；缺陷高亮 | 1.71 |
| P0 | 文件页签 | 导入导出 + 视图控制 + 渲染控制 + Console + 状态栏 | — |
| P1 | T 训练管道（Python 3.11 子进程 + 任务管理） | 公开数据集预训练 → 自有数据微调；模型入库 | 0.33 |
| P1 | 报告导出 HTML/PDF、E57、指标历史 SQLite | — | — |

**P0 共 24 条**，完整清单见 `docs/PRD.md` §3.1。**经典基线每方向 1 个（SOR / ICP / 法向异常）**，统一经 `IInferenceBackend` 调用，不引入第二套推理逻辑。

---

## 3. 明确不做（Out-of-Scope — 锁定）

| 不做的功能 | 原因 | 何时考虑 |
|------------|------|----------|
| 通用点云建模/编辑 | 本产品是验证实验台，不是 CloudCompare 替代品；渲染对标仅指视口体验 | 不做 |
| MVP 浅色主题 | UIUX 已裁决 Dark-only，双档仅指视口背景深浅 | v2.0 再评估 |
| 训练管道进 MVP | RICE 0.33；已裁决为 P1 待排期（非"明确不做"） | P1 |
| GD&T 计量、模型训练研究、十亿点测绘 | 非目标用户，ROI 低 | 不做 |
| 工业现场部署运行时优化 | 属于 AOI 主软件项目，非验证平台职责 | 后续独立项目 |
| 引入 CGAL / Assimp / RXMesh / Boost 重依赖 | 几何内核不在 MVP，减依赖面 | P2 视需求 |
| CUDA-OpenGL 零拷贝 | 跨线程/多视口 map 未定义行为；MVP 用 pinned staging + glBufferSubData | P1 单视口评估 |

---

## 4. 技术架构（锁定 — 含版本锚定）

> 版本已由架构师逐项确认并出 ADR（见 `docs/ARCHITECTURE.md` §10、ADR-013~019）。**按此版本写 API，禁止凭通用印象写幻觉签名。**

| 层 | 技术 | 实际版本 | 锁定原因 |
|----|------|----------|----------|
| OS / IDE | Windows + VS2022 | v17.14 / v143 工具集 / x64 | CUDA 12.6 / libTorch 2.6 / ORT 官方支持矩阵均覆盖 v143 |
| 语言 | C++ | **C++20** | v143 完整支持；`std::span`/结构化绑定提升接口与并发质量 |
| 构建 | CMake + vcpkg | CMake ≥3.28 / vcpkg manifest | 6+ 目标（app + 3 DLL + tests + octree_cuda）；官方库均 find_package 分发；否定 vcxproj |
| UI 框架 | Qt | **6.5.3**（msvc2019_64，兼容 v143） | SARibbon.props 原生绑定；复用 TubeInspectSimu 同款安装 |
| Ribbon | SARibbon | TubeInspectSimu 当前源码（git subtree） | 四页签成熟实现；禁改源码，主题差异经 QSS 覆盖 |
| 渲染 | QOpenGLWidget + 自研 GLSL | GL 4.3 core，LOD 八叉树 + VBO/SSBO + LUT 纹理 | 用户明确自研，不复用 MagnumGLWidget；对标 CloudCompare |
| CUDA | CUDA Toolkit | **12.6** + 强制 gencode `86;89`（含 compute_89/sm_89） | 4070 Ti SUPER 是 sm_89；原工程仅 sm_75/86 会报 no kernel image；与全栈矩阵一致 |
| 推理后端 1（默认） | ONNX Runtime | **1.20.x**（CUDA 12 EP + CPU EP + TRT EP） | C++ API 稳定；CPU 自动回退；TRT EP 低延迟 |
| 推理后端 2（兜底） | LibTorch | **2.6.0 cu126 Release** | TorchScript 兜底难导出 ONNX 的算子；与训练侧同源 |
| 推理后端 3（低延迟） | TensorRT | **10.4** | ORT 1.20 官方配套；engine 缓存 E 盘 |
| 推理后端 4 | Open3D 内置 ML | **0.20.0（MVP 源码编译 BUILD_PYTORCH_OPS=ON）** | 用户拍板 MVP 源码编译；PyTorch ops 可用，Windows TF ops 不支持 |
| cuDNN | cuDNN | 9.x | ORT 1.20 CUDA 12 包要求 |
| 点云 IO | Open3D C++ | 0.20.0 | PLY/PCD/LAS/LAZ 读 + PLY/PCD 写 |
| 图像 | OpenCV | 4.12.0 world（`opencv_world4120.lib`） | 16bit PNG/TIFF；复用既有工程，零迁移成本 |
| 基础库 | Eigen 3.4 / glm 0.9.9.8 / spdlog 1.14 / rapidjson / gtest 1.15 | 见架构 §1.4 | 沿用既有工程 / vcpkg |
| 训练侧（P1） | Python 3.11 + PyTorch 2.6 cu126 | 独立解释器随平台分发 | SOTA 均为 PyTorch Python 生态 |
| 全部落盘 | — | — | 构建/缓存/数据一律 E 盘（C 盘已满，硬约束） |

---

## 5. DLL 接口契约（锁定 — 开发唯一依据）

> 三个 DLL：`pcdv_denoise.dll` / `pcdv_register.dll` / `pcdv_defect.dll`，导出同一 C 函数族。**STL 不得跨 DLL 边界；句柄热替换；ABI 握手。**

### 5.1 导出函数族（`algo_sdk/PcdvAlgoApi.h`）

```cpp
PCDV_API uint32_t    pcdv_algo_abi_version(void);            // == PCDV_ALGO_ABI_VERSION，否则 INVALID_ARG
PCDV_API const char* pcdv_provider_id(void);                 // "pcdv.denoise"/"pcdv.register"/"pcdv.defect"
PCDV_API const char* pcdv_list_algorithms(void);             // JSON 数组（元信息 schema 见架构 §4.3）
PCDV_API const char* pcdv_param_schema(const char* algo_id); // JSON schema（rapidjson 兼容子集）
PCDV_API PcdvStatus  pcdv_algo_execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out);
PCDV_API void        pcdv_algo_free_output(PcdvAlgoOutput* out);  // DLL 分配，调用方释放
PCDV_API PcdvStatus  pcdv_provider_selftest(const char* model_dir, char* report, size_t cap);
```

### 5.2 关键数据结构（`algo_sdk/PcdvAlgoTypes.h`）

- `PcdvAlgoRequest`：abi_version / algorithm_id / params_json / device(AUTO 优先 GPU 回 CPU) / input / secondary（配准目标或去噪 GT，可空）/ depth（可空）/ ctx。
- `PcdvAlgoOutput`：out_xyz[3M] / out_scalar[M] / out_labels[M] / out_count / transform[16]（4×4 行主序，非配准为单位阵）/ metrics_json（DLL 分配，通用 KV 容器）/ log_text。
- `PcdvDevice`：AUTO / GPU / CPU。
- `PcdvStatus`：OK / INVALID_ARG / NO_MODEL / BACKEND_UNAVAILABLE / EXEC_FAILED / ABORTED（**C 标识符命名约定**：一律带 `PCDV_ERR_` 前缀，即 `PCDV_OK` / `PCDV_ERR_INVALID_ARG` / `PCDV_ERR_NO_MODEL` / `PCDV_ERR_BACKEND_UNAVAILABLE` / `PCDV_ERR_EXEC_FAILED` / `PCDV_ERR_ABORTED`；以 `docs/api/ALGO_SDK.md` 头文件级定义为准，ARCH v2.1 与 BACKEND_STATUS.md 已一致）。

### 5.3 算法 ID 注册表（6 个，由 `pcdv_list_algorithms()` 统一导出，UI 不预设）

| 类型 | algo_id |
|------|---------|
| SOTA | `denoise.dmrdenoise` / `register.geotrans-icp` / `defect.pointnet2-seg` |
| 经典基线 | `denoise.sor` / `register.icp` / `defect.normal-anomaly` |

### 5.4 推理后端抽象（`inference/IInferenceBackend.h`）

```cpp
class IInferenceBackend {
public:
    virtual BackendStatus  status() const = 0;                 // 就绪查询（UI 状态灯唯一数据源）
    virtual PcdvStatus     loadModel(const ModelSpec&) = 0;    // 模型/engine 加载
    virtual PcdvStatus     bind(stream, TensorView in, TensorView out) = 0;  // 共享主 CUDA stream，零拷贝
    virtual PcdvStatus     runAsync() = 0;
    virtual PcdvStatus     wait() = 0;
};
// 四实现：OrtBackend / LibTorchBackend / TensorRTBackend / Open3dMlBackend
// device_hint_json.backend ∈ {ort, torch, trt, open3d}；默认 ort
// 四后端共享单例主 CUDA stream + 同一 device buffer；未用后端零显存/零库加载
// InferenceManager::backend_status() → vector<BackendStatus>{id,ready,reason,device,modelFilePresent,engineFilePresent,cudaAvailable}
```

> 四后端**禁止四套重复业务逻辑**——共用 TensorView + 主 CUDA stream + 显存池，仅各后端实现 `bind/run` 差异。ORT TRT EP 不支持算子落 CUDA/CPU EP 时，Console 以 `ORT_LOG_SEVERITY_LEVEL=0` 记录 fallback（可复现要求）。

### 5.5 模型格式链路

PyTorch 训练 → ONNX（ORT/TRT 主链）+ TorchScript（libTorch 兜底）+ Open3D ML 算子（源码编译）；TRT engine 首次构建给进度，缓存 E 盘。模型目录 `models/<algo_id>/<ver>/`（model.onnx + model.json）；ModelRegistry 扫描入库，支持热替换会话句柄。

---

## 6. 数据库表清单（锁定）

> MVP 无服务端数据库。指标历史与实验记录为本地持久化：

| 存储 | 核心字段 | 说明 |
|------|----------|------|
| `history.db`（SQLite，本地，P1） | exp_id / timestamp / algo_id / backend / dataset / metrics_json / screenshot_path | 指标历史横向对比（P1-G-04）；MVP 单次指标仅内存 + CSV 导出 |
| `models/<algo_id>/<ver>/model.json` | algo_id / version / backend / input_schema / metrics_def / license | 模型注册元信息，非 DB，但为契约数据形状 |

---

## 7. 页面清单（锁定）

| 页面（Ribbon 页签） | 核心组件 | 对应 DLL/API | 设计 Token 主题 |
|------|----------|--------------|-----------------|
| 文件 | 导入/导出、视图控制、渲染控制、Console、状态栏、DB Tree | IO 层 + 渲染引擎 | Dark-only |
| 点云去噪 | DMR/SOR 选择、参数表单、前后双视口、Chamfer/P2P 面板 | `pcdv_denoise` | Dark-only，双视口默认 |
| 点云配准 | 源/目标槽位、GeoTransformer/ICP、4×4 导出、红绿叠加、RMSE/RRE/RTE | `pcdv_register` | Dark-only，双视口默认 |
| 缺陷检测 | PointNet++/法向异常、类别着色、缺陷高亮、召回/误检/AUROC | `pcdv_defect` | Dark-only |

- **四区布局**：DB Tree（280px，可折叠）+ 属性/参数面板（320px，可折叠）+ 多视口区 + Console 日志面板；DockWidget 可停靠/浮动。
- 快捷键 1/2/3/4 切页签；F 贴合包围盒；G 网格/坐标轴；Esc 中止推理。

---

## 8. 设计 Token（锁定）

> 设计师在 Phase 2 产出 `design-tokens.json` + `design-tokens.css`（QSS 生成规则），前端 import 引用。**禁止硬编码颜色。**

- **主题**：Dark-only；视口双档背景 `#0D1013` / `#3A3F46`。
- **A1-identity**：`--bg #14161A` / `--surface #1A1D21` / `--surface-warm #22262B` / `--fg #DCE3EA` / `--fg-2 #A8B3BF` / `--muted #6B7684` / `--meta #4A5361` / `--border #2E343D` / `--accent #2A8FBD`（钢青，避开紫粉与默认靛蓝）。
- **A2 语义色**（深底校准 ≥4.5:1）：success `#4CAF6D` / warn `#E5A83B` / danger `#E5604F` / info `#2A8FBD`。
- **字体**：中文 UI = Noto Sans SC（回退 Microsoft YaHei UI / PingFang SC）；数据/坐标/指标 = JetBrains Mono（回退 Cascadia Mono / Consolas）。字号 12/13/14/16px，字重 400/500/600。
- **图标库**：**Lucide**（ISC，~1900 描边图标，24px 网格，stroke=currentColor），尺寸 16/20/24/32；工业缺失语义自绘进 `lucide-extended/`，同属一套不混用；QRC 前缀 `/icons/lucide/` 与 `/icons/lucide-extended/`，C++ 经 `QIcon(":/icons/...")` 引用。**禁止 emoji 作功能图标。**
- **对标品牌**：CloudCompare（布局）+ Fusion 360（Ribbon/Dark Blue）+ Blender（页签）+ PolyWorks/GOM（色谱语义）。
- **HUD 绘制归属**：Qt 透明覆盖层（QPainter），不进 GL 管线。
- **主题注入**：SARibbonBar 原生暗色 + 全局 QSS Token 注入双层机制。

---

## 9. 验收标准（锁定 — QA 测试唯一依据，EARS 格式）

| 编号 | 功能 | EARS 格式验收标准 | 优先级 |
|------|------|-------------------|--------|
| AC-01 | 导入 | Given 10M 点 PLY，When 用户导入，Then ≤30s 可见且点数写入 Console | P0 |
| AC-02 | 渲染 | While 10M 点加载完成，系统必须保持旋转/平移/缩放 ≥30fps @4070 Ti SUPER | P0 |
| AC-03 | ABI 握手 | Given DLL ABI 版本不符，When Provider 加载，Then 返回 INVALID_ARG 且主程序不崩溃 | P0 |
| AC-04 | 去噪 | Given 含噪点云，When 执行 `denoise.dmrdenoise`，Then 输出去噪点云进 DB Tree 结果组并给出 Chamfer | P0 |
| AC-05 | 配准 | Given 源/目标点云，When 执行 `register.geotrans-icp`，Then 输出 4×4 变换 + RMSE/RRE/RTE/重叠率 | P0 |
| AC-06 | 尺度归一 | Given 工业件尺度与 2.5cm 体素不一致，When 配准，Then 预处理层归一并提示用户，不静默出错 | P0 |
| AC-07 | 缺陷 | Given 点云 + GT，When 执行 `defect.pointnet2-seg`，Then 输出逐点类别 + 每类召回/误检 + AUROC | P0 |
| AC-08 | 后端切换 | Given 四后端之一不可用，When 执行推理，Then 走回退链且 Console WARN 明示，不崩溃 | P0 |
| AC-09 | Open3D ML | Given MVP 源码编译产物存在，When 选 `open3d` 后端，Then PyTorch ops 可用；Windows TF ops 明确不支持并给出提示 | P0 |
| AC-10 | 异步中止 | Given 长推理任务，When 按 Esc，Then ≤2s 中止且 UI 不冻结 | P0 |
| AC-11 | CPU 回退 | Given 无 CUDA 机器，When 执行任一算法，Then 全部功能经 CPU EP 可用 | P0 |
| AC-12 | 导出 | Given 去噪/配准结果，When 导出 PLY/PCD，Then CloudCompare 可打开验证 | P0 |
| AC-13 | 标量场显示 | Given NaN 标量值，When ColorMap 渲染，Then 显示中灰不显示异常色 | P0 |
| AC-14 | 显存安全 | Given 50M 点全量，When 推理，Then 分块执行不 OOM（剩余显存 <2GB 自动减半 BLOCK） | P0 |
| AC-15 | 图标合规 | Given 全部 UI，When P0 扫描，Then emoji 功能图标命中 0、Lucide 单一库 | P0 |

---

## 10. 边界与约束

- 仅 Windows x64；不支持其他平台。
- 点云规模 10M~50M，实现路径 = 分块 + LOD 视口驻留（50M 全量 GPU 常驻会 OOM）。
- 性能目标：10M 点交互 ≥30fps；单次导入 ≤30s；推理 UI 零阻塞；内部调用 p95 <500ms（不含 GPU 推理）。
- 显存峰值：渲染常驻 <300MB + 单块推理 ≤250k 点 + 单后端 workspace/权重 <1~2GB。
- 后端 4 选 1 全局生效，任一时刻只加载所选后端；未用后端零显存/零库加载。
- 无 CUDA 全功能 CPU 回退（性能不保证）。
- 许可证合规：PointCleanNet（CC BY-NC）、PointCore（无 LICENSE）均不得进入 MVP 及任何商用构建。
- 所有构建/缓存/数据落 E 盘（C 盘硬约束）。

---

## 11. 内嵌已知坑（硬约束 — 事前规避）

> 来源：项目记忆 `E:/Hexagon/ni_ai/.workbuddy/memory/` + 架构 A6/A13 + TubeInspectSimu 工程事实。

| 坑 | 技术栈指纹 | 根因 | 修法（硬约束） |
|----|------------|------|----------------|
| NVCC 缺 sm_89 | CUDA + 4070 Ti SUPER | TubeInspectSimu vcxproj 仅 sm_75/sm_86 | gencode 强制 `86;89`，含 compute_89/sm_89 |
| 许可证地雷 | SOTA 选型 | PointCleanNet=CC BY-NC 禁商用；PointCore LICENSE 404 | 仅用 DMR(MIT)/Geo(MIT)/PointNet++(自有)；禁商用算法不得入构建 |
| GeoTransformer 尺度错配 | 配准 | 工业件尺度 ≠ 3DMatch 2.5cm 体素 | 预处理层显式归一（`dataset_prep.py` + `RegisterPreprocess` 共用 `models/register/voxel.json`）并提示用户 |
| DMR 自定义 EMD 算子 | 去噪 | PyTorch 1.5/CUDA 10 老栈 | 架构 §12 A6 验证 CUDA 12.6 迁移；失败由 SOR 基线兜底 |
| FAISS 非纯 Tensor | 缺陷（P1） | PointCore 特征检索非张量图 | 不进 MVP；四后端边界仅覆盖特征提取 |
| ORT TRT EP 静默 fallback | 推理后端 | 不支持算子落 CUDA/CPU EP | `ORT_LOG_SEVERITY_LEVEL=0` 记录 fallback 进 Console（可复现） |
| STL 跨 DLL 边界 | ABI | MSVC STL 布局跨 DLL 不稳 | C ABI + 句柄 + JSON 字符串，禁止 STL 容器跨界 |
| C 盘写满 | 构建环境 | C 盘仅剩 ~128MB | TMP/PIP_CACHE/CMAKE 输出全重定向 E 盘 |

---

## 12. 端到端验证步骤（覆盖核心成功流 + 关键错误流）

```bash
# 0. 环境（E 盘）
export CUDA_PATH=E:/CUDA/cuda-12.6
cmake --preset win-x64-release        # 确认 gencode 含 compute_89/sm_89
cmake --build --preset win-x64-release

# 1. Provider 自检（ABI 握手 + 模型清点 + 依赖探测）
CloudSentry.exe --selftest            # 断言：3 DLL ABI 握手 OK；6 个 algo_id 全部列出；缺失依赖进 WARN

# 2. 核心成功流：导入 → 去噪 → 对比 → 导出
#    在 UI：导入 10M 点 PLY（断言 ≤30s 可见、≥30fps）
#    去噪页签选 DMR-Denoise + ORT GPU → 执行 → 断言：结果入 DB Tree、Chamfer 显示
#    导出去噪结果 PLY → 用 CloudCompare 打开验证

# 3. 配准流：源/目标槽位 → GeoTransformer → 4×4 变换导出
#    断言：RMSE/RRE/RTE/重叠率输出；尺度不一时提示归一（AC-06）

# 4. 缺陷流：PointNet++ → 逐点类别着色 → 每类召回/误检 + AUROC

# 5. 后端切换成功流
#    依次切 ORT / LibTorch / TensorRT / Open3d(源码编译) → 断言 backend_status() 就绪灯正确

# 6. 关键错误流
#    a) 注入 ABI 版本不符的假 DLL → 断言返回 INVALID_ARG、主程序不崩（AC-03）
#    b) 断开 CUDA（cpu-only 预设）→ 断言四算法全经 CPU EP 可跑（AC-11）
#    c) 选不可用后端 → 断言回退链生效 + Console WARN（AC-08）
#    d) 长任务按 Esc → 断言 ≤2s 中止、UI 不冻结（AC-10）
#    e) 50M 点全量推理 → 断言分块执行不 OOM（AC-14）
```

> 完成定义：端到端验证全过 + 全部 P0 验收标准满足 + P0 缺陷归零 + emoji 门禁 0 命中。验证暴露的问题沉淀进回归集与新坑回写。

---

## 13. 变更记录

| 日期 | 变更内容 | 原因 | 影响范围 |
|------|----------|------|----------|
| 2026-12-04 | v1.0 初始生成 | 三文档用户确认，Phase 1.5 自动生成 | 全项目 |
