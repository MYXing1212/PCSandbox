# PCDV 点云深度学习算法验证平台 — 系统架构设计（ARCHITECTURE）

> 版本：v2.0 | 架构师：高见远（Bob）| 日期：2026-12-04
> 产品正式名称：**鉴云 CloudSentry**（用户已拍板）；**PCDV 为内部工程代号**——exe/DLL/目录/CMake 目标继续用 `pcdv` 前缀，产品显示名（窗口标题/关于框/安装器）用 CloudSentry
> 上游输入：`docs/PRD.md`（44 条需求）、`docs/UIUX.md` v1.2（设计基线）、`docs/decisions/OPEN-DECISIONS.md`、`E:/Hexagon/TubeInspectSimu`（既有代码资产）
> 下游读者：工程师（寇豆码）的实现路线图；QA（严过关）的测试设计依据
> 仓库根：`E:/Hexagon/ni_ai/`（**所有构建输出、依赖缓存、数据一律落 E 盘**）

---

## 变更记录（Change Log）

| 版本 | 日期 | 变更摘要 | 关联 ADR |
|---|---|---|---|
| v1.1 | 2026-12-03 | 初版：CMake+v143+C++20；双推理后端（ORT 主 + LibTorch 兜底）；CUDA 12.6；Open3D 0.19 / OpenCV 4.10 | OPEN-DECISIONS 已决项 |
| **v1.2** | 2026-12-04 | **① 推理后端双→四**：新增 TensorRT、Open3D 内置 ML，统一 `IInferenceBackend` 扩为四可插拔实现，补模型格式转换链路、CUDA stream 共享、显存峰值与惰性加载；**② 每方向只落 1 个 SOTA + 保留经典基线**（推荐保留）；**③ OpenCV 4.10→4.12、Open3D 0.19→0.20**（用户允许最新版，已做 ABI 评估）；**④ CUDA 版本裁决**：锁 12.6 + 强制 `compute_89/sm_89` gencode；**⑤ 构建路线裁决**：CMake+vcpkg（否定 vcxproj）；**⑥ 后端枚举扩为 `ort\|torch\|trt\|open3d` + `InferenceManager::backend_status()` 就绪查询契约**；**⑦ Lucide 扩展目录 lucide-extended/ 的 QRC 归属** | ADR-002/006/008/010/011/012 + 新增 ADR-013..020（013/014/015/018 分别取代旧 004/005/007/009） |
| **v2.0** | 2026-12-04 | **版本号对齐**：v1.2 全部内容升标为 v2.0（内容继承 v1.2，非重写）；**新增用户拍板决策**：MVP **源码编译 Open3D-ML**（`BUILD_PYTORCH_OPS=ON`，PyTorch ops 可用、Windows TF ops 明确不支持），取代"预编译包 + `BackendUnavailable` 降级"旧方案；补源码编译产物路径与 `fetch_deps.ps1` 影响（见 §10、ADR-006） | ADR-006（重写） |
| **v2.1（契约对齐 Spec §5）** | 2026-12-04 | 依 team-lead 裁定以 Spec 为活规格：§4.2 `PcdvStatus` 9 值→Spec 6 值（额外项并入映射，见 ALGO_SDK §10）；§5.2 `IInferenceBackend` 8 方法→Spec 5 方法（多余方法移入扩展接口说明）；§4.2/§4.5 注明最终契约以 `docs/api/ALGO_SDK.md` 为准、`PCDV_ERR_CANCELLED`→`PCDV_ERR_ABORTED`。**版本矩阵、四后端、Open3D 源码编译、CUDA 12.6、算法选型全部不变** | SPEC §5.1/5.2/5.4；ALGO_SDK §10；BACKEND_STATUS §1 |
| v2.0（选型落点同步） | 2026-12-04 | **Phase 1 最终裁决同步算法落点**：去噪 PointCleanNet→DMR-Denoise（MIT）、配准 FCGF→GeoTransformer（MIT，保留 ICP 精配两段式）、缺陷保持 PointNet++；PointCleanNet（CC BY-NC 4.0）与 PointCore（无 LICENSE）因许可证排除；§12 新增 A12 关闭记录与 A13（2.5cm 体素归一实现位置）。**依赖版本矩阵、四后端、Open3D 源码编译、CUDA 12.6 全部不变** | ADR-016（同步） |

> **继承声明**：v2.0（原 v1.2 升标）在 v1.1 上增量更新，v1.1 全部已裁决项（产品名 CloudSentry、CMake≥3.28 + v143 + **C++20**、Qt 6.5.3 + SARibbon、自研 QOpenGLWidget、三 DLL 命名、10M~50M 规模、**Python 3.11 训练子进程**、Dark-only、三页签结果对比视图）**全部继承、不推翻**。本次仅落用户新决策与架构师版本裁决。

---

## 0. 架构裁决摘要（TL;DR）

| # | 裁决项 | 结论 |
|---|---|---|
| 1 | 开发基线 | **VS2022（v143 工具集，C++20）**——OPEN-DECISIONS #2 已裁决 RESOLVED |
| 2 | 训练形态 | **Python 子进程训练管道 + C++ 平台任务管理**——OPEN-DECISIONS #3 已裁决 RESOLVED |
| 3 | 构建系统 | **CMake（放弃 .vcxproj 方案）**——三 DLL + 主程序 + 测试多目标，CMake 是唯一理性选择 |
| 4 | Qt | **沿用 6.5.3**（SARibbon.props 直接复用，升级无收益纯风险） |
| 5 | CUDA | **CUDA Toolkit 12.6** + **强制 `compute_89/sm_89` gencode**（修正 TubeInspectSimu 仅 sm_75/sm_86 的致命遗漏；sm_89 自 CUDA 11.8 即支持，无需升 12.8，见 ADR-013）；无 CUDA 时全功能 CPU 回退 |
| 6 | 点云 IO | **Open3D 0.20 C++**（PLY/PCD/LAS/LAZ 读 + PLY/PCD 写，E57 留 P1 经格式扩展点接入；OBJ/STL 复用 TubeInspectSimu CloudIO）+ OpenCV 4.12（深度图 16bit PNG/TIFF），见 ADR-006/008 |
| 7 | 推理 | **四种全支持**：libtorch / ONNX Runtime GPU / TensorRT / Open3D 内置 ML，4 选 1 全局；统一 `IInferenceBackend` 扩为四可插拔实现 + `InferenceManager::backend_status()` 就绪查询；默认 ONNX Runtime GPU；**Open3D-ML 为 MVP 源码编译**（PyTorch ops 可用、TF ops 不支持），见 ADR-002/006/013/014/015/020 |
| 8 | 算法交付 | 三个 extern "C" ABI 稳定 DLL：`pcdv_denoise.dll` / `pcdv_register.dll` / `pcdv_defect.dll`，主程序以统一 Provider 插件机制加载 |
| 9 | 渲染 | QOpenGLWidget（GL 4.3 core）+ 自研 LOD 八叉树 + VBO/SSBO + LUT 纹理 GLSL 管线，Morton 排序，可选 CUDA 建树 |
| 10 | HUD 绘制归属（UIUX §12） | **Qt 透明覆盖层（QPainter），不进 GL 管线**——理由见 §3.6 |
| 11 | SARibbon 主题注入（UIUX §12） | **SARibbonBar 原生暗色主题 + 全局 QSS Token 注入双层机制**——理由见 §2.4 |
| 12 | SOTA 与基线（v1.2） | **每方向只落 1 个开源 SOTA** + **保留 1 个经典基线**（架构师明确建议保留：G2「对比可信」是平台核心价值，Open3D 已实现 SOR/ICP/法向异常，边际成本近零，见 ADR-016） |
| 13 | 模型格式转换链路（v1.2） | PyTorch 训练 → ONNX（ORT/TRT 主链）+ TorchScript（libtorch 兜底）+ Open3D ML 算子；TRT engine 首次构建给进度，见 ADR-017 |
| 14 | 构建路线（v1.2） | **CMake ≥3.28 + vcpkg manifest**（否定 TubeInspectSimu 的 .vcxproj/MSBuild 路线），见 ADR-018 |
| 15 | 后端枚举 / 就绪契约（v1.2） | `device_hint_json.backend ∈ {ort,torch,trt,open3d}`（UI 显示名↔标识见 UIUX §6.6），`InferenceManager::backend_status()` 返回就绪状态供 UI 状态灯，见 ADR-020 |

---

## 1. 技术选型矩阵

### 1.1 编译器与语言基线

| 项 | 选型 | 理由 | 风险 |
|---|---|---|---|
| IDE / 工具集 | **Visual Studio 2022，v143 工具集** | ① CUDA Toolkit 12.6 官方支持矩阵：VS2022 是全功能支持的最高版本；② LibTorch 2.6 官方预编译包（MSVC ABI）基于 VS2022；③ ONNX Runtime 官方二进制以 v143 构建；④ TubeInspectSimu 现有 .vcxproj 即 v143，代码迁移零工具集成本。VS2026 处于"新工具集生态跟进期"（CUDA / LibTorch / ORT 官方支持矩阵未覆盖），**不作开发基线**，仅记录为未来升级项 | 低。VS2022/2026 可并存，未来切换只改 CMake generator |
| C++ 标准 | **C++20** | MSVC v143 完整支持；`std::span`/`std::atomic`/结构化绑定提升接口与并发代码质量；与 Qt 6.5.3、Open3D 0.20、ORT 1.20 头文件兼容 | 无 |
| Python（仅训练侧） | **3.11 x64** | PyTorch 2.6 官方轮子稳定支持；训练子进程独立解释器，随平台分发 | 打包体积（含 torch 约 2GB），可接受 |

### 1.2 框架与算法库

| 项 | 选型 | 版本 | 理由 | 风险与缓解 |
|---|---|---|---|---|
| UI 框架 | Qt | **6.5.3**（沿用 TubeInspectSimu `QtInstall=Qt_6.5.3`，模块 core;gui;opengl;openglwidgets;widgets） | SARibbon.props 原生绑定该版本；渲染用 QOpenGLWidget（openglwidgets 模块已在列）；稳定成熟 | 无升级必要；若未来升 Qt 需重编 SARibbon，MVP 不做 |
| Ribbon | **SARibbon**（复用 `E:/Hexagon/TubeInspectSimu/3rdparty/SARibbon`） | 随源码引入 | 四页签 Ribbon 的成熟实现，含暗色主题接口（见 §2.4） | SARibbon 以 git subtree 进本仓库 `3rdparty/SARibbon`，**禁改其源码**，主题差异全部经 QSS 覆盖 |
| 点云算法/IO 库 | **Open3D C++** | **0.20.0**（v1.2 由 0.19 升级） | ① IO 一站式：PLY/PCD/LAS/LAZ 读 + PLY/PCD 写；② SOR/ICP/法向估计/KDTree/下采样——经典基线直接落地；③ 预编译库 + `find_package(Open3D)` 开箱即用；④ 0.20 新增对称 ICP/NDT 配准 | **Open3D 只用于算法 DLL 内部与 IO 层，不进渲染路径**；升级 ABI 评估见 ADR-006/019。E57（用户已裁决 P1）：**不引入 libE57Format 依赖**，经 IO 格式扩展点（§1.3.1）接入 |
| 图像库 | OpenCV | **4.12.0 world**（v1.2 由 4.10 升级，复用 TubeInspectSimu `opencv_world4120.lib`） | 16bit PNG/TIFF 读写、深度图 CNN 预处理事实标准；4.12 world 已在既有工程验证，零迁移成本 | 与 Open3D 各自独立使用：OpenCV 仅做 2D 图像处理。不升 5.x（见 ADR-019） |
| 推理后端 1（默认主） | **ONNX Runtime** | **1.20.x**（CUDA 12 EP + CPU EP + **TensorRT EP**） | C++ API 稳定；CUDA EP 支持 sm_89；CPU EP 自动回退；训练产物（ONNX）零成本接入；TRT EP 提供低延迟路径 | ORT CUDA EP 要求驱动 ≥ CUDA 12.x 对应版本；大点云走分块推理（§5.4）防 OOM |
| 推理后端 2（兜底） | **LibTorch** | **2.6.0 cu126** | TorchScript 与难导出 ONNX 的 SOTA（如含自定义算子的 GeoTransformer 变体）兜底；与训练侧 PyTorch 2.6 同源 | 体积大（约 2.5GB）；**惰性加载**：仅所选算法声明 torch 后端时才 LoadLibrary |
| 推理后端 3（低延迟） | **TensorRT** | **10.4**（ORT 1.20 官方配套，CUDA 12.0–12.6） | 低延迟/高吞吐；ORT 1.20 内置 TRT EP 直接复用（默认路径），原生 TRT C++ API 后端按需启用 | engine 与 GPU/驱动/版本绑定需缓存到 E 盘；首次构建给进度；见 ADR-014 |
| 推理后端 4（经典基线） | **Open3D 内置 ML/几何算子** | 随 Open3D 0.20 | SOR/ICP/法向异常等经典基线走 Open3D 原生算子，无需外部模型文件；补齐"对比可信" | **MVP 源码编译**（BUILD_PYTORCH_OPS=ON）：PyTorch ops 可用、Windows TF ops 明确不支持；见 ADR-006 |
| CUDA | CUDA Toolkit | **12.6**（+ 强制 gencode `86;89`） | sm_89（4070 Ti SUPER）自 CUDA 11.8 即支持；PyTorch cu126 / ORT 1.20 / TRT 10.4 全矩阵一致；VS2022 全支持 | **完全可选依赖**：`find_package(CUDAToolkit)` 未找到 → CPU-only。**关键修正**：必须显式编 `compute_89,sm_89`（原工程仅 sm_75/sm_86 会在 4070 Ti SUPER 上报 no kernel image），见 ADR-013 |

### 1.3 点云 IO 具体分工

| 格式 | 读 | 写 | 说明 |
|---|---|---|---|
| PLY（binary LE / ASCII） | Open3D `o3d::io::ReadPointCloud` | **自研 PlyWriter** | 自研写出为携带任意标量场/labels 字段（P0-F-05 验收：CloudCompare 可打开） |
| PCD | Open3D | 自研 PcdWriter（binary compressed 可选） | 同上 |
| LAS | Open3D 0.20 | 不写 | 测绘场景只进不出 |
| LAZ（v1.2 新增） | Open3D 0.20（LASzip 支持） | 不写 | 与 LAS 同一 ReaderDescriptor，扩展名 `.laz` |
| OBJ / STL（v1.2 明确） | 复用 TubeInspectSimu `CloudIO`（只读引用，不改原工程） | STL 可写 | Mesh 仅做 IO/显示，几何内核不在 MVP（out-of-scope） |
| E57（P1，用户已裁决） | 经 IO 格式扩展点接入（§1.3.1），不引入 libE57Format 到 MVP 依赖 | 不写 | P1 实现时单独评估 reader 方案（Open3D 若自带则零成本） |

#### 1.3.1 IO 格式扩展点（用户裁决 E57→P1 的落地设计）

`PointCloudIO` 内部以**格式注册表**组织，不把格式硬编码进函数体：

```cpp
// io/PointCloudFormat.h —— 每个格式一个 ReaderDescriptor，静态注册
struct PointCloudFormat {
    QString     name;        // "ply" / "pcd" / "las" / "e57"(P1)
    QStringList extensions; // {".ply"} ...
    bool        canRead; bool canWrite;
    PcdvStatus  (*read)(const char* path, PointCloud& out, ProgressFn cb);
    PcdvStatus  (*write)(const char* path, const PointCloud& in, const ExportOptions& opt);
};
// PointCloudIO::read(path) = 按扩展名查表 → 分发；未知格式 → 明确错误码
```

P0 注册 PLY/PCD/LAS 三项；P1 新增 E57 只加一个注册项（可放独立 `io/E57Format.cpp` 甚至独立小 DLL），**调用方与 UI 文件对话框零改动**。深度图 IO（PNG/TIFF）走 OpenCV 独立通道，不进此注册表。
| 深度图 16bit PNG/TIFF | OpenCV `imread(IMREAD_UNCHANGED)` | 截图导出走 Qt | 元数据（尺寸/位深/数值范围）进属性面板（P0-F-04） |

### 1.4 基础库（复用 TubeInspectSimu 3rdparty）

| 项 | 版本 | 处置 | 理由 |
|---|---|---|---|
| Eigen | 3.4.0 | **沿用**（header-only） | 线性代数底座，3.4 是当前事实标准 |
| glm | 0.9.9.8 | **沿用** | GLSL 对齐数学库，渲染层专用 |
| spdlog | 1.14.x | **沿用** | 日志底座，封装 `common/Log.h` |
| rapidjson | 现有头文件 | **沿用** | 参数 schema / 训练协议 / 指标 JSON 解析 |
| googletest | 1.15 | **vcpkg 安装** | 测试框架 |
| cereal / Boost / CGAL / Assimp / RXMesh | — | **不引入** | 序列化统一 JSON+SQLite；Mesh/几何内核不在 MVP（P2-F-11）；减依赖面 |
| KdTree | TubeInspectSimu 现有 | **选择性移植进 common/** | CPU 最近邻，基线指标计算用 |

### 1.5 构建系统与包管理

| 项 | 选型 | 理由 |
|---|---|---|
| 构建系统 | **CMake ≥ 3.28**，generator "Visual Studio 17 2022"（v1.2 裁决：否定 TubeInspectSimu 的 .vcxproj/MSBuild 路线，见 ADR-018） | ① 6+ 构建目标（app + 3 DLL + tests + 可选 octree_cuda），.vcxproj 手工维护不可持续；② Open3D/ORT/LibTorch/TensorRT 官方均以 CMake find_package 分发；③ vcpkg 标准集成通道；④ CUDA 可选语言支持成熟；⑤ CMakePresets.json 已落 win-release/debug/cpu-only/ci-headless 四预设 |
| 包管理 | **vcpkg manifest 模式**管轻量依赖（gtest）；**官方预编译 zip** 管重依赖（Qt/CUDA/ORT/LibTorch/Open3D/OpenCV）——`tools/fetch_deps.ps1` 下载解压到 `external/` | vcpkg 编不动 CUDA 系重物；重物全部官方预编译，路径经 `cmake/Find*.cmake` 固化 |
| 构建输出 | `E:/Hexagon/ni_ai/out/build/<preset>/`；`VCPKG_DEFAULT_BINARY_CACHE=E:\Hexagon\ni_ai\out\vcpkg_cache` | C 盘零占用（硬约束） |

---

## 2. 工程结构

### 2.1 目录总览（仓库根 `E:/Hexagon/ni_ai/`）

```
E:/Hexagon/ni_ai/
├── docs/                          # PRD/UIUX/ARCHITECTURE/决策册（已有）
├── CMakeLists.txt                 # 顶层：app + 3 DLL + tests + octree_cuda(可选)
├── CMakePresets.json              # win-x64-release / debug / cpu-only 预设
├── vcpkg.json / vcpkg-configuration.json
├── cmake/                         # FindOnnxRuntime/FindLibTorch/FindOpen3D/PcdvMacros
├── 3rdparty/                      # SARibbon(git subtree)+eigen+glm+spdlog+rapidjson+KdTree 移植
├── external/                      # 官方预编译包落盘（不入 git），fetch_deps.ps1 管理
├── models/                        # 模型仓库（ModelRegistry 扫描：<algo_id>/<ver>/model.onnx+model.json）
├── training_data/                 # 公开数据集 + 用户数据登记（E 盘）
├── common/        # 公共层（主程序与 DLL 共用数据结构 + 契约头）
├── algo_sdk/      # 算法 DLL 接口契约（§4）
├── inference/     # 推理后端抽象层（§5）
├── io/            # 点云/深度图 IO + 导出
├── renderer/      # OpenGL 渲染引擎（§3）
├── app/           # 主程序（Ribbon/面板/页签控制器）
├── algorithms/    # pcdv_denoise / pcdv_register / pcdv_defect 三个 DLL
├── training/      # cpp/ 任务管理 + python/pcdv_train 训练管道（§6）
├── tests/         # gtest 套件 + 合成数据生成脚本
└── out/           # 构建输出（E 盘，gitignore）
```

### 2.2 完整文件列表（约 90 文件）

**根与构建（7）**

```
CMakeLists.txt
CMakePresets.json
vcpkg.json
cmake/FindOnnxRuntime.cmake
cmake/FindLibTorch.cmake
cmake/FindOpen3D.cmake
tools/fetch_deps.ps1               # 预编译包下载/解压到 external/（全落 E 盘）
```

**common/ 公共层（14）**

```
common/PcdvTypes.h                 # 全局错误码、版本宏
common/Point.h                     # SoA 布局描述
common/PointCloud.h / .cpp         # 点云实体：xyz/normals/rgb/labels + 多标量场（§7）
common/ScalarField.h / .cpp        # 标量场：min/max/NaN 计数/名称
common/DepthImage.h / .cpp         # 深度图实体：uint16 像素 + scale/offset 元数据
common/Se3.h                       # 复用 TubeInspectSimu PointCloud/Se3.h
common/Aabb.h                      # AABB（header-only）
common/AlgorithmResult.h / .cpp    # 算法输出包装：结果点云/变换/指标 JSON/来源
common/MetricsContainer.h / .cpp   # 指标键值容器 + 达标判定（阈值注入）
common/JsonParam.h / .cpp          # 参数 schema 解析 + 默认值 + 范围校验
common/CancellationToken.h         # std::atomic<bool> + 世代号
common/Log.h / .cpp                # spdlog 封装：分级 + Console 面板 sink
common/KdTree.h / .cpp             # CPU 最近邻（移植 TubeInspectSimu）
```

**algo_sdk/ 契约层（5，纯头 + 主程序侧加载器）**

```
algo_sdk/PcdvAlgoTypes.h           # POD 结构 + 错误码 + ABI 版本（§4.2）
algo_sdk/PcdvAlgoApi.h             # extern "C" 导出函数声明（§4.3）
algo_sdk/AlgoProvider.h / .cpp     # 主程序侧：QLibrary 加载单个 DLL
algo_sdk/ProviderRegistry.h / .cpp# 主程序侧：plugins/ 扫描、算法元信息聚合
```

**inference/ 推理抽象（8）**

```
inference/IInferenceBackend.h      # 后端接口（§5.2）
inference/OnnxRuntimeBackend.h / .cpp
inference/LibTorchBackend.h / .cpp # 惰性加载 LibTorch
inference/InferenceManager.h / .cpp# 设备枚举/GPU-CPU 回退/显存查询
inference/ModelRegistry.h / .cpp   # models/ 扫描、model.json 清单
inference/ChunkedRunner.h          # 大点云分块推理模板（§5.4）
```

**io/（7）**

```
io/PointCloudFormat.h            # IO 格式注册表（扩展点，E57 等新格式只加注册项，§1.3.1）
io/PointCloudIO.h / .cpp         # 格式分发：PLY/PCD/LAS 读（Open3D 后端）
io/PlyWriter.h / .cpp              # 自研二进制 PLY 导出（任意标量场/labels）
io/PcdWriter.h / .cpp              # PCD 导出
io/DepthImageIO.h / .cpp           # OpenCV：16bit PNG/TIFF 读
io/CsvExporter.h / .cpp            # 指标 CSV 导出
```

**renderer/（19 + 5 shader）**

```
renderer/RenderEngine.h / .cpp     # 绘制编排、可见性遍历、点预算控制
renderer/OctreeLod.h / .cpp        # LOD 八叉树（CPU 并行构建，§3.2）
renderer/OctreeLodCuda.h / .cu     # 可选：CUDA Morton 基数排序加速建树
renderer/Camera.h / .cpp           # 透视/正交、view/proj、fit-bbox
renderer/CameraController.h / .cpp# 轨道/平移/缩放/六视图/拾取射线
renderer/RenderObject.h / .cpp    # 绑定 PointCloud + OctreeLod + 着色状态
renderer/PointRenderer.h / .cpp   # per-node VBO + draw indirect 汇聚绘制
renderer/GridAxisRenderer.h / .cpp# 网格 + 坐标轴（G 键）
renderer/SelectionRenderer.h / .cpp# 框选矩形/点选圆环脉冲
renderer/ColorMapLut.h / .cpp     # 五套 LUT → 256x1 RGBA 纹理
renderer/ShaderManager.h / .cpp   # 编译/缓存/热重载
renderer/GlViewportWidget.h / .cpp# QOpenGLWidget 子类（GL 4.3 core）
renderer/ViewportLayoutWidget.h/.cpp # 单/双/四视口 + 分割条 + 相机链接
renderer/ColorRulerWidget.h / .cpp # 贴视口右缘色卡
renderer/HudOverlay.h / .cpp       # HUD：Qt 透明覆盖层（§3.6）
renderer/shaders/points.vert / points.frag / grid.vert / grid.frag / selection.frag
```

**app/ 主程序（23）**

```
app/main.cpp                       # QSurfaceFormat 4.3core、高 DPI、元类型注册
app/MainWindow.h / .cpp            # 四区布局、DockWidget、快捷键 1/2/3/4/F/G/Esc
app/ThemeManager.h / .cpp          # SARibbon 主题 + QSS Token 注入（§2.4）
app/resources/design-tokens.json   # UIUX §3 Token 唯一事实源（QRC :/design/；design-system/ 为同源镜像）
app/RibbonSetup.h / .cpp           # 四页签 + Panel 组构建（UIUX §6）
app/SceneDocument.h / .cpp         # 实体容器：分组(原始|结果)/选中/信号
app/DBTreeModel.h / .cpp           # QAbstractItemModel 包装
app/DBTreeWidget.h / .cpp          # 树视图 + 拖拽(源/目标槽位) + 右键菜单
app/PropertiesPanel.h / .cpp       # 上下文属性面板（文件页签）
app/AlgorithmParamForm.h / .cpp    # param_schema JSON → 动态参数表单
app/MetricsPanel.h / .cpp          # mono 数值 + 状态色 + 达标判定
app/ConsoleWidget.h / .cpp         # 日志面板（分级着色）
app/StatusBarWidget.h / .cpp       # 状态灯/进度/GPU 显存/FPS
app/GpuStatusMonitor.h / .cpp       # 显存/设备名 1Hz 采集
app/FilePageController.h / .cpp    # 导入导出/视图控制/渲染控制
app/DenoisePageController.h / .cpp  # 去噪页签：算法选择/执行/分屏对比
app/RegisterPageController.h/.cpp  # 配准页签：源目标槽位/红绿叠加
app/DefectPageController.h / .cpp  # 缺陷页签：高亮开关/OK-NG
app/AlgoJobRunner.h / .cpp         # 算法任务异步执行器（§4.5）
app/TrainingDialog.h / .cpp       # 训练任务对话框
app/ReportExporter.h / .cpp        # P1-F-07 HTML 报告
app/ExperimentHistory.h / .cpp     # P1-G-04 SQLite 指标历史
```

**algorithms/ 三个 DLL（约 24）**

```
algorithms/pcdv_denoise/  : CMakeLists.txt, DllMain.cpp, DenoiseProvider.cpp,
  AlgoDMRDenoise.h/.cpp（P0-D-01）, AlgoImplicitSurface.h/.cpp（P0-D-02）,
  AlgoSorBaseline.h/.cpp（P0-D-03）, DenoiseMetrics.h/.cpp（P0-D-04）, DenoisePreprocess.h/.cpp
algorithms/pcdv_register/ : CMakeLists.txt, DllMain.cpp, RegisterProvider.cpp,
  AlgoGeoTransformerIcp.h/.cpp（P0-R-01）, AlgoPointDsc.h/.cpp（P0-R-02）,
  AlgoIcpBaseline.h/.cpp（P0-R-03）, RegistrationMetrics.h/.cpp（P0-R-04）
algorithms/pcdv_defect/    : CMakeLists.txt, DllMain.cpp, DefectProvider.cpp,
  AlgoPointNet2Seg.h/.cpp（P0-B-01）, AlgoDepthCnn.h/.cpp（P0-B-02）,
  AlgoNormalAnomaly.h/.cpp（P0-B-03）, DefectMetrics.h/.cpp, DefectPostprocess.h/.cpp
```

**training/（C++ 2 + Python 9）**

```
training/cpp/TrainingManager.h / .cpp   # QProcess 生命周期/心跳/中止（§6.2）
training/cpp/TrainingProtocol.h / .cpp  # JSON-lines 协议编解码（§6.3）
training/python/pcdv_train/__init__.py
training/python/pcdv_train/entry.py           # 协议主循环
training/python/pcdv_train/train_denoise.py  # DMR-Denoise（MIT）
training/python/pcdv_train/train_geotrans.py # GeoTransformer（MIT，4×4 直接输出）
training/python/pcdv_train/train_segment.py  # PointNet++ 分割
training/python/pcdv_train/dataset_prep.py    # 数据集下载+合成加噪+划分
training/python/pcdv_train/export_onnx.py    # checkpoint → ONNX + model.json
training/python/requirements.txt
```

**tests/（7）**

```
tests/CMakeLists.txt
tests/test_pointcloud_io.cpp   # PLY/PCD/LAS 往返 + 10M 点性能
tests/test_octree_lod.cpp      # 建树/LOD 预算/裁剪
tests/test_algo_sdk.cpp        # 契约 ABI/参数校验/中止令牌
tests/test_inference_backends.cpp
tests/test_metrics.cpp         # 指标口径（合成 GT 用例）
tests/tools/gen_synth_data.py  # ModelNet40 采样+噪声/缺陷注入（QA 回归集）
```

### 2.3 模块依赖方向（禁止反向依赖）

```
app ──► renderer ──► common        （renderer 不依赖 Open3D，只碰 GL/GLM）
 ├─► io ──► common, Open3D/OpenCV
 ├─► algo_sdk ──► common
 ├─► inference ──► common, ORT/LibTorch(惰性)
 ├─► training/cpp ──► common
 └─► algorithms/* ──► algo_sdk, common, inference(仅头), Open3D/OpenCV/ORT
                       （三个 DLL 互不依赖）
```

### 2.4 SARibbon 主题注入机制（回答 UIUX §12 问题一）

**双层机制：**

1. **原生层**：`SARibbonBar::setTheme(...)` 切到 SARibbon 内置暗色主题（Office 暗色系），保证 Ribbon 骨架（页签栏/面板背景/边框）先有正确底色，避免与 QSS 硬对抗；
2. **Token 层**：`ThemeManager` 启动时读 `app/resources/design-tokens.json`（打包路径 `:/design/design-tokens.json`，UIUX §3 的机器可读版，**唯一事实源**；`design-system/design-tokens.json/.css` 与其逐项同步），运行时生成并应用：
   - 全局 `QApplication::setStyleSheet(QSS)`：覆盖非 Ribbon 控件（DockWidget/树/滚动条/输入框 focus 边框/进度条/状态灯，UIUX §10 全部状态）；
   - C++ `Theme::token("viewport-bg-1")` 查询：渲染器、色卡、HUD 等"QSS 管不到"处直接读 Token——**保证零硬编码颜色**（UIUX §11 禁令 3 落地）。

QSS 运行时生成（非构建期），未来浅色主题（P2-G-05）只需换 tokens.json。图标锁定 Lucide 统一描边风格（`resources/icons/lucide/` 官方 42 个 + `resources/icons/lucide-extended/` 扩展 4 个）：全部 `viewBox="0 0 24 24"`、`fill="none"`、`stroke="currentColor"`、`stroke-width="2"`，禁止 `fill="currentColor"` 填充图形，QSS color 控制变色（UIUX §9/§12）。

**Lucide 扩展图标归属与打包（对齐 UIUX §9.1，v1.2 补充）**：Lucide 原生缺失的工业语义图标（`point-cloud`、`axis-3d`、`brain-circuit`、`gauge` 等）按 Lucide 24px 网格 / 2px 描边规范自绘，统一放 `resources/icons/lucide-extended/`，与官方 `resources/icons/lucide/` 同属一套 Lucide 体系（不引入第二图标库）。两者均由 `app/resources.qrc` 以前缀 `/icons/lucide/` 与 `/icons/lucide-extended/` 收录，C++ 侧经 `QIcon(":/icons/lucide/...")` / `QIcon(":/icons/lucide-extended/...")` 引用；Phase 3 前端落地时 UIUX §9.1 清单逐项对照，禁止缺项或以 emoji 顶替（P0-1）。

### 2.5 构建目标与产物

| CMake 目标 | 类型 | 产物 | 说明 |
|---|---|---|---|
| `pcdv_app` | WIN32 GUI exe | `out/install/pcdv.exe` | 链 Qt/SARibbon/renderer/io/inference/algo_sdk/training |
| `pcdv_octree_cuda` | STATIC（可选） | CUDA 建树加速 | `CUDAToolkit` 未找到则整目标跳过 |
| `pcdv_denoise` / `pcdv_register` / `pcdv_defect` | SHARED | `out/install/plugins/pcdv_*.dll` | ProviderRegistry 启动扫描加载 |
| `pcdv_tests` | exe | gtest 套件 | 同 app 减 Widgets |

---

## 3. 渲染引擎设计

### 3.1 总体管线

```
PointCloud(SoA) ─异步建树(并行/CUDA可选)→ OctreeLod
OctreeLod ─惰性 per-node VBO 上传→ GPU
每帧: Camera → 视锥裁剪 + 点预算 LOD 选择 → 可见节点列表
    → glMultiDrawElementsIndirect 批量绘制（点绘制单次 draw call）
    → points.vert/frag：LUT 纹理着色 + 法向 headlight + 缺陷脉冲
Qt 覆盖层: HudOverlay(QPainter) + ColorRulerWidget + SelectionRenderer
```

### 3.2 LOD 八叉树（P0-E-01）

**构建**（点云加载完成后异步执行，不阻塞 UI，进度进状态栏）：

1. 计算 AABB → 64 位 Morton 码（xyz 各 21 bit）；
2. 按 Morton 码**基数排序**：CUDA 路径用 CUB DeviceRadixSort（sm_89 上 50M 点 < 1s），CPU 路径 `std::sort(std::execution::par)`——排序后点在内存中天然按八叉树叶序排布，**免指针建树**；
3. 自顶向下按排序区间切分：叶节点目标 ≤ 4096 点，深度上限 12；
4. 每节点预计算：AABB、包围球、**LOD 代表点集**（对本节点区间均匀 stride 下采样至 ≤ 1024 点，确定性可复现）。

**渲染选择（每帧）**：

- 前序遍历 + 视锥剔除（node AABB vs frustum）；
- LOD 判据：`node_diag / camera_distance < pixel_error_threshold` 时该节点用代表点集绘制，否则下钻；
- **全局点预算**（默认 8M，可调）：预算超限时自适应提高 pixel_error_threshold 降级 → 保证 30 FPS（P0-E-01 验收）；HUD 显示"当前渲染点数 / 总点数 / LOD 深度"。

**数据驻留与更新**：

- **几何 VBO：每叶节点一个 VBO**（首次可见时惰性上传 + LRU 驱逐）；代表点集单独小 VBO——几何不变则终身复用；
- **属性 SSBO**：标量场/labels/缺陷高亮走独立 SSBO——算法输出标量场变化时**只重传属性 SSBO，不动八叉树**（去噪/分割结果的刷新路径，§8 时序图②的核心）；
- 几何变化（新结果点云）→ 为新实体建新树，老实体保留在 DB Tree 供对比；
- 删除实体 → 释放 VBO 池（LRU 驱逐兜底）。

### 3.3 GLSL Shader 架构

| Shader | 职责 | 关键点 |
|---|---|---|
| `points.vert` | MVP 变换、`gl_PointSize = user_size * proj_scale / w`（距离衰减）、per-point 属性传递 | uniform 块：ViewProj / PointSize / Time |
| `points.frag` | ① RGB / 法线 / 标量(LUT) / 强度 / 分类 五模式；② LUT：`texture(lut, clamp(v,vmin,vmax))`，**NaN/越界 → 中灰 #6B7684**；③ 法向 headlight；④ 缺陷脉冲：`label>0` 时 alpha 随 `sin(2π·t/0.8s)` 脉动（800ms 循环，UIUX §8 唯一功能性动效，uniform Time 驱动）；⑤ 圆点 sprite：`length(gl_PointCoord-0.5)>0.5 → discard` | discard 保证 CloudCompare 风格圆点 |
| `grid.vert/frag` | 地面网格 + 三色坐标轴 | --grid-line 色，随视距淡出 |
| `selection.frag` | 点选 6px accent 圆环（150ms 单次脉冲）、框选半透明矩形 | 混合层最后绘制 |

ColorMap LUT：`ColorMapLut` 在 CPU 生成 256×1 RGBA 纹理（viridis/turbo/coolwarm/灰度/定性 8 色），切换 = 重传 1KB 纹理；色卡 widget 读同一 LUT 数组（单一来源，P0-E-03 联动验收）。

### 3.4 相机与交互（P0-E-02/04/05，对标 CloudCompare）

- **Camera**：轨道模型（pivot + 球坐标 + 距离）+ 透视/正交切换；`fitAABB()`（F 键）；六视图 + 等轴测 = 预设球坐标；
- **CameraController**（事件过滤器挂 GlViewportWidget）：左键旋转 / 中键平移（Space+左键备用）/ 滚轮以指针为锚点缩放 / Alt+左键框选 / Ctrl+左键点选；
- **点选拾取**：CPU 侧射线遍历八叉树（包围球相交剪枝 → 叶内逐点投影距离 ≤ 6px），返回最近点索引——**不做 GPU ID picking**（点云场景 readback 慢且打断管线）；
- **框选**：屏幕矩形 → 反投影空间四棱锥 → 八叉树区间查询 → 点数/AABB 统计进属性面板（US-07）；
- **多视口与相机链接**：`ViewportLayoutWidget` 用 QSplitter 组 1/2/4 个 `GlViewportWidget`（同顶层窗口内 QOpenGLWidget 自动共享 GL 上下文与 VBO 资源）；相机链接 = `cameraChanged` 信号在链接组内广播（可断开，P0-E-04）；去噪/配准页签默认双视口 + 4px accent 分割条（P0-D-05）。

### 3.5 渲染数据流（50M 点吞吐）

50M 点 × 3 float = 600MB xyz + 属性 SSBO ≤ 800MB——16GB 显存放得下全量，但 **LOD 才是保帧率的手段**：可见节点惰性上传 + 点预算限流，常驻显存 ≈ 预算上限 × 属性带宽（约 200MB 级）。上传走 `glBufferSubData` 增量，从构建线程经 `QMetaObject::invokeMethod` 回 GL 线程提交（GL 上下文只在 GL 线程触碰）。

### 3.6 HUD 绘制归属（回答 UIUX §12 问题二）

**结论：HUD（坐标/FPS/点数/LOD 信息、色卡、框选矩形提示）全部由 Qt 透明覆盖层（`HudOverlay`，QPainter + JetBrains Mono）绘制，不进 GL 管线。** 理由：

1. 文本渲染是 Qt 强项（mono 字体、AA、主题 Token 直读），GL 文字渲染需引入 SDF/贴图库（额外依赖 + 主题联动断裂）；
2. HUD 内容更新频率（≥1Hz，FPS 最多 4Hz 节流）远低于帧率，独立 overlay 不触发视口重绘（`update()` 独立区域）；
3. GL 管线保持纯数据绘制，状态机不被文字/混合污染——符合"渲染层只依赖 GL/GLM"的模块纪律；
4. 点选圆环脉冲等**几何叠加**仍走 GL（SelectionRenderer），与文字层职责分离。

---

## 4. 算法 DLL 接口契约（关键交付物）

### 4.1 设计原则

| 决策 | 选择 | 理由 |
|---|---|---|
| 导出方式 | **extern "C" 函数族 + POD 结构，C ABI** | ① 主程序与 DLL 可各自重编译不破坏兼容（ABI 稳定）；② AOI 集成方（US-08）不需要 MSVC 特定 ABI；③ 避免 C++ 类跨 DLL 边界的 STL/异常/内存分配器问题 |
| 数据交换 | **SoA 裸指针 + 长度，DLL 内部分配结果、调用方用 free 函数释放** | 零拷贝、无序列化开销；内存所有权单向清晰 |
| 参数传递 | **JSON 字符串 + 每算法独立 param_schema** | 参数集随算法演进（P1 增算法不改 ABI）；schema 驱动 UI 动态表单（AlgorithmParamForm） |
| 执行模型 | **DLL 同步执行；异步/中止由主程序 AlgoJobRunner 包装**（QThread + CancellationToken） | DLL 保持简单可单测；中止 = 主程序置 cancel_flag，DLL 在分块边界轮询（≤2s 生效，P0-G-02） |
| 加载机制 | **QLibrary + 统一 C 函数族**（Provider 插件），扫描 `plugins/` | 新增算法 DLL 零改主程序 |
| GPU 资源 | **DLL 内自持推理后端**（链接 ORT/LibTorch），经 `InferenceManager` 传设备偏好 | DLL 独立可部署（AOI 集成方拿到 DLL 即用） |

### 4.2 头文件级契约（algo_sdk/PcdvAlgoTypes.h + PcdvAlgoApi.h）

> **最终契约声明（v2.1）**：本节代码块为架构概览。头文件级实现级契约（字节对齐、内存所有权、完整字段注释、`offsetof` 编译期断言）以 **`docs/api/ALGO_SDK.md` 为准**；二者若有签名差异，以 ALGO_SDK.md 为准并先改 Spec。

```cpp
// ============ PcdvAlgoTypes.h（纯 C POD，主程序与 DLL 共用） ============
#pragma once
#include <stdint.h>

#define PCDV_ALGO_ABI_VERSION 1

typedef enum PcdvStatus {              // Spec §5.2 六值枚举（v2.1 契约对齐）
    PCDV_OK                      = 0,  // 执行成功
    PCDV_ERR_INVALID_ARG         = 1,  // abi_version 不符 / params_json 不符 schema / 空指针
    PCDV_ERR_NO_MODEL            = 2,  // models/ 下找不到模型
    PCDV_ERR_BACKEND_UNAVAILABLE = 3,  // 所选后端不可用且无 CPU 回退路径
    PCDV_ERR_EXEC_FAILED         = 4,  // 推理内核异常 / OOM / 数值错误
    PCDV_ERR_ABORTED             = 5   // cancel_flag 置 1，分块边界主动中止
} PcdvStatus;
// 注：旧 9 值枚举中的 UNSUPPORTED_INPUT / OUT_OF_MEMORY / INTERNAL / TIMED_OUT / CANCELLED
//     已按映射并入六值；完整映射表见 docs/api/ALGO_SDK.md §10。

typedef enum PcdvDevice { PCDV_DEVICE_AUTO = 0, PCDV_DEVICE_GPU = 1, PCDV_DEVICE_CPU = 2 } PcdvDevice;

// 点云输入（SoA，主程序内存，只读）
typedef struct PcdvPointBuffer {
    const float*    xyz;      // [3N]，x,y,z 交错
    const float*    normals; // [3N] 或 NULL（算法需要时由 DLL 自行估计）
    const float*    scalar;  // [N]  或 NULL
    const uint8_t*  labels;   // [N]  或 NULL
    uint64_t        count;
} PcdvPointBuffer;

// 深度图输入（16bit，PcdvDepthImage::depth_mm = raw*scale+offset）
typedef struct PcdvImageBuffer {
    const uint16_t* depth;    // [w*h]
    uint32_t w, h;
    float    scale, offset;   // 物理(mm)换算；0,0 = 未知（算法按归一化处理）
} PcdvImageBuffer;

// 进度回调 + 中止令牌（主程序侧实现）
typedef void (*PcdvProgressFn)(void* user, double ratio /*0..1*/, const char* stage);

typedef struct PcdvJobContext {
    void*               progress_user;
    PcdvProgressFn      progress;        // 可 NULL
    const volatile int32_t* cancel_flag; // 主程序置 1 请求中止；DLL 在分块边界轮询
    const char*         job_dir;         // 本次任务工作目录（中间文件）
    const char*         model_dir;       // 模型仓库根（models/）
    const char*         device_hint_json;// {"backend":"ort|torch","device":"gpu|cpu"} 可 NULL=AUTO
} PcdvJobContext;

// 请求：一次算法执行的全部输入
typedef struct PcdvAlgoRequest {
    uint32_t          abi_version;   // 必填 = PCDV_ALGO_ABI_VERSION，不符返回 INVALID_ARG
    const char*       algorithm_id;  // 如 "denoise.dmrdenoise" / "register.geotrans-icp"
    const char*       params_json;  // 已按 schema 校验的参数
    PcdvDevice        device;        // AUTO = GPU 优先, 失败回 CPU
    PcdvPointBuffer   input;        // 主输入（源点云）
    PcdvPointBuffer   secondary;    // 配准目标点云 / 去噪参考 GT（可空）
    PcdvImageBuffer   depth;        // 深度图输入（可空，depth.depth=NULL 表示无）
    PcdvJobContext    ctx;
} PcdvAlgoRequest;

// 输出：DLL 分配，调用方经 pcdv_algo_free_output 释放
typedef struct PcdvAlgoOutput {
    float*      out_xyz;      // [3M]
    float*      out_scalar;   // [M]（逐点标量场：残差/置信度/异常分）
    uint8_t*    out_labels;   // [M]（逐点类别）
    uint64_t    out_count;    // M
    float       transform[16];// 配准 4x4 行主序；非配准算法 = 单位阵
    char*       metrics_json; // 指标+运行记录（见 §4.4 格式），DLL 分配
    char*       log_text;     // 算法过程日志（可选，进 Console）
} PcdvAlgoOutput;
```

```cpp
// ============ PcdvAlgoApi.h（每个 DLL 导出同一函数族） ============
#pragma once
#include "PcdvAlgoTypes.h"

#if defined(PCDV_BUILDING_DENOISE_DLL)  // 每个 DLL 定义各自宏
#  define PCDV_API extern "C" __declspec(dllexport)
#else
#  define PCDV_API extern "C" __declspec(dllimport)
#endif

PCDV_API uint32_t    pcdv_algo_abi_version(void);            // 必须 == PCDV_ALGO_ABI_VERSION
PCDV_API const char* pcdv_provider_id(void);                 // "pcdv.denoise" / "pcdv.register" / "pcdv.defect"
PCDV_API const char* pcdv_list_algorithms(void);             // JSON 数组，见 §4.4 元信息 schema
PCDV_API const char* pcdv_param_schema(const char* algo_id); // JSON schema（rapidjson 兼容子集）
PCDV_API PcdvStatus  pcdv_algo_execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out);
PCDV_API void        pcdv_algo_free_output(PcdvAlgoOutput* out);
PCDV_API PcdvStatus  pcdv_provider_selftest(const char* model_dir, char* report, size_t report_cap);
// selftest：启动时 ProviderRegistry 调用——探测设备/清点可用模型/报告缺失依赖（进 Console WARN）
```

### 4.3 算法元信息（pcdv_list_algorithms 返回的 JSON）

```json
[
  {
    "id": "denoise.dmrdenoise",
    "name": "DMR-Denoise（深度学习）",
    "kind": "denoise | register | defect",
    "type": "dl | classic",
    "description": "可微流形重建去噪，回归干净曲面",
    "backend": "ort",                     // ort | torch | none(经典)
    "input_kinds": ["pointcloud"],
    "needs_secondary": false,             // 配准需 true；有 GT 评估时可给参考
    "param_schema_ref": "denoise.dmrdenoise/v1",
    "model_dir": "denoise.dmrdenoise", // models/ 下相对目录
    "metrics": ["chamfer","p2p_mse","residual_std","point_ratio","elapsed_ms"]
  }
]
```

### 4.4 metrics_json 输出格式（MetricsContainer 反序列化口径）

```json
{
  "algorithm_id": "denoise.dmrdenoise",
  "params": { /* 参数快照 */ },
  "device": {"backend":"ort","device":"gpu","name":"RTX 4070 Ti SUPER"},
  "data": {"input":"pointcloud_0042.ply","points_in":48235902,"points_out":48100022},
  "metrics": [
    {"key":"chamfer","value":0.0231,"unit":"mm","threshold":0.0500,
     "pass":true,"higher_is_better":false},
    {"key":"elapsed_ms","value":18432,"unit":"ms","pass":null}   // null = 报告值
  ]
}
```

### 4.5 主程序侧加载与执行

```
ProviderRegistry（启动时）
  └─ 扫描 plugins/*.dll → QLibrary::load → 校验 abi_version + provider_id
      → 解析 list_algorithms → 聚合为全局算法目录（下拉框数据源）

AlgoJobRunner（每次执行）
  ├─ 组装 PcdvAlgoRequest（SceneDocument 实体 → SoA 指针；params 经 JsonParam 按 schema 校验）
  ├─ QThread 池取线程 → pcdv_algo_execute(req, &out)（阻塞执行于工作线程）
  ├─ progress 回调 → queued signal → StatusBarWidget 进度条 + MetricsPanel
  ├─ CancellationToken.cancel() → 置 cancel_flag=1 → DLL 返回 PCDV_ERR_ABORTED（≤2s，P0-G-02）
  └─ 完成 → PcdvAlgoOutput → AlgorithmResult（wrap 输出缓冲）→ SceneDocument::addResult()
      → DB Tree "结果"分组 + 属性 SSBO 重传 + 视口刷新 + MetricsContainer 达标判定
```

---

## 5. 推理后端抽象

### 5.1 目标（P0-G-01，v1.2 升级为四后端）

**四种推理后端全部支持、4 选 1 全局生效**：libtorch / ONNX Runtime GPU / TensorRT / Open3D 内置 ML；统一 `IInferenceBackend` 抽象扩为四可插拔实现，**禁止四套重复业务逻辑**（头号硬约束）；设备（GPU/CPU）自动检测与回退；无 CUDA 机器全功能可用。UI 后端下拉与状态栏沿用 UIUX §6.6（默认 ONNX Runtime GPU）。

### 5.2 接口分层（v1.2 四实现）

```
IInferenceBackend  // Spec §5.4 五方法契约：status() / loadModel(spec) / bind(stream,in,out) / runAsync() / wait()
  // 扩展接口（非 Spec 强制，供 InferenceManager 内部使用）：name()/probeGpu()/run()（同步便捷）/queryGpuMemory()
  //   —— status() 覆盖 available()+probeGpu() 的就绪语义；loadModel() 对应原 load()；
  //      同步 run() 由 runAsync()+wait() 组合覆盖；显存查询归入 status() 扩展字段。
  //   实现级定义见 docs/api/BACKEND_STATUS.md §1（以 Spec 为准）。
  ├─ OnnxRuntimeBackend   // Ort::Env + SessionOptions；CUDA EP → TRT EP（可选）→ CPU EP 回退；默认主后端
  ├─ LibTorchBackend      // torch::jit::load；DLL 惰性加载（首用才 LoadLibrary）；难导出 ONNX 的 SOTA 兜底
  ├─ TensorRTBackend      // 默认经 ORT TRT EP 落地；原生 nvinfer1 IExecutionContext::enqueueV3(stream) 按需启用；engine E 盘缓存
  └─ Open3dMlBackend      // 源码编译 Open3D-ML（BUILD_PYTORCH_OPS=ON）：PyTorch 算子 + 几何算子；TF ops 不支持（见 ADR-006）

InferenceManager（单例）
  ├─ 设备枚举：cudaGetDeviceCount + cudaGetDeviceProperties → 设备名（无 CUDA → WMI/DXGI 回退）
  ├─ 显存查询：cudaMemGetInfo → GpuStatusMonitor 1Hz 轮询
  ├─ 主 CUDA stream：单例 non-blocking stream，四后端共享，前后处理 kernel 与推理同 stream 串行（见 §5.3.1）
  ├─ load(modelDesc, pref) → 依 modelDesc.backend 选后端 → 回退链 [GPU+ORT → CPU+ORT → GPU+Torch → CPU+Torch → Open3D]；
  │    某后端 available()==false（库缺失/无 ML ops）自动跳过；在途任务用旧模型引用计数保护 → 模型热替换不中断
  ├─ backend_status() → vector<BackendStatus>{id, ready, reason, device, modelFilePresent, engineFilePresent, cudaAvailable}
  │    【UI↔架构契约】UIUX §6.6 后端下拉的就绪灯（success/warn 灰化）与状态栏显示**只依赖此接口**，不做硬编码探测
  └─ 状态栏上报：当前后端/设备（P0-G-01 验收）

ModelRegistry
  └─ 扫描 models/<algo_id>/<version>/{model.onnx|model.pt|engine, model.json}
     model.json：{backend∈{ort,torch,trt,open3d}, input_spec, output_spec, classes[](缺陷类名表), sha256, trained_at}
     → 算法下拉"已就绪/缺模型"状态；训练完成后新模型目录即被自动发现（US-04 闭环）
```

**后端标识映射（UI↔架构契约，对齐 UIUX §6.6）**：UI 显示名↔`device_hint_json.backend` 内部标识——ONNX Runtime GPU=`ort`（默认）、LibTorch=`torch`、TensorRT=`trt`、Open3D 内置 ML=`open3d`。（UIUX §6.6 表内另有 `ort-gpu`/`libtorch`/`tensorrt`/`open3d-ml` 展示级标识，两者映射以本节为准，Phase 1 一致性检查核对。）

### 5.3 张量桥接

为避免四套张量类型污染算法代码，定义轻量 `TensorView`（裸指针 + shape + dtype + device + memKind），各 Backend 的 `bind()`/`run()` 接受/返回 TensorView：ORT 路径用预分配 device buffer + `Ort::IoBinding`（CUDA EP 传 `user_compute_stream`），零拷贝；LibTorch 路径 `torch::from_blob` 包装同一 device 指针；TRT 路径 `setInputTensorAddress`/`setOutputTensorAddress` 指向同一 buffer；Open3D 路径用其几何/Tensor 设施。**四后端共享同一块输入/输出 device buffer，不各自拷贝。**

#### 5.3.1 CUDA stream 共享与线程并发（v1.2 新增）

- `InferenceManager` 持有单例主 CUDA stream（`cudaStreamCreateWithFlags(cudaStreamNonBlocking)`）；四后端推理与前后处理 kernel 均提交到该 stream，串行保序，避免多 stream 隐式同步；
- ORT 经 `OrtCUDAProviderOptionsV2` 的 `user_compute_stream` + `do_copy_in_default_stream=0` 注入；libtorch 经 `at::cuda::getCurrentCUDAStream()`；TRT 经 `enqueueV3(stream)`；Open3D 经其 stream 接口；
- 推理在工作线程执行，UI 线程零阻塞；结果回传经 `QMetaObject::invokeMethod(Qt::QueuedConnection)` 投回 GL 线程写属性 SSBO（**CUDA-GL 直接互操作 MVP 不做**，见 §5.5 / ADR-010 沿用）；
- 跨 stream 同步用 `cudaEvent`，`runAsync()` + `wait(timeoutMs)` 提供异步/显式同步双模式；`CancellationToken` 在分块/层边界轮询（≤2s 生效）。

#### 5.3.2 模型格式转换链路（v1.2 新增）

```
Python 训练 (PyTorch 2.6 / cu126)
  ├─→ .onnx ──────────────→ ORT (CUDA EP / CPU EP)          [主链，默认]
  │              └─→ TRT engine（ORT TRT EP 首次构建或 trtexec 预构建，缓存 E 盘）→ TensorRT 后端
  ├─→ .pt (TorchScript) ──→ libtorch 后端（难导出 ONNX 的自定义算子模型）
  └─→ Open3D 算子（经典基线 SOR/ICP/法向异常，无需外部模型文件）
训练完成 → export 脚本产出对应格式 → models/<algo_id>/<ver>/ → ModelRegistry rescan → UI 下拉即时可用
```
转换脚本随 `training/python/pcdv_train/export_*.py` 交付；流水线选型理由见 ADR-017。

#### 5.3.3 显存峰值与惰性加载（v1.2 新增，细节见 §5.5 / ADR-012）

四后端**不会同时在显存**——任一时刻只加载所选模型声明的那一个后端；未用后端零显存/零库加载。峰值 = 渲染常驻（LOD 点预算 < 300MB）+ 单块推理（≤250k 点）+ 单后端 workspace/权重（< 1~2GB）；50M 点全量 GPU 常驻会 OOM，故按 §5.4 分块。剩余显存 < 2GB 自动减半 BLOCK。

### 5.4 大点云分块（ChunkedRunner，50M 点不 OOM 的关键）

```
for (chunk : 均匀/空间连续分块, 每块 ≤ BLOCK(如 250k 点)):
    preprocess(chunk) → backend->run(chunk) → postprocess(chunk) → 写回输出缓冲
    progress(ratio = done/total)；if (cancel_flag) return CANCELLED
```

- 分块顺序按 Morton 序（八叉树叶子序）——空间连续，邻域特征（如 DMR-Denoise 的流形邻域特征）跨块误差最小；
- 显存水位监控：`InferenceManager` 报告剩余显存 < 阈值 → 自动减半 BLOCK；
- 缺陷分割的连通域后处理（DefectPostprocess）在全量输出上一次执行。

### 5.5 后端就绪查询契约与渲染互操作（v1.2 新增）

**`InferenceManager::backend_status()`（UI↔架构硬契约）**：返回四后端就绪状态，UI 后端下拉就绪灯与灰化（UIUX §6.6）**只依赖此接口**，不做硬编码探测：

```cpp
struct BackendStatus {
    const char* id;              // "ort" | "torch" | "trt" | "open3d"
    bool  ready;                 // 可选用
    const char* reason;          // 未就绪原因（无 CUDA / 缺库 / 无模型 / 无 engine）
    bool  cudaAvailable;         // cudaGetDeviceCount>0
    bool  modelFilePresent;      // 对应格式模型文件存在（.onnx/.pt/engine）
    bool  engineFilePresent;     // TRT engine 已构建（仅 trt 有意义）
    const char* device;          // "GPU" / "CPU"
};
std::vector<BackendStatus> backend_status();   // 切换后端/启动/训练完成后刷新
```

就绪判定规则：`ort` = ORT 库在 + `.onnx` 在（GPU 需 cudaAvailable，否则 CPU EP 仍 ready）；`torch` = libtorch 可加载 + `.pt` 在；`trt` = NVIDIA 驱动 + engine 已构建（未构建→warn，执行时给首次构建进度）；`open3d` = Open3D 模块可用（经典基线无需模型文件）。

**CUDA-GL 互操作**：MVP **不做** device→VBO 零拷贝（QOpenGLWidget GL 上下文在 GL 线程、CUDA stream 在推理线程，多视口 `QOpenGLContextGroup` 共享下 map 时序复杂、易花屏）；用 pinned staging buffer + `cudaMemcpyAsync` → `cudaStreamSynchronize` → queued invoke → `glBufferSubData` 刷新属性 SSBO（几何/VBO 不动）。P1 单视口确定性 map/unmap 场景再评估。见 ADR-010。

---

## 6. 训练管道架构（P1-T-01/02/03，OPEN-DECISIONS #3 裁决落地）

### 6.1 形态裁决

**Python 子进程训练管道 + C++ 平台内任务管理。** 理由：

1. 三个 SOTA（DMR-Denoise / GeoTransformer / PointNet++）的公开实现全部是 PyTorch Python 生态，C++ 重写训练等于重做研究工程，风险不可控；
2. LibTorch C++ 训练缺数据增强/学习率调度/分布式等训练设施，维护成本远高于子进程方案；
3. 子进程天然隔离：训练崩溃不伤主程序；GPU 显存被训练占满时主程序仍可渲染。

### 6.2 C++ 侧：TrainingManager

```
TrainingManager（app 内，QObject）
  ├─ start(TrainingConfig) → QProcess 启动 external/python/python.exe -m pcdv_train.entry
  │    参数经 argv 传 workspace 路径 + task.json 路径（不在命令行塞长参数）
  ├─ stdout → JSON-lines 事件流（§6.3）→ TrainingDialog 进度/日志/图表
  ├─ stdin  → 控制命令（cancel）
  ├─ 心跳：30s 无事件 → 状态栏 WARN；进程退出码非 0 → ERROR + 保留 workspace
  ├─ cancel() → stdin 发 {"op":"cancel"} → Python 保存 checkpoint 后优雅退出（≤10s），
  │    超时 QProcess::kill()（UI 中止按钮即时反馈，P0-G-02 同款体验）
  └─ 完成：export_onnx 已产 models/<algo>/<ver>/ → ModelRegistry::rescan()
      → 算法下拉立即出现新模型（US-04 验收闭环）
```

### 6.3 协议：stdin/stdout JSON-lines（选择理由：比文件握手简单、比 JSON-RPC 双向流轻量，且天然支持流式日志）

```
平台 → Python（stdin）:
  {"op":"cancel"}

Python → 平台（stdout，每行一个 JSON）:
  {"type":"stage","name":"dataset_prep"}                       # 阶段切换
  {"type":"progress","stage":"train","epoch":12,"total":200,"ratio":0.06}
  {"type":"log","level":"INFO","msg":"epoch 12: loss=0.0431"}   # → Console
  {"type":"metric","epoch":12,"val_miou":0.61}                 # → TrainingDialog 曲线
  {"type":"heartbeat"}
  {"type":"done","model_dir":"models/defect.pointnet2/v3","exit":0}
  {"type":"error","msg":"CUDA OOM at epoch 13"}
```

协议头 `training/cpp/TrainingProtocol.h` 双端唯一事实源（Python 侧同文件注释镜像）。

### 6.4 Python 工程结构与 SOTA 复用策略

```
pcdv_train/
  entry.py            # 协议主循环 + 训练器调度
  train_denoise.py    # DMR-Denoise（MIT，API 实测 spdx_id=MIT）：复用公开实现结构；PointCleanNet（CC BY-NC 4.0 禁商用）已按用户裁决排除，详见 §12 A12
  train_geotrans.py   # GeoTransformer（MIT）：无 RANSAC 直出 4×4；旧栈 PyTorch 1.7.1/CUDA 11.1 迁移验证，2.5cm 体素归一见 §12 A13
  train_segment.py    # PointNet++：torch-points3d 风格模型定义（自带实现，避免重依赖）
  dataset_prep.py     # 公开数据集冷启动（用户裁决）：ShapeNet 采样+高斯σ/离群率合成加噪、3DMatch 对下载、ModelNet40/ShapeNet-Part；
                     # registerAoiDataset() 接口预留（通道 2）：登记用户数据目录+格式约定即可入训练集，
                     # 不做标注工具（用户暂无自有标注数据，待后续有数据再扩展）
  export_onnx.py      # checkpoint → torch.onnx.export + onnxruntime 校验推理一致 → model.json
```

- 环境固定 `requirements.txt`（torch 2.6 cu126 / numpy / open3d-python 0.20）；解释器与 venv 由 `tools/fetch_deps.ps1` 统一装到 E 盘；
- 训练配置（数据路径/超参/输出版本）由平台 UI 生成 `task.json`——算法工程师不手写命令行（P1-T-02）。

---

## 7. 核心数据结构（类图）

```mermaid
classDiagram
    class SceneDocument {
        +QList~SceneEntity~ entities
        +addPointCloud(name, points) PointCloudEntity
        +addResult(parentId, result) ResultEntity
        +remove(id)
        +selection : QList~EntityId~
        +signal entityAdded / entityRemoved / attributeChanged
    }
    class SceneEntity {
        <<abstract>>
        +id : EntityId
        +name : QString
        +visible : bool
        +transform : Se3
    }
    class PointCloudEntity {
        +cloud : PointCloud
        +activeScalar : int
        +renderObj : RenderObject*
        +aabb() Aabb
    }
    class PointCloud {
        +xyz : std::vector~float~   %% SoA 3N
        +normals : std::vector~float~
        +rgb : std::vector~uint8_t~
        +labels : std::vector~uint8_t~
        +fields : QList~ScalarField~
        +count() uint64_t
        +appendScalarField(name, data)
        +toPcdvPointBuffer() PcdvPointBuffer
    }
    class ScalarField {
        +name : QString
        +data : std::vector~float~
        +min / max / nanCount
    }
    class DepthImageEntity {
        +image : DepthImage
    }
    class DepthImage {
        +pixels : std::vector~uint16_t~
        +w / h : uint32_t
        +scale / offset : float
        +rangeMm() (min,max)
    }
    class ResultEntity {
        +source : EntityId
        +algoId : QString
        +paramsSnapshot : JSON
        +resultCloud : PointCloud
        +transform : Se3
        +metrics : MetricsContainer
    }
    class AlgorithmResult {
        +outCloud : PointCloud
        +transform : Se3
        +metricsJson : JSON
    }
    class MetricsContainer {
        +QList~Metric~ items
        +fromJson(json)
        +setThresholds(map)  %% 设置面板可改（PRD §5.4）
        +pass(key) TriState  %% 达标/超标/无参考
    }
    class Metric {
        +key / unit / value
        +threshold : double?
        +higherIsBetter : bool
    }
    class OctreeLod {
        +root : OctreeNode*
        +maxDepth : int
        +pointBudget : uint32_t
        +buildAsync(cloud, onDone)
        +selectVisible(camera, budget) QList~DrawItem~
    }
    class RenderObject {
        +entityId : EntityId
        +octree : OctreeLod*
        +shadingMode : enum
        +lut : ColorMapLut*
        +pointSize : float
        +defectHighlight : bool
    }

    SceneDocument *-- SceneEntity
    SceneEntity <|-- PointCloudEntity
    SceneEntity <|-- DepthImageEntity
    SceneEntity <|-- ResultEntity
    PointCloudEntity *-- PointCloud
    PointCloud *-- ScalarField
    DepthImageEntity *-- DepthImage
    ResultEntity *-- PointCloud
    ResultEntity *-- MetricsContainer
    ResultEntity ..> AlgorithmResult : 构造自
    MetricsContainer *-- Metric
    PointCloudEntity *-- RenderObject
    RenderObject *-- OctreeLod
    PointCloud ..> OctreeLod : build
```

---

## 8. 关键时序图

### 8.1 导入点云 → LOD 构建 → 渲染（P0-F-03 / P0-E-01）

```mermaid
sequenceDiagram
    participant U as 用户
    participant FPC as FilePageController
    participant IO as PointCloudIO(Open3D)
    participant DOC as SceneDocument
    participant OT as OctreeLod(工作线程)
    participant VW as GlViewportWidget
    participant RE as RenderEngine
    participant SB as StatusBarWidget

    U->>FPC: 导入 PLY（48M 点）
    FPC->>IO: read(path, progress_cb)
    IO-->>FPC: PointCloud（xyz/rgb/标量）
    Note over IO,FPC: ≤30s（P0-F-03 验收）
    FPC->>DOC: addPointCloud(entity)
    DOC->>OT: buildAsync(cloud)（QtConcurrent）
    DOC-->>VW: entityAdded(entityId)
    VW->>RE: 创建 RenderObject（初始用包围盒代理绘制）
    OT-->>DOC: buildDone(octree)
    DOC-->>VW: attributeChanged → 惰性上传叶节点 VBO
    OT-->>SB: 进度 0→100%（LOD 构建中）
    VW->>RE: paintGL（每帧）
    RE->>OT: selectVisible(camera, budget=8M)
    RE->>RE: glMultiDrawElementsIndirect
    Note over RE: points.vert/frag + LUT 纹理
    RE-->>SB: FPS + 当前渲染点数（HUD 同步）
```

### 8.2 算法执行（DLL 加载 → 推理 → 进度 → 结果 → 视图刷新）

```mermaid
sequenceDiagram
    participant U as 用户
    participant PC as DenoisePageController
    participant REG as ProviderRegistry
    participant JR as AlgoJobRunner
    participant DLL as pcdv_denoise.dll
    participant INF as InferenceManager/ORT
    participant DOC as SceneDocument
    participant VW as ViewportLayoutWidget
    participant SB as StatusBarWidget

    Note over REG: 启动时已完成：扫描 plugins/ → 校验 ABI → list_algorithms → 下拉框
    U->>PC: 选算法 DMR-Denoise（AlgorithmParamForm 按 schema 生成表单）
    U->>PC: 填参数 → 点「去噪推理」
    PC->>JR: run(AlgoJobRequest)
    JR->>JR: JsonParam 校验 → 组装 PcdvAlgoRequest
    JR->>DLL: pcdv_algo_execute(req, &out)（QThread 工作线程）
    DLL->>INF: load(model, GPU→CPU 回退链)
    INF-->>DLL: session 就绪（backend/device 记录）
    loop ChunkedRunner 分块（Morton 序，≤250k/块）
        DLL->>DLL: preprocess → session.run → postprocess
        DLL-->>JR: progress(ratio, stage)（回调）
        JR-->>SB: 进度条刷新（queued signal）
        JR-->>U: Esc/中止按钮（可选）
        JR-->>DLL: cancel_flag = 1
        DLL-->>JR: PCDV_ERR_ABORTED（≤2s，分块边界）
    end
    DLL-->>JR: Pcdv_OK + PcdvAlgoOutput（out_xyz/metrics_json/log）
    JR->>DOC: addResult(ResultEntity{algoId, params 快照, metrics})
    DOC->>DOC: 标量场写入结果实体
    DOC-->>VW: attributeChanged → 属性 SSBO 重传（不动八叉树）
    DOC-->>U: DB Tree「结果」分组新节点（双视口左原始右结果）
    JR-->>PC: metrics_json → MetricsContainer（阈值判定 → 达标/超标状态色）
    JR->>DLL: pcdv_algo_free_output(out)
```

### 8.3 训练任务（P1-T-01）

```mermaid
sequenceDiagram
    participant U as 用户
    participant TD as TrainingDialog
    participant TM as TrainingManager
    participant QP as QProcess
    participant PY as python entry.py
    participant MR as ModelRegistry
    participant CB as ConsoleWidget

    U->>TD: 训练此算法 → 数据准备（集划分/合成噪声参数 P1-T-02）→ 开始
    TD->>TM: start(TrainingConfig)
    TM->>QP: start(python.exe -m pcdv_train.entry, workspace)
    QP->>PY: argv(workspace, task.json)
    PY->>PY: dataset_prep（下载/合成加噪）
    PY-->>QP: stdout: {"type":"progress"...}（JSON-lines）
    QP-->>TM: readyReadStandardOutput
    TM-->>TD: 进度/loss 曲线/日志（queued signal）
    TM-->>CB: 训练日志转发（分级着色）
    alt 用户中止
        U->>TD: 中止
        TD->>TM: cancel()
        TM->>QP: stdin {"op":"cancel"}
        PY-->>QP: 保存 checkpoint → {"type":"done","exit":1}
        QP-->>TM: finished(exitCode)
    else 正常完成
        PY->>PY: export_onnx → models/<algo>/<ver>/ + model.json
        PY-->>QP: {"type":"done","model_dir":...}
        QP-->>TM: finished(0)
        TM->>MR: rescan()
        MR-->>TD: 新模型已入库 → 算法下拉立即可用（US-04）
    end
```

---

## 9. 任务分解（实现路线图）

> 里程碑：**M1 框架+渲染** → **M2 推理抽象+去噪 DLL** → **M3 配准+缺陷 DLL** → **M4 训练管道+打磨**。
> 每任务含文件、依赖、映射 PRD 编号。T 编号即建议实现顺序；同里程碑内无依赖任务可并行。

### M1 框架 + 渲染

| ID | 任务 | 涉及文件 | 依赖 | PRD |
|---|---|---|---|---|
| **T-01** | **工程基础设施**：CMake 骨架 + 依赖落盘脚本 + 目录约定 + 空窗口 | CMakeLists.txt、CMakePresets.json、vcpkg.json、cmake/*.cmake、tools/fetch_deps.ps1、app/main.cpp、app/MainWindow(h/cpp) 骨架、3rdparty 引入（SARibbon subtree/eigen/glm/spdlog/rapidjson/KdTree 移植） | — | P0-F-01(部分) |
| **T-02** | **common 数据层**：点云实体/标量场/深度图/结果/指标容器/日志/参数校验/取消令牌 | common/ 全部 14 文件 | T-01 | P0-G-02(令牌)、P0-G-03(日志)、P0-D-04/R-04/B-04(指标容器底座) |
| **T-03** | **Ribbon 四页签 + 四区布局 + 状态栏 + Console + 主题** | RibbonSetup、ThemeManager、design-tokens.json、DBTreeModel/Widget、PropertiesPanel、ConsoleWidget、StatusBarWidget、SceneDocument、MainWindow 完善 | T-01, T-02 | P0-F-01、P0-F-02、P0-F-06、P0-G-03 |
| **T-04** | **渲染引擎核心**：八叉树 LOD（含 CUDA 可选）+ 相机 + 点渲染管线 + LUT | OctreeLod(.cpp/.cu)、Camera、CameraController、RenderObject、PointRenderer、ShaderManager、ColorMapLut、RenderEngine、shaders/points.*、grid.* | T-02 | P0-E-01、P0-E-03 |
| **T-05** | **视口集成与交互**：QOpenGLWidget 接入、多视口布局、框选/点选、HUD、色卡、网格/坐标轴 | GlViewportWidget、ViewportLayoutWidget、SelectionRenderer、GridAxisRenderer、HudOverlay、ColorRulerWidget、selection.frag | T-03, T-04 | P0-E-01/02/03/04/05、P1-E-07(HUD) |
| **T-06** | **数据 IO + 导入导出闭环**：PLY/PCD/LAS 读、深度图读、PLY/PCD 写、CSV、属性面板接入、DB Tree 联动 | io/ 全部（含 PointCloudFormat 格式注册表）、FilePageController、PropertiesPanel 完善（文件页签上下文） | T-03, T-05 | P0-F-03/04/05、P1-F-08(扩展点预留) |

### M2 推理抽象 + 去噪

| ID | 任务 | 涉及文件 | 依赖 | PRD |
|---|---|---|---|---|
| **T-07** | **algo_sdk 契约 + Provider 加载 + 异步执行器** | PcdvAlgoTypes.h、PcdvAlgoApi.h、AlgoProvider、ProviderRegistry、AlgoJobRunner、CancellationToken 联动、app/AlgorithmParamForm、app/MetricsPanel | T-02, T-03 | P0-G-02、（全部 P0-D/R/B 的接口底座） |
| **T-08** | **推理后端抽象**：ORT 主后端 + LibTorch 惰性兜底 + 设备枚举/回退 + 模型注册表 + 分块模板 | inference/ 全部、GpuStatusMonitor、models/ 目录约定 | T-07 | P0-G-01、P0-F-06(GPU 状态) |
| **T-09** | **pcdv_denoise DLL**：三算法 + 指标 | pcdv_denoise/ 全部（Provider/DMRDenoise/ImplicitSurface/SOR 基线/Metrics/Preprocess）、models/denoise.* 初始模型（公开权重转 ONNX） | T-08 | P0-D-01/02/03/04 |
| **T-10** | **去噪页签闭环 UI**：算法选择/参数/执行/进度/中止/分屏对比视图/评估面板 | DenoisePageController、ViewportLayoutWidget 对比模式、MetricsPanel 接入、MainWindow 快捷键联调 | T-05, T-07, T-09 | P0-D-05、P0-E-04(双视口)、US-01 |

### M3 配准 + 缺陷

| ID | 任务 | 涉及文件 | 依赖 | PRD |
|---|---|---|---|---|
| **T-11** | **pcdv_register DLL**：GeoTransformer+ICP 两段式（无 RANSAC，保留 ICP 精配）/ PointDSC 备选 / ICP 基线 + 指标 | pcdv_register/ 全部、models/register.* | T-08 | P0-R-01/02/03/04 |
| **T-12** | **配准页签闭环 UI**：源/目标拖拽槽位、执行、红绿叠加视图、变换矩阵导出 | RegisterPageController、DBTreeWidget 拖拽、ViewportLayoutWidget 叠加模式、PropertiesPanel 变换展示 | T-10, T-11 | P0-R-04(叠加视图)、P0-R-05、US-02 |
| **T-13** | **pcdv_defect DLL**：PointNet++ 分割 / 深度图 CNN / 法向异常基线 + 指标 + 后处理 | pcdv_defect/ 全部、models/defect.*、DefectPostprocess | T-08 | P0-B-01/02/03 |
| **T-14** | **缺陷页签闭环 UI**：高亮脉冲开关、OK/NG 结论、每类计数、置信度阈值联动 | DefectPageController、shaders 缺陷脉冲分支、MetricsPanel 类别表、Statusbar 联动 | T-10, T-13 | P0-B-04、P1-E-07(turbo 热力)、US-03/US-06 |

### M4 训练管道 + 打磨

| ID | 任务 | 涉及文件 | 依赖 | PRD |
|---|---|---|---|---|
| **T-15** | **训练管道 C++ 侧**：TrainingManager + 协议 + 对话框 | training/cpp/ 全部、TrainingDialog、StatusBar 集成 | T-03, T-08 | P1-T-01 |
| **T-16** | **Python 训练工程**：协议主循环 + 三方向训练器 + 数据准备 + ONNX 导出 | training/python/pcdv_train/ 全部、requirements.txt、tools 环境脚本 | T-15（协议冻结后可并行开发脚本） | P1-T-01/03、P0-D-01 等的模型供给 |
| **T-17** | **训练 UI 数据准备**：训练集/验证集划分、合成噪声参数、任务发起闭环（按公开数据集冷启动验收；AOI 数据通道仅接口预留） | DenoisePageController 数据准备组、dataset_prep 联调、TrainingDialog 表单 | T-15, T-16 | P1-T-02 |
| **T-18** | **测试套件 + 合成回归集** | tests/ 全部、tests/tools/gen_synth_data.py | 各模块（随开发增量编写，本任务收口） | 全部验收项（QA 依据） |
| **T-19** | **打磨与 P1 增强**：四视口/测量工具/coolwarm 残差着色、HTML 报告、SQLite 指标历史、批量导出 | ReportExporter、ExperimentHistory、ViewportLayoutWidget 四视口、测量工具（SelectionRenderer 扩展） | T-10~T-14 | P1-E-06、P1-E-07、P1-F-07、P1-G-04、US-07 |

### 任务依赖图

```mermaid
graph TD
    T01[T-01 工程基础设施] --> T02[T-02 common 数据层]
    T01 --> T03[T-03 Ribbon+四区布局]
    T02 --> T03
    T02 --> T04[T-04 渲染引擎核心]
    T03 --> T05[T-05 视口集成交互]
    T04 --> T05
    T03 --> T06[T-06 数据 IO]
    T05 --> T06
    T02 --> T07[T-07 契约+Provider+执行器]
    T03 --> T07
    T07 --> T08[T-08 推理后端抽象]
    T08 --> T09[T-09 去噪 DLL]
    T05 --> T10[T-10 去噪页签 UI]
    T07 --> T10
    T09 --> T10
    T08 --> T11[T-11 配准 DLL]
    T08 --> T13[T-13 缺陷 DLL]
    T10 --> T12[T-12 配准页签 UI]
    T11 --> T12
    T10 --> T14[T-14 缺陷页签 UI]
    T13 --> T14
    T03 --> T15[T-15 训练管理 C++]
    T08 --> T15
    T15 --> T16[T-16 Python 训练工程]
    T15 --> T17[T-17 训练数据准备 UI]
    T16 --> T17
    T10 --> T18[T-18 测试收口]
    T14 --> T18
    T12 --> T18
    T17 --> T19[T-19 打磨+P1 增强]
    T18 --> T19
```

---

## 10. 依赖包列表（全部落 E 盘）

| 依赖 | 版本 | 获取方式 | 落盘位置 |
|---|---|---|---|
| Qt | 6.5.3（msvc2019_64 官方包，兼容 v143） | 官方在线安装器（E 盘安装目录） | `E:/Qt/6.5.3/`（复用 TubeInspectSimu 同款安装） |
| SARibbon | TubeInspectSimu 当前源码 | git subtree 复制 | `3rdparty/SARibbon/` |
| CUDA Toolkit | 12.6（+ gencode `86;89`，含 compute_89/sm_89） | 官方安装器（E 盘） | `E:/CUDA/cuda-12.6/`，`CUDA_PATH` 指向之 |
| ONNX Runtime | 1.20.x（CUDA 12 包 + CPU 包 + TRT EP） | GitHub release zip | `external/onnxruntime/` |
| LibTorch | 2.6.0 cu126（Release） | GitHub release zip | `external/libtorch/` |
| TensorRT | 10.4（ORT 1.20 官方配套，CUDA 12.0–12.6） | NVIDIA 官方 zip / ORT 内置 TRT EP | `external/TensorRT/` 或随 ORT |
| cuDNN | 9.x（ORT 1.20 CUDA 12 包要求） | NVIDIA 官方 zip | CUDA 目录 |
| Open3D | **0.20.0**（v2.0：MVP **源码编译**，BUILD_PYTORCH_OPS=ON） | `fetch_deps.ps1 -Open3D` 克隆 v0.20.0 源码 → CMake 构建 → 安装 | 源码 `external/Open3D-src/`、中间 `external/Open3D-build/`、产物 `external/Open3D/`（Open3D.dll + open3d_torch_ops.dll + include + cmake） |
| OpenCV | **4.12.0 world**（复用 `opencv_world4120.lib`，v1.2 升级） | 复用 TubeInspectSimu 3rdparty | `3rdparty/OpenCV/` |
| Eigen | 3.4.0 | 复用 TubeInspectSimu | `3rdparty/eigen/` |
| glm | 0.9.9.8 | 复用 | `3rdparty/glm/` |
| spdlog | 1.14.x | 复用 | `3rdparty/spdlog/` |
| rapidjson | 现有头 | 复用 | `3rdparty/rapidjson/` |
| googletest | 1.15 | vcpkg（`VCPKG_DEFAULT_BINARY_CACHE` 落 E 盘） | `out/vcpkg_cache/` |
| Python | 3.11 x64 | 官方安装器（E 盘） | `E:/Python311/` |
| PyTorch / 训练依赖 | 2.6.0+cu126 等 | pip（venv 落 E 盘） | `external/venv/` |
| 数据集 | ShapeNet 子集 / 3DMatch / ModelNet40 | dataset_prep.py 下载 | `training_data/`（E 盘） |

**Open3D 源码编译对 fetch_deps.ps1 的影响（v2.0）**：`-Open3D` 开关由"下载预编译 zip"改为"克隆 v0.20.0 源码 → CMake 配置构建 → 安装"，关键开关 `-DBUILD_PYTORCH_OPS=ON -DBUILD_TENSORFLOW_OPS=OFF -DBUILD_CUDA_MODULE=ON -DTorch_DIR=<external/libtorch> -DCMAKE_CXX_STANDARD=17 -DBUILD_GUI=OFF -DBUILD_FILAMENT_FROM_SOURCE=OFF -DBUILD_EXAMPLES=OFF -DBUILD_UNIT_TESTS=OFF -DBUILD_WEBRTC=OFF`；产物落 `external/Open3D/`（安装后 Open3D.dll 与 open3d_torch_ops.dll 随程序分发）。源码 tag 由变量 `OPEN3D_TAG` 固定，若 torch 2.6 API 不兼容改用匹配 tag（不升 torch 栈）；首次构建耗时数十分钟，落 E 盘缓存一次即可。M2 开工前须通过构建验证门禁（ADR-006）。

**硬约定**：`fetch_deps.ps1` 一键完成下载+校验+解压/源码构建；所有 CMake Find 模块路径仅指向 `external/`、`E:/Qt`、`E:/CUDA`——**不依赖任何 C 盘全局安装**；构建产物 `out/` 全部在仓库内。

---

## 11. 共享知识 / 跨文件约定（工程师/QA 必读）

### 11.1 命名规范

- 类型/函数：`PascalCase`；成员 `m_` 前缀；Qt 信号 `entityAdded`、槽 `on<Entity><Event>`；
- 文件：类名 = 文件名（`PointCloud.h/.cpp`）；shader 小写（`points.vert`）；
- 算法 ID：`<kind>.<algo>`（kebab-case）——跨 DLL/模型目录/UI 唯一标识，由 `pcdv_list_algorithms()` 统一导出：
  - SOTA（3）：`denoise.dmrdenoise` / `register.geotrans-icp` / `defect.pointnet2-seg`；
  - 经典基线（3，v2.0 补齐）：`denoise.sor` / `register.icp` / `defect.normal-anomaly`；与 UIUX §6 显示名↔注册 id 映射表一一对应，UI 不预设、以 `pcdv_list_algorithms()` 返回为准；
- DLL 导出函数：一律 `pcdv_` 前缀（§4.3），禁导出其他符号（CMake 设 `CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS=OFF` + .def 精确导出）。

### 11.2 错误处理

- 跨 DLL 边界：**只用 PcdvStatus 码**，禁抛异常跨界；DLL 内部 catch-all → `PCDV_ERR_INTERNAL`；
- Qt 侧：预期错误 → 状态返回 + Console WARN；不可恢复 → QMessageBox（danger 语义色）；
- 日志与错误同源：`Log::warn/error` 即 Console 分级着色数据源（P0-G-03）。

### 11.3 日志约定

- spdlog 单例，格式 `[2026-12-03 14:22:01] [INFO] [模块] 消息`；
- Console sink 与文件 sink（`out/logs/pcdv.log`，滚动 10MB×5）双写；
- 每次算法执行自动记录：算法 ID + 参数快照 + 数据标识 + 指标 + 设备（PRD §5.4 可复现要求）。

### 11.4 单位约定

- 几何量：**毫米（mm）**（AOI 计量惯例）；点间距/RMSE/Chamfer 全 mm 口径；
- 角度：度（旋转误差）；变换矩阵：4×4 行主序，**目标 = source × T**（配准语义写死在契约注释）；
- 深度图：`depth_mm = raw * scale + offset`；无标定则归一化 [0,1] 并在指标中标注；
- 时间：指标耗时 ms；日志时间戳本地时间。

### 11.5 线程模型

| 线程 | 职责 | 禁止 |
|---|---|---|
| UI 线程（Qt 主） | 所有 Widget/信号槽、Ribbon | 禁任何阻塞 >16ms 操作 |
| GL 线程（=UI 线程，QOpenGLWidget 惯例） | paintGL、GL 资源创建/销毁 | GL 调用只在此线程；数据准备在工作线程做，经 invokeMethod 回投 |
| 工作线程池（QtConcurrent） | 八叉树构建、VBO 数据打包、算法执行（AlgoJobRunner） | 禁直接碰 QWidget；进度一律 queued signal 回 UI |
| 算法线程内 | DLL 同步执行 + 分块轮询 cancel_flag | 禁在 DLL 内创建窗口/弹窗 |
| 训练子进程 | Python 训练（独立进程独立显存池） | 与主程序仅 JSON-lines 通信 |

**GPU/CPU 回退总规则**：任何设备请求失败沿 `[GPU+ORT → CPU+ORT → GPU+Torch → CPU+Torch]` 链回退并在状态栏/Console 明示（P0-G-01 验收）。

### 11.6 数据所有权

- 点云 SoA 缓冲归 `PointCloud` 所有；`PcdvPointBuffer` 只是只读视图（裸指针 + count），生命周期由 AlgoJobRunner 保证跨 execute 有效；
- DLL 输出缓冲归 DLL 分配，**只能**经 `pcdv_algo_free_output` 释放——禁在主程序 delete；
- GPU 资源（VBO/纹理）归 RenderObject，实体删除时释放。

---

## 12. 待明确事项（移交主理人）

> 注：主理人已转达用户拍板结果（已入 OPEN-DECISIONS 已决项）：项目正式名称 **鉴云 CloudSentry**（PCDV 保留为内部工程代号）；**E57 → P1**（MVP 仅 PLY/PCD/LAS + 深度图，IO 层以格式注册表预留扩展点，见 §1.3.1，不引入 libE57Format）；**自有标注数据暂无**（训练管道按公开数据集冷启动验收，AOI 数据通道仅接口预留、不做标注工具）；**缺陷类别用可编辑默认表**（凹坑/划痕/气泡/异物/边缘缺损，配置文件 `models/defect.classes.json` 而非硬编码，见 A8）。原 A1/A3/A4 就此关闭，剩余事项如下：

| # | 事项 | 影响 | 建议责任方 |
|---|---|---|---|
| A5 | **指标默认阈值确认**（PRD Q2）：MetricsContainer 阈值已做成设置可改，缺省用 PRD §5；用户如需按厂标校准请在 T-10 前给出 | 评估面板状态色 | 用户（不阻塞） |
| A6 | **新 SOTA 旧栈迁移风险**：DMR-Denoise 含自定义 EMD CUDA 算子（PyTorch 1.5.1 时代）在 CUDA 12.6 栈的迁移验证；GeoTransformer 原实现 PyTorch 1.7.1/CUDA 11.1 且需 2.5cm 体素归一。两者均为 MIT 许可（见 §12 A12），迁移失败时由经典基线 SOR/ICP 兜住方向交付 | 训练管道 T-16 / 配准 T-11 | 用户知悉，工程师 M2 前验证 |
| A7 | **RTX 4070 Ti SUPER 训练批规模**：16GB 下 DMR-Denoise / GeoTransformer 训练建议 batch 减半 + 混合精度；是否可接受以"减小 batch"方式在本机训练（PRD Q6） | 训练时长预估 | 用户确认 |
| A8 | **缺陷默认类别表落盘**：按用户已定默认表（凹坑/划痕/气泡/异物/边缘缺损）实现"可编辑类别表"（`models/defect.classes.json`，model.json 的 classes 字段同源），色板沿用 UIUX §7 定性 8 色前 5 项 | 缺陷 DLL 类别表结构（DefectPostprocess） | 工程师实现，PM 复核 |
| A9 | **鉴云 CloudSentry 品牌资源**（logo/应用按钮图标）：不影响工程结构，资源到位后替换 | 产品观感 | 用户/设计师提供，不阻塞 |
| A10（v2.0 已关闭） | **Open3D-ML 能力边界**：用户已拍板 **MVP 源码编译 Open3D-ML**（`BUILD_PYTORCH_OPS=ON`），PyTorch ops 可用、Windows TF ops 明确不支持；第四后端 MVP 即具备 Open3D 特有算子能力，无需降级回退。产物路径与 fetch_deps 影响见 §10，决策见 ADR-006 | 第四后端能力 | RESOLVED（用户拍板，M2 前验证 torch 2.6 兼容性） |
| A11（v1.2） | **CUDA 12.6 vs 12.8**：架构裁决锁 12.6（sm_89 自 11.8 支持、与 PyTorch cu126/ORT 1.20/TRT 10.4 矩阵一致、避免全栈升版风险）；若用户环境已装 12.8 仅需保证 gencode 含 sm_89，12.8 向下兼容 12.6 二进制。见 ADR-013 | 依赖一致性 | 架构已裁决，用户知悉即可 |
| A12（Phase 1 最终裁决已关闭） | **许可证风险已消除**：用户裁决"明确禁止商用的别选"——PointCleanNet（CC BY-NC 4.0 禁商用）与 PointCore（无 LICENSE / API 404）均排除，PointCore 留 P1 待授权；MVP 三方向锁定 DMR-Denoise（MIT，API 实测 spdx_id=MIT）/ GeoTransformer（MIT）/ PointNet++（自有实现）。早期 §6.4"MIT 许可"记录为事实错误已改正，见 PRD §11.2 | 商用合规（已解除阻塞） | RESOLVED（用户裁决） |
| A13（Phase 1 最终裁决知悉项） | **GeoTransformer 工业件尺度归一到 2.5cm 体素的实现位置**（PRD 交接项）：训练侧在 `training/python/pcdv_train/dataset_prep.py` 按训练体素 2.5cm 下采样/缩放，推理侧在 `algorithms/pcdv_register/` 的 GeoTransformer 输入预处理（RegisterPreprocess）按同一口径归一，两处共用一份 `models/register/voxel.json` 参数避免口径漂移 | 配准精度可复现（PRD P0-R-01） | 工程师实现，PM 复核参数来源 |

> A5/A7 不阻塞 M1/M2 开工；A6/A8/A13 有明确工程回退/实现方案；A10 已随用户拍板关闭；A11 为知悉项；A12 已随 Phase 1 最终裁决关闭（禁商用算法全部排除）。

### 12.1 v1.2 架构师明确建议：保留经典基线

针对「每方向 1 个 SOTA + 是否保留经典基线」，架构师**明确建议保留 1 个经典基线**（与主理人倾向一致），理由：
1. **G2「对比可信」是平台核心价值**——PRD 定义平台是"算法实验台"，无基线的 SOTA 指标无效力；
2. **边际成本近零**——SOR / ICP(point-to-plane) / 法向异常检测 Open3D 0.20 已原生实现且本就在依赖内，不构成新依赖/新 DLL，仅在 `pcdv_list_algorithms()` 多注册一项；
3. **经典基线也由 `open3d` 后端承载**——作为"无模型文件时的免配置对照路径"，与 SOTA 用同一 `IInferenceBackend` 契约；第四后端在 MVP 源码编译后已具备真实 PyTorch ML 算子能力（见 ADR-006），基线只是其上的一条零配置分支，非其存在理由；
4. **实现约束**：基线不得引入第二套推理逻辑，统一经 `IInferenceBackend` 的 `open3d` 实现调用，与 SOTA 走同一 `PcdvAlgoRequest/Output` 契约。

落地：每方向算法清单 = 1 SOTA（去噪 DMR-Denoise / 配准 GeoTransformer+ICP（保留 ICP 精配两段式）/ 缺陷 PointNet++）+ 1 经典基线（SOR / ICP / 法向异常）。

---

## 附：架构对 PRD 验收硬指标的覆盖对照

| PRD 硬指标 | 架构落点 |
|---|---|
| 10M 点加载 ≤30s（P0-F-03） | Open3D mmap 读 + 异步建树不阻塞加载返回；进度进 Console |
| LOD 渲染 ≥30 FPS（P0-E-01） | 点预算 LOD（§3.2）+ 单 draw call 批量绘制（§3.1）+ HUD 实测显示 |
| 推理不 OOM（G3） | ChunkedRunner 分块 + 显存水位自适应（§5.4） |
| CPU 回退全功能（G3/P0-G-01） | CMake cpu-only 预设 + InferenceManager 回退链（§5.2） |
| 中止 ≤2s（P0-G-02） | cancel_flag 分块边界轮询（§4.2/§4.5）；训练中止 ≤10s 优雅退出（§6.2） |
| 模型训练完即可用（US-04） | ONNX 导出 → models/ → ModelRegistry rescan（§6.2/§8.3） |
| 导出可被 CloudCompare 打开（P0-F-05） | 自研 PLY/PCD writer（§1.3），tests/test_pointcloud_io.cpp 往返验证 |

