# 鉴云 CloudSentry（PCDV）

面向工业 AOI 的点云深度学习算法验证平台。Windows 桌面端，C++20 / Qt 6 / OpenGL 4.3 自研渲染，算法以独立 C ABI DLL 交付。

---

## 这个项目解决什么问题

点云 SOTA 算法大多停在 Python 研究代码里：跑一次要先复现环境，换推理后端要重写一遍胶水，和经典方法对比靠人肉截图，指标口径各写各的。于是"这个算法到底能不能上产线"始终给不出一个可复现的答案。

CloudSentry 把这条链路固定成一台实验台，用四个"同一个"消除这类不确定性：

- **同一条流水线** — 导入 → 推理 → 前后对比 → 误差着色 → 定量指标 → 导出，每一步的输入、参数、结果都在同一次会话里留痕，而不是一堆一次性脚本。
- **同一个口径** — 每个深度学习算法都必须与同方向的经典基线（SOR / ICP / 法向异常）在相同数据、相同指标定义下并排跑。达标与超标用状态色直接给结论，"看起来还行"不构成结论。
- **同一个交付形态** — 三个方向各自编译成一个独立 DLL，接口契约与精度指标一起交付。验证通过即可嵌进 AOI 主软件；验证不过就留在平台上继续迭代，不污染产线代码。
- **同一份推理底座** — ONNX Runtime / LibTorch / TensorRT / Open3D-ML 四选一，业务代码不感知后端差异；选中的后端不可用时按固定顺序回退，并在 Console 留下原因。

它不是点云编辑器（不是 CloudCompare 替代品）——视口手感对标 CloudCompare，但产品目标是"验证算法"，不是"编辑模型"。

## 功能

### 数据

| 能力 | 说明 |
| --- | --- |
| 点云导入 | PLY / PCD（自研读写器）、TXT / ASC / XYZ（ASCII，支持 `#` 注释、表头、空格/TAB/逗号分隔）；LAS / LAZ / E57 需安装 Open3D |
| 深度图导入 | 16bit PNG / TIFF（OpenCV，可选依赖），带 sidecar 标定 |
| 导出 | 点云 PLY / PCD，指标 CSV（追加行，便于多次实验汇总） |
| 数据组织 | 数据树按来源/结果分组，属性面板显示点数、包围盒、来源路径、标量场统计；支持拖放导入 |

### 3D 视口

- **自研 OpenGL 渲染**：八叉树 LOD + VBO/SSBO 分块上传，点预算可调（1–8M），百万级点云可交互。
- **相机**：左键旋转、中键平移、滚轮缩放；六视图 + 等轴测 + 贴合包围盒（F 键）、网格/坐标轴开关（G 键）。
- **着色**：顶点 RGB、法线着色、标量场 LUT（viridis / turbo / coolwarm / 灰度）、强度灰度、类别着色；视口右缘色标条与激活标量场联动。
- **渲染控制**：点大小 1–8 px 实时生效、法线线段可视化、视口背景双档。
- **视口布局**：单视口 / 左右分屏 / 四视口，相机可链接（对比场景下两个视口同步转动）。
- **拾取**：Alt+左键框选统计点数与包围盒，Ctrl+左键点选读取坐标。

### 三个算法方向

每个方向 = 1 个深度学习算法 + 1 个经典基线，共用同一套指标口径。

| 方向 | 深度学习算法 | 经典基线 | 输出指标 |
| --- | --- | --- | --- |
| 点云去噪 | DMR-Denoise（ONNX，1024 点 patch，上层分块） | 统计离群点移除 SOR | Chamfer 距离、P2P MSE、点数变化率、耗时 |
| 点云配准 | 深度配准网络（PointNet 6DoF 回归，输出四元数+平移）+ ICP 精配 | ICP（point-to-point） | RMSE、旋转误差、平移误差、重叠率、耗时；4×4 变换可导出 |
| 缺陷检测 | PointNet 逐点语义分割（6 类：OK / 凹坑 / 划痕 / 气泡 / 异物 / 边缘缺损） | 局部曲率法向异常 | 每类召回率、误检率、AUROC（有 GT 时）、类别着色 |

缺陷结果按类别着色，缺陷点红色脉冲高亮（800ms 循环），并给出 OK / NG 结论与按类计数。

### 推理后端

| 后端 | 状态 | 说明 |
| --- | --- | --- |
| ONNX Runtime 1.20（默认） | 完整实现 | CUDA EP + CPU EP；无 GPU 时自动落 CPU |
| LibTorch 2.6 | 完整实现 | TorchScript 兜底，覆盖难导出 ONNX 的算子 |
| TensorRT 10.4 | 需 engine | 低延迟路径，首次推理构建 engine 并缓存 |
| Open3D-ML 0.20 | 需源码编译 PyTorch ops | 第四后端 + LAS/E57 读入 |

缺库的后端编译为桩：状态栏就绪灯显示灰色并给出原因，执行时按 `ort → torch → trt → open3d` 回退，不会崩。

### 工程形态

- **三个算法 DLL**：`pcdv_denoise` / `pcdv_register` / `pcdv_defect`，导出同一族 7 个 C 函数（ABI 版本查询、provider id、算法清单、参数 schema、execute、free_output、selftest），STL 不跨 DLL 边界，句柄可热替换。
- **异步执行**：推理在后台线程，长任务可中止（Esc / 按钮），UI 不冻结。
- **分块推理**：大点云按块喂给网络，避免一次性占满显存。
- **无头验收**：`--uitest` 在进程内把鼠标/滚轮事件投递给窗口，逐项断言控件命中、交互副作用与渲染联动（空场景 19 项、导入点云后 20 项），不依赖窗口是否被别的程序遮挡。

---

## 部署与运行

### 1. 环境要求

| 项 | 版本 | 必需性 | 用途 |
| --- | --- | --- | --- |
| Windows | 10 / 11 x64 | 必需 | 仅支持 Windows |
| Visual Studio 2022 | v143 工具集（本机实测 14.44） | 必需 | MSVC 编译器 |
| CMake | ≥ 3.23 | 必需 | 构建 |
| Qt | 6.5.3 msvc2019_64（Core / Gui / Widgets / OpenGL / OpenGLWidgets / Svg） | 必需（构建 GUI） | 界面与视口 |
| OpenCV | 4.12 world | 可选 | 16bit 深度图导入 |
| ONNX Runtime | 1.20.1 GPU（CUDA 12） | 可选 | 主推理后端 |
| LibTorch | 2.6.0 + cu126 | 可选 | 兜底推理后端 |
| TensorRT | 10.4 | 可选 | 低延迟后端 |
| Open3D | 0.20.0（源码编译 `BUILD_PYTORCH_OPS=ON`） | 可选 | LAS/LAZ/E57 读入、第四后端 |
| CUDA Toolkit | 12.6 及以上（实测 12.8.93） | 可选 | 八叉树建树加速（`-gencode` 已含 sm_89） |
| googletest | 1.16 源码 | 可选（跑测试） | `pcdv_tests` |

必需项缺失时 configure 会直接给出提示：没有 Qt 就跳过 GUI 目标，没有 OpenCV 就关掉深度图读入，没有 ORT/LibTorch 就编桩——**不会因为可选依赖缺失而构建失败**。

### 2. 获取重依赖

Qt 用官方安装器或 `aqtinstall` 装好即可。其余的官方预编译包（ORT / LibTorch / Open3D / OpenCV）由仓库脚本统一落盘到 `external/`，不入 git：

```powershell
# 全部（不含 Qt / Python 环境）
powershell -ExecutionPolicy Bypass -File tools/fetch_deps.ps1

# 按需
powershell -ExecutionPolicy Bypass -File tools/fetch_deps.ps1 -OnnxRuntime -LibTorch
powershell -ExecutionPolicy Bypass -File tools/fetch_deps.ps1 -Qt
```

### 3. 构建

在 **x64 Native Tools Command Prompt for VS 2022** 里执行：

```bat
cmake -S . -B out\release-build -G Ninja -DCMAKE_BUILD_TYPE=Release ^
      -DCMAKE_PREFIX_PATH="D:/Qt/6.5.3/msvc2019_64"
cmake --build out\release-build
```

CMakePresets 亦可用（`win-release` / `cpu-only` / `ci-headless`）：

```bat
cmake --preset win-release -DCMAKE_PREFIX_PATH="D:/Qt/6.5.3/msvc2019_64"
cmake --build --preset win-release
```

几点必须知道：

- `PCDV_TUBEINSPECT_3RDPARTY` 的默认值是原作者机器上的路径，**克隆后请覆盖**（`-D` 传入或改 `CMakePresets.json`）。它只用于取 googletest 源码和 OpenCV 预编译包；仓库自带 `3rdparty/`（eigen / glm / spdlog / rapidjson / SARibbon）优先，不依赖该路径。
- 只做库编译、没有 Qt 环境时：`-DPCDV_BUILD_APP=OFF -DPCDV_BUILD_TESTS=OFF`。
- 无 CUDA 机器：`-DPCDV_WITH_CUDA=OFF`，八叉树改用 `std::execution::par` 建树。
- 构建产物统一落 `out/`：`out/bin/pcdv.exe`、`out/bin/plugins/*.dll`、`out/lib`。插件与模型仓库由构建自动铺好，无需手工复制。
- `scripts/build.sh` 是作者本机在 bash 下补齐 MSVC `INCLUDE`/`LIB` 的包装脚本（内部写死了 CMake / Ninja / Qt / MSVC 版本路径），换机器请先改路径，或直接用上面的 vcvars + cmake 流程。

### 4. 运行

运行时需要把 Qt 的 `bin` 和 OpenCV 的 DLL 目录加进 `PATH`（ONNX Runtime、LibTorch 的 DLL 构建时已自动复制到 `out/bin`，OpenCV 未纳入自动部署）：

```bat
set PATH=D:\Qt\6.5.3\msvc2019_64\bin;D:\deps\opencv\bin;%PATH%
out\bin\pcdv.exe
```

`run_pcdv.bat` 是作者机器上的一键启动脚本，同样需要按本机路径修改。

启动后：文件页签导入点云 → 左侧数据树选中对象 → 切到算法页签（点云去噪 / 点云配准 / 缺陷检测）→ 选算法与后端 → 执行 → 看指标面板与视口高亮 → 导出结果。

仓库自带 4 份可直接导入的样例（`samples/`，mm 量级，2000–3000 点）：

| 文件 | 几何 |
| --- | --- |
| `plane_defect.xyz` | 平面 + 局部凹坑/凸起，含测量噪声 |
| `cube_rgb.asc` | 立方体六面，带 RGB |
| `sphere_noisy.txt` | 球壳 + 高斯噪声，带强度 |
| `gear_profile.xyz` | 12 齿齿轮轮廓 |

### 5. 验证

在仓库根目录执行：

```bat
out\bin\pcdv.exe --selftest                                :: 三个 DLL 的 ABI 握手 + 模型清点
out\bin\pcdv.exe --uitest                                  :: 进程内 UI 自检（19 项）
out\bin\pcdv.exe --uitest --open=samples\cube_rgb.asc      :: 带数据（20 项）
out\bin\pcdv.exe --shot=E:\temp\shot.png                    :: 用 Qt 自身渲染截图（含 GL 内容）
out\bin\pcdv_tests.exe                                     :: gtest 套件
```

`--uitest` 输出形如 `RESULT 20 PASS 0 FAIL`，退出码 0 表示全过。

### 6. 模型

`models/<algo_id>/<version>/` 下每个算法一份 `model.json` 清单（backend、输入输出、指标阈值、许可证），SOTA 算法另有 `model.onnx`。仓库内随附的三个轻量权重（合计约 1.6 MB）分别是 DMR-Denoise 官方 MIT 权重转出的 ONNX、以及本项目的配准/分割网络。

> **这些权重是用程序化合成数据训练/转换的，只证明"模型链路真跑通、指标可计算"，不代表工业件精度。** 上真实产线前必须用工业标注数据重训，并重新标定验收阈值。详见 `models/README.md`。

指标阈值、类别表（`models/defect.classes.json`）、配准体素尺度（`models/register/voxel.json`）都是纯文本配置，可直接修改，无需重编。

---

## 目录结构

```
app/          主程序：Ribbon 页签、四区布局、数据树、属性/参数面板、Console、状态栏、UI 自检
renderer/     OpenGL 渲染引擎：八叉树 LOD、相机、着色、色标条、网格轴、HUD、视口布局
algorithms/   三个算法 DLL（pcdv_denoise / pcdv_register / pcdv_defect）+ 公共校验
inference/    推理后端抽象（ORT / LibTorch / TensorRT / Open3D-ML）+ 模型注册表 + CUDA 上下文
algo_sdk/     DLL 契约（C ABI 头文件）+ Provider 加载与注册
common/       点云、标量场、SE(3)、KD 树、法线估计、指标容器、日志
io/           点云读写（PLY/PCD/ASCII）、深度图、CSV 指标导出（OBJ 为扩展点）
models/       模型仓库（manifest + 轻量 ONNX）
samples/      示例点云
tests/        gtest 套件
docs/         产品/架构/规格文档与 ADR
tools/        依赖拉取脚本
3rdparty/     eigen / glm / spdlog / rapidjson / SARibbon
```

## 文档

| 文档 | 内容 |
| --- | --- |
| `docs/PRD.md` | 产品定位、用户故事、需求池与优先级 |
| `docs/ARCHITECTURE.md` | 技术选型矩阵、模块依赖、渲染管线、DLL 契约、推理后端分层 |
| `docs/SPEC.md` | 规格契约：MVP 范围、接口锁定、验收标准（EARS） |
| `docs/UIUX.md` | 设计系统、交互表、页面布局 |
| `docs/api/ALGO_SDK.md` | 算法 DLL 的 ABI 与调用约定 |
| `docs/api/BACKEND_STATUS.md` | 四后端的就绪判定与回退链 |
| `docs/decisions/` | 架构决策记录（ADR）与未决项登记册 |
| `models/README.md` | 模型清单、权重来源与校验方式 |

## 已知限制

- 仅 Windows；仅深色主题（双档仅指视口背景深浅）。
- OBJ / STL 已在格式枚举中登记，读取器尚未实现，当前不能作为输入。
- LAS / LAZ / E57 依赖 Open3D；未安装时导入会明确报错。
- 训练管道、报告导出（HTML/PDF）、指标历史库属后续迭代，当前版本不含。
- 随附权重为合成数据训练，见上文"模型"一节。

## 许可

MIT，见 [LICENSE](LICENSE)。仓库内第三方组件（Eigen、glm、spdlog、rapidjson、SARibbon）与构建时可选引入的 Qt、OpenCV、ONNX Runtime、LibTorch、TensorRT、Open3D 均遵循各自上游许可证，商用前请自行核对对应版本条款。
