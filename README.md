# 鉴云 CloudSentry（PCDV）

面向工业 AOI 的点云深度学习算法验证平台。Windows 桌面端，C++20 / Qt 6 / OpenGL 4.3 自研渲染，算法以独立 C ABI DLL 交付。

---

## 这个项目解决什么问题

点云 SOTA 算法大多停在 Python 研究代码里：跑一次要先复现环境，换推理后端要重写一遍胶水，和经典方法对比靠人肉截图，指标口径各写各的。于是"这个算法到底能不能上产线"始终给不出一个可复现的答案。

CloudSentry 把这条链路固定成一台实验台，用四个"同一个"消除这类不确定性：

- **同一条流水线** — 导入 → 推理 → 前后对比 → 误差着色 → 定量指标 → 导出，每一步的输入、参数、结果都在同一次会话里留痕，而不是一堆一次性脚本。
- **同一个口径** — 每个深度学习算法都必须与同方向的经典基线（SOR / ICP / 法向异常）在相同数据、相同指标定义下并排跑。达标与超标用状态色直接给结论，"看起来还行"不构成结论。
- **同一个交付形态** — 四个方向各自编译成一个独立 DLL，接口契约与精度指标一起交付。验证通过即可嵌进 AOI 主软件；验证不过就留在平台上继续迭代，不污染产线代码。
- **同一份推理底座** — ONNX Runtime / LibTorch / TensorRT / Open3D-ML 四选一，业务代码不感知后端差异；选中的后端不可用时按固定顺序回退，并在 Console 留下原因。

它不是点云编辑器（不是 CloudCompare 替代品）——视口手感对标 CloudCompare，但产品目标是"验证算法"，不是"编辑模型"。

## 功能

### 数据

| 能力 | 说明 |
| --- | --- |
| 点云导入 | PLY / PCD（自研读写器）、TXT / ASC / XYZ（ASCII，支持 `#` / `//` 注释、表头列映射如 `x y z intensity r g b`、空格/TAB/逗号分隔；XYZ+RGB 支持表头列、末尾 3 列 0–255 字节色与 0..1 浮点色自动识别）、OBJ（顶点 + 可选顶点色）、STL（二进制/ASCII，三角顶点去重）；LAS / LAZ / E57 需安装 Open3D |
| 深度图导入 | 16bit / 8bit 单通道 PNG / TIFF（OpenCV 可选依赖，缺失时明确提示）；同名 `.json` sidecar 提供 `scale/offset` 标定；选中后在视口二维显示（Viridis 伪彩 / 灰度可切换，带原始值色标与标定信息），属性面板显示尺寸、位深、原始值域与物理深度范围；支持拖放与最近文件 |
| 导出 | 点云 PLY / PCD，指标 CSV（追加行，便于多次实验汇总） |
| 数据组织 | 数据树按来源/结果分组，属性面板显示点数/尺寸、来源路径、标量场统计（深度图显示尺寸/位深/值域/标定）；支持拖放导入 |

### 3D 视口

- **自研 OpenGL 渲染**：八叉树 LOD + VBO/SSBO 分块上传，点预算可调（1–8M），百万级点云可交互。
- **相机**：左键旋转、中键平移、滚轮缩放；六视图 + 等轴测 + 贴合包围盒（F 键）、网格/坐标轴开关（G 键）。
- **着色**：顶点 RGB（含亮度增益）、法线着色、标量场 LUT（viridis / turbo / coolwarm / 灰度）、强度灰度、类别着色；视口右缘色标条与激活标量场联动；测量特征实例可选中高亮（命中点提亮强调色、其余点压暗）。
- **渲染控制**：「视图与显示」停靠在左侧数据树下方（不遮挡 3D 视口）：视图预设、着色、色带、点大小 1–8 px 实时生效、RGB 增益 0.25–4.00×、法线线段可视化、LOD 点预算、视口背景双档；文件页签「视图面板」可一键收起侧栏换全宽视口。
- **视口布局**：单视口 / 左右分屏 / 四视口，相机可链接（对比场景下两个视口同步转动）。
- **拾取**：Alt+左键框选统计点数与包围盒，Ctrl+左键点选读取坐标。

### 四个算法方向（共 21 个算法 id，统一 C ABI）

每个方向 = 1 个 DLL、多个算法，统一登记在 `ModelRegistry::validAlgoIds()`，共用同一套指标口径。深度学习算法无权重/后端不可用时按约定回退到确定性经典基线，并在 `log_text` 明示"已回退"。

| 方向（DLL） | 算法 id | 说明 |
| --- | --- | --- |
| 点云去噪（`pcdv_denoise`） | `denoise.dmrdenoise` | DMR-Denoise（ONNX，1024 点 patch，上层分块） |
| | `denoise.score-denoise` | ScoreDenoise / PointCleanNet 风格去噪（DL，缺失回退 ROR） |
| | `denoise.upsample` | 点云上采样/补全（DL，缺失回退几何细分，factor=2/4） |
| | `denoise.dsnet` | **DSNet 渐进路由去噪**（cz-61/DSNet「Routing on Demand」C++ 解析移植）：法向相似判别 ρ → 反向单调对数决策 Γ → 多级 MLS-jet 局部曲面投影（含法向门控/色散保边）→ 指数权补丁拼接；CPU 确定性、无外部权重，单测/法兰样例验证见 [`docs/dsnet.md`](docs/dsnet.md) |
| | `denoise.sor` / `denoise.ror` | 统计离群点移除 / 半径离群点移除基线 |
| 点云配准（`pcdv_register`） | `register.geotrans-icp` | 深度配准网络（PointNet 6DoF 回归）+ ICP 精配 |
| | `register.icp` | point-to-point ICP 基线 |
| | `register.quality-eval` | 配准质量评估：重叠率、内点 RMSE、综合质量分 `overlap·exp(-rmse/thr)` |
| 缺陷检测（`pcdv_defect`） | `defect.pointnet2-seg` | PointNet 逐点语义分割（6 类：OK / 凹坑 / 划痕 / 气泡 / 异物 / 边缘缺损） |
| | `defect.ptv3-seg` | PointTransformer V3 风格分割（DL，缺失回退法向异常） |
| | `defect.anomaly-3d` | 3D 无监督异常检测（DL，缺失回退局部平面残差 + 分位数阈值） |
| | `defect.normal-anomaly` | 局部曲率法向异常基线 |
| | `defect.surface-residual` | 经典表面残差基线：共享基元（平面/圆柱/球）+ 外法向负残差凹陷 + 连通簇，区分凹坑/划痕（无 GT 时判定为 unknown/no_gt） |
| | `defect.instance-seg` | 3D 实例分割（前景残差/标签 + 半径搜索 + 并查集连通分量） |
| | `defect.multimodal-seg` | 多模态缺陷检测（点云曲率 + 深度图梯度融合；无深度图回退曲率基线） |
| | `defect.text-prompt-seg` | 文本提示分割（关键词 → 目标类别 + 曲率阈值；空提示返回 INVALID_ARG） |
| 点云测量（`pcdv_measure`） | `measure.primitive-seg` | 基元分割：RANSAC 平面 + 最小二乘球拟合，逐点基元标签与残差 |
| | `measure.dimensions` | 尺寸测量：PCA 主轴定向包围盒、AABB 三向尺寸、厚度、平面度（含名义尺寸/公差判定） |
| | `measure.feature-extract` | **特征自动识别抽取**：平面 / 圆柱 / 圆孔 / 球面实例 + 逐点标签/残差 + 置信度；叠加 DL 局部形状先验（ONNX，5 类，PCA 规范坐标 + 二次增强 [K=48,9]）做置信度有界调制与边界点补全，模型/后端不可用自动回退纯经典 |
| | `measure.reverse-model` | **OCCT 逆向建模与 STEP 导出**：由识别特征构造 BRep 面片 → 缝合/实体化 → STEP（AP214IS/MM）→ 三角化面积加权采样预览点云（可选依赖 OCCT 7.9，缺库时明确回退） |

缺陷结果按类别着色，缺陷点红色脉冲高亮（800ms 循环），并给出 OK / NG 结论与按类计数。测量结果可一键导出 JSON 报告（`out/reports/measure_*.json`，含特征摘要 `feature_summary` 与逆向建模 `reverse_model` 摘要）；**「点云测量」页签新增「特征识别」面板**：特征抽取 / 逆向建模 / 特征列表 / 导出 STEP，特征列表 Dock 逐实例展示几何、点数、残差与置信度，选中行即在视口高亮该特征（其余点压暗），低置信特征仅数值标警示色。缺陷页签支持"回流训练样本"（当前结果写入 `out/active_learning/` 作为主动学习样本，含 PLY + JSON 元数据含标签直方图）。

特征抽取算法、DL 先验训练/融合公式、OCCT 流程、参数 schema 与 ≥10 个开源仓库 + SOTA 论文调研详见 [`docs/feature-extraction.md`](docs/feature-extraction.md)。

### 智能分割工作台（v1.8，Ribbon 第 6 页签，快捷键 `6`）

面向图像 / 深度+RGB 的 **Label Anything 风格交互式实例分割**：导入 RGB / 灰度 / 深度+RGB → 点选（可多点，`Shift+左键` 负点排除）/ 矩形 / 圆形 / 套索提示 → 自动分割主目标并搜索相似物体 → 画布高亮叠加与实例列表联动 → 导出掩膜 / 叠加图 / JSON；支持 **多套深度学习模型与传统方法切换 + 传统辅助组合**。

| 类别 | 可选项 |
| --- | --- |
| 主模型（下拉可切换） | **自训 ONNX**：`PromptUNet`（U-Net 交互分割）、`PromptASPP`（多尺度空洞卷积，**默认**）、`SaliencyNet`（无提示显著性，无提示也可自动分割）；**开源 SOTA（v1.8）**：`SlimSAM`（SAM 蒸馏 8bit，13 MB，入库）、`DINOv3-Proto`（DINOv3 ViT-S/16 补丁特征 + 正负原型匹配，免训练，22 MB，入库）、`PicoSAM3`（1.37M 纯 CNN，仅框提示 ROI，5.5 MB，入库，单框 ~4 ms）、`MobileSAM`、`SAM 2.1 Hiera-Tiny`（uint8，原生框提示，大权重由 `tools/fetch/fetch_seg_sota.py` 拉取）；传统：`图割 GraphCut`、`区域生长 RegionGrow`、`分水岭 Watershed`。下拉按「自训 / 开源 SOTA / 传统」分组并带来源+许可 tooltip，权重缺失显示「（未就绪）」 |
| 传统辅助（后处理，可组合任意主模型） | `无后处理` / `引导滤波细化` / `区域生长精修` / `分水岭修边` / `图割融合`（DL 概率作为图割一元先验）/ `DeepRefine 细化`（ONNX 边界细化网络） |
| 相似物体 | 颜色 512 维直方图 BC + 深度直方图 BC + 形状相似度综合打分；`相似阈值`（0.50–0.98）、`深度权重`（深度+RGB 用于区分同色不同深物体）、`最小面积比` 可调；负点所在区域不参与匹配 |
| 交互与显示 | 2D 画布覆盖 3D 视口；滚轮以光标缩放 / 中键平移 / 双击适应；实例色叠加 + 徽标（`1 主`/`2`…）、选中行高亮其余压暗、逐实例勾选显隐；显示通道：原图 / 深度伪彩（Viridis）/ 深度灰度；HUD 与悬停像素 RGB/深度读数 |
| 导出 | `out/exports/seg_<时间戳>/`：`mask_primary.png`、`mask_labels.png`、`overlay.png`、`result.json`；另有单文件导出主目标掩膜（多实例附标签图）与叠加图 |

```bash
python tools/fetch/fetch_seg_sota.py --verify   # 校验 10 个 SOTA 权重 sha256（入库 3 个模型 + 按需拉取 2 个）
python tools/fetch/fetch_seg_sota.py            # 拉取缺失的 MobileSAM / SAM 2.1 Hiera-Tiny（hf-mirror，失败回退 huggingface）
python tools/train/export_picosam3_onnx.py --repo <picosam3 源码> --ckpt <LibrePicoSAM3pico.pt> --out models/segmentation/sota/picosam3/picosam3_96.onnx  # 复现 PicoSAM3 ONNX
```

算法、自训 4 模型训练/指标、**开源 SOTA 模型接入（SAM 3/3.1、DINOv3、SAM 2.1、SlimSAM、MobileSAM、EfficientSAM3、PicoSAM3、HQ-SAM 等调研与选型，v1.8）**、传统方法、相似目标评分公式、导出 schema、UIUX 规范与 **10 轮开发-审计-修改记录** 详见 [`docs/segmentation.md`](docs/segmentation.md)（v1.8 见 §6.4 与 §13）。

### 推理后端

| 后端 | 状态 | 说明 |
| --- | --- | --- |
| ONNX Runtime 1.20（默认） | 完整实现 | CUDA EP + CPU EP；无 GPU 时自动落 CPU |
| LibTorch 2.6 | 完整实现 | TorchScript 兜底，覆盖难导出 ONNX 的算子 |
| TensorRT 10.4 | 需 engine | 低延迟路径，首次推理构建 engine 并缓存 |
| Open3D-ML 0.20 | 需源码编译 PyTorch ops | 第四后端 + LAS/E57 读入 |

缺库的后端编译为桩：状态栏就绪灯显示灰色并给出原因，执行时按 `ort → torch → trt → open3d` 回退，不会崩。

### 工程形态

- **四个算法 DLL**：`pcdv_denoise` / `pcdv_register` / `pcdv_defect` / `pcdv_measure`，导出同一族 7 个 C 函数（ABI 版本查询、provider id、算法清单、参数 schema、execute、free_output、selftest），STL 不跨 DLL 边界，句柄可热替换。
- **异步执行**：推理在后台线程，长任务可中止（Esc / 按钮），UI 不冻结。
- **分块推理**：大点云按块喂给网络，避免一次性占满显存。
- **无头验收**：`--uitest` 在进程内把鼠标/滚轮事件投递给窗口，逐项断言控件命中、交互副作用、特征列表解析与渲染联动、AI 助手 Dock/桥/工具/审批/截图、上下文条/数据树筛选与显隐/指标读数/参数重置/帮助浮层/Toast（空场景 44 项、导入点云后 45 项，含 9 项智能分割断言），不依赖窗口是否被别的程序遮挡；`--docshots=<dir>` 走完整演示链路采集 22 张 UI 截图（含特征列表与高亮、逆向建模预览、AI 助手对话与写操作审批条）；`--panelshots=<dir>` 逐面板采集 13 张巡检截图（空态引导 / 数据树筛选 / 参数表单 / 指标读数 / 运行历史对比 / 命令面板 / 快捷键帮助 / Toast / AI 配置 / Console），改造说明见 [`docs/panel-audit.md`](docs/panel-audit.md)；`--segshots=<dir>` 驱动智能分割页签真实鼠标交互（点/矩形/圆/套索 → 灰度 → 深度+RGB → PromptASPP/PromptUNet/SaliencyNet 切换 → 导出 → 缩放 → SlimSAM / DINOv3-Proto / SAM 2.1 切换）采集 17 张巡检截图。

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

启动后：文件页签导入点云 → 左侧数据树选中对象 → 切到算法页签（点云去噪 / 点云配准 / 缺陷检测 / 点云测量，数字键 1–5 可切页签含文件）→ 选算法与后端 → 执行 → 看指标面板与视口高亮 → 导出结果。文件页签的"智能助手"输入框支持自然语言/短指令（如：俯视、等轴测、去噪推理、测量推理、缺陷高亮、导出指标、回流训练样本、中止）；**「AI 助手」（Ctrl+J）** 打开右栏助手面板：可配置 OpenAI 兼容模型或直接用离线指令，让 AI 读工作区、解释/对比运行、快照参数、生成报告与技能（写操作先弹审批条，详见 `docs/ai-features.md`）。

仓库自带 4 份可直接导入的样例（`samples/`，mm 量级，2000–3000 点）：

| 文件 | 几何 |
| --- | --- |
| `plane_defect.xyz` | 平面 + 局部凹坑/凸起，含测量噪声 |
| `cube_rgb.asc` | 立方体六面，带 RGB |
| `sphere_noisy.txt` | 球壳 + 高斯噪声，带强度 |
| `gear_profile.xyz` | 12 齿齿轮轮廓 |
| `scan_rgb01.xyz` | 带表头 `x y z r g b` 的 XYZ+RGB 样例（0..255 顶点色） |
| `industrial/flange_pipe.xyz` | 法兰管件（37 180 点，XYZ+强度，mm）：平面/外圆柱/内孔/6 个螺栓孔，用于特征抽取与 OCCT 逆向建模 |

### 5. 验证

在仓库根目录执行：

```bat
out\bin\pcdv.exe --selftest                                :: 四个 DLL 的 ABI 握手 + 模型清点
out\bin\pcdv.exe --uitest                                  :: 进程内 UI 自检（空场景 44 项：含 AI 6 项 + 工业界面 6 项 + 智能分割 9 项）
out\bin\pcdv.exe --uitest --open=samples\cube_rgb.asc      :: 带数据（45 项）
out\bin\pcdv.exe --docshots=docs\assets\screenshots        :: 采集 HTML 文档使用的 22 张 UI 截图（含特征列表 / 特征高亮 / 逆向建模 / AI 助手与审批条）
out\bin\pcdv.exe --panelshots=out\panelshots_iter1         :: 逐功能面板巡检 13 张截图（2400×1440）：空态 / 数据树 / 参数 / 指标 / 运行历史 / 命令面板 / 帮助 / Toast / AI / Console
out\bin\pcdv.exe --segshots=out\segshots_iter1             :: 智能分割页签实机交互巡检 18 张截图（2400×1440）：空态 / 点·矩形·圆·套索 / 选中高亮 / 灰度 / 深度+RGB / 多模型切换 / 导出 / 缩放 / SlimSAM·DINOv3-Proto·SAM 2.1·PicoSAM3
out\bin\pcdv.exe --ai-context                              :: 导出 out\ai\context.json（实时工作区快照）后退出
out\bin\pcdv.exe --open=samples\depth_sample.png --shot=shot.png :: 深度图伪彩显示 + sidecar 标定
out\bin\pcdv.exe --shot=E:\temp\shot.png                    :: 用 Qt 自身渲染截图（含 GL 内容）
out\bin\pcdv_tests.exe                                     :: gtest 套件（95 项：ABI/21 算法注册表/判定与 run 工单/指标（含配准空指针回归）/模型扫描/法线(含加权法向)/网格读入/深度图/自然语言指令/四 DLL 真实执行冒烟（含 DSNet 路由去噪）/图像分割 20 项含 SOTA 6 项）
```

`--uitest` 输出形如 `RESULT 44 PASS 0 FAIL`（空场景）/ `RESULT 45 PASS 0 FAIL`（带点云），退出码 0 表示全过。

Python 侧自检与报告生成（Python 3 标准库，无需安装依赖）：

```bash
python tools/mcp/selftest.py          # MCP 端到端自检（48 项：工具清单/作业/只读/审计/埋点）
python tools/agent/selftest.py        # Agent 自检（73 项：Plan 零写入/审批拒绝/检查点恢复/--json 退出码）
python tools/ai/selftest.py           # AI 内核自检（74 项：配置掩码/重试/会话/工作区/28 工具/快照/技能/报告/工具循环/桥）
python tools/mcp/ai_selftest.py       # AI MCP server 自检（25 项：10 工具/只读拒绝/技能哈希守卫/审计）
python tools/reportgen/eval_metrics.py && python tools/reportgen/build_reports.py  # 重算评测并重建 11 页 HTML 报告
```

### 6. 模型

`models/<algo_id>/<version>/` 下每个算法一份 `model.json` 清单（backend、输入输出、指标阈值、许可证），SOTA 算法另有 `model.onnx`。仓库内随附的轻量权重（合计约 2.3 MB）分别是 DMR-Denoise 官方 MIT 权重转出的 ONNX、本项目的配准/分割网络、`measure.feature-extract` 的 5 类局部形状先验（`models/measure.feature-extract/1.0.0/model.onnx`，119 956 字节，训练与导出脚本 `tools/train/train_feature_prior.py`），以及智能分割工作台的 4 个自训 ONNX 模型（`models/segmentation/`：`prompt_unet.onnx` 145 KB / `prompt_aspp.onnx` 78 KB / `saliency_net.onnx` 184 KB / `boundary_refiner.onnx` 144 KB；训练/导出脚本 `tools/train/train_seg_models.py`，样例生成 `tools/synth/gen_seg_samples.py`）和 4 个开源 SOTA 模型（`models/segmentation/sota/`：`SlimSAM` 13 MB、`DINOv3-Proto` ViT-S/16 8bit 22 MB 入库；`MobileSAM` 43 MB、`SAM 2.1 Hiera-Tiny` uint8 61 MB 由 `tools/fetch/fetch_seg_sota.py` 按 sha256 拉取；清单统一在 `seg_models.json`，schema `pcdv.seg.models/2`）。

> **这些权重是用程序化合成数据训练/转换的，只证明"模型链路真跑通、指标可计算"，不代表工业件精度。** 上真实产线前必须用工业标注数据重训，并重新标定验收阈值。详见 `models/README.md`。

指标阈值、类别表（`models/defect.classes.json`）、配准体素尺度（`models/register/voxel.json`）都是纯文本配置，可直接修改，无需重编。

### 7. MCP 数据服务（MCP over stdio，Python 纯标准库）

Python 3 客户端可通过 MCP（stdio JSON-RPC 2.0）查询算法清单、运行工单、判定与 digest、报告，并提交推理作业：

```bash
python tools/mcp/pcdv_mcp.py --read-only --caller cline    # 只读：写工具一律 -32012 并留审计
python tools/mcp/pcdv_mcp.py --caller my-agent             # 可写：submit_run / build_reports / job(cancel)
python tools/mcp/selftest.py                               # 端到端自检（48 项断言）
```

在 Cline / Claude Desktop 的 `mcpServers` 里加入（路径换成本机仓库位置）：

```json
{
  "mcpServers": {
    "pcdv-data": {
      "command": "python",
      "args": ["E:/Hexagon/ni_ai/tools/mcp/pcdv_mcp.py", "--read-only"],
      "env": { "PCDV_MCP_CALLER": "cline", "PCDV_USER_ID": "engineer-a" }
    }
  }
}
```

- 10 个工具：`list_algorithms` / `get_algorithm` / `list_runs` / `get_run` / `compare_runs` / `list_reports` / `read_report` / `submit_run` / `job` / `build_reports`（`run_algorithm` 为 `submit_run` 的兼容别名）。
- `submit_run` 立即返回 `job_id`（异步），`job(action=poll|cancel)` 跟踪 / 取消；同一时刻只允许一个任务，冲突返回 `-32011 BUSY`。
- 权限：`--read-only` 每次调用重校验；输入路径受 `--allow-root` 白名单约束（越界 `-32013`）；审计写 `out/audit/mcp-audit.jsonl`（只记文件名，不记绝对路径），埋点写 `out/telemetry/events.jsonl`（`mcp_tool_called` / `mcp_tool_denied`）。
- `pcdv_cli.exe` 依赖 Qt 运行时：MCP 会自动从 `scripts/build.sh` 的 `QT=` 探测 `bin` 目录，也可用 `PCDV_QT_BIN` 或 `--qt-bin` 指定。
- 完整工具契约、错误码与示例见 [`docs/mcp.md`](docs/mcp.md)。

### 8. 确定性 Agent（Plan/Act + 审批 + 检查点 + 领域技能）

`tools/agent/pcdv_agent.py` 是一个不调用大模型的本地 Agent：关键词 → 固定模板（run / compare / build_reports / status / discovery），所有工具调用经 MCP server，写操作先建检查点、先展示变更再等人工 `y/N`，`--json` 输出单份机器可读摘要与退出码（0 成功 / 2 用法 / 3 拒绝 / 4 步骤失败 / 5 检查点错误）。

```bash
python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测" --plan-only --json   # Plan：只读零写入，写步骤只列计划
python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测"                      # Act：打印变更清单，等 y/N 审批
python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测" --yes --json         # Act 自动批准（CI）；输出 run_id / verdict / unknown_reason
python tools/agent/pcdv_agent.py --goal "对比最近两次运行" --json             # 只读：equivalence=strict/sampled/different
python tools/agent/pcdv_agent.py --goal "重建报告" --yes --json               # 写：检查点 cp-01 备份 19 个报告文件后重建 11 页
python tools/agent/pcdv_agent.py --restore cp-01 --json                       # 恢复检查点：回灌文件（sha256 校验）+ 拨回 run 指针；日志只追加
```

| 模板 | 触发关键词（优先级自上而下） | 步骤 | 写步骤 |
| --- | --- | --- | --- |
| `compare` | 对比 / 比较 / compare / diff | `list_runs` → `compare_runs` | 无 |
| `build_reports` | 报告/report + 重建/生成/刷新/更新 | `list_reports` → `build_reports` | `build_reports` |
| `run` | 跑 / 执行 / 推理 / 检测 / run / submit | `list_algorithms` → `get_algorithm` → `submit_run` → `job poll` → `get_run` | `submit_run` |
| `status` | 历史 / 状态 / 最近 / 列表 / 查看 | `list_runs` → `list_reports` | 无 |
| `discovery` | 其它 | `list_algorithms(query)` → `list_runs` | 无 |

- Plan 模式 MCP 以 `--read-only` 启动；Act 写步骤先建 `out/agent/<session>/checkpoints/cp-XX.json`（备份 `reports/*.html`、`eval.json`、`iterations.json`、`raw/instances_*.jsonl`），打印变更清单，空输入/非 y 一律拒绝（exit 3，无新增 run/job）。
- 会话日志 `out/agent/<session>/transcript.jsonl`（只追加）与 `state.json`（`current_run_id` 指针）；埋点 `agent_session_started` / `approval_shown` / `approval_approved` / `approval_rejected` / `checkpoint_restored` 写 `out/telemetry/events.jsonl`，不含绝对路径。
- 领域技能（Markdown 流程，不含代码）：`skills/defect-eval/SKILL.md`（缺陷评测）、`skills/param-sweep/SKILL.md`（参数扫描）、`skills/failure-review/SKILL.md`（失败实例回流）。
- 完整参数、摘要字段、退出码与恢复语义见 [`docs/agent.md`](docs/agent.md)，技能索引见 [`skills/README.md`](skills/README.md)。

### 9. 内置 AI 助手（v1.5，参考目思 MossFlow）

`tools/ai/` 提供 OpenAI 兼容的助手机制（纯标准库）：**28 个工具** + 多会话 + 参数快照 + 技能守卫 + AI 报告 + AI MCP server（`tools/mcp/pcdv_ai_mcp.py`，10 工具），
桌面端在文件页签「AI 助手」（Ctrl+J）以右栏 Dock 打开，参考 <https://www.pointscloud.com.cn/> 的「AI 是能操作工作区的 Agent」设计。

```bash
python tools/ai/pcdv_ai.py --list-tools            # 28 个工具（read / ui / write 与需审批标注）
python tools/ai/pcdv_ai.py -m "解释最近一次运行"   # 单轮：读工作区 + 工具调用 + 回答（无密钥自动走离线指令）
python tools/ai/pcdv_ai.py -m "对比最近两次运行" --json
python tools/ai/pcdv_ai.py --config                # 当前配置（密钥只显示掩码）
python tools/mcp/pcdv_ai_mcp.py --read-only        # 外部 Agent：AI MCP server（工作区/解释/快照/技能/报告）
```

- **模型接入**：默认 `https://api.deepseek.com/v1` + `deepseek-flash`；配置在 `out/ai/config.json`，环境变量 `PCDV_AI_API_KEY` / `PCDV_AI_BASE_URL` / `PCDV_AI_MODEL` / `PCDV_AI_VISION` 优先；密钥只显示掩码（`sk-7****fb9d`），界面「测试连接」真实发一条最短请求，临时错误重试一次；无密钥时为**离线指令模式**（俯视/四视口/切页签/解释/对比/快照/技能/配置等确定性路由）。
- **读得懂**：`out/ai/context.json` 是桌面端实时工作区快照（页签、实体、算法与参数、视图、特征摘要、最近运行、日志尾），`get_workspace` / `workspace_text` 读取；也可 `pcdv.exe --ai-context` 手工导出。
- **改得动**：`ui_action`（白名单 Ribbon 动作）、`ui_select_entity`、`ui_capture_view`（抓整窗到 `out/ai/shots/`）、`ui_set_params`、`snapshot_params` / `restore_snapshot` / `undo_snapshot`、`run_algorithm`（`pcdv_cli run`，`source=batch`、`session=ai-*`）。
- **审批**：`needs_approval` 的写工具（运行推理、写回参数、恢复/撤销快照、重建报告、新建/修改技能）先在面板弹出**审批条**展示影响面，点「批准」才执行；拒绝回填 `USER_REJECTED` 且不产生任何写入。
- **完整性守卫**：`update_skill` 必须带 `read_skill` 给出的 `expected_sha256`；被引用时先返回影响文件清单、需 `confirmed_impact=true`；写入原子化、失败回滚；所有工具调用记 `out/ai/audit.jsonl`（脱敏，不含密钥与点云）。
- **报告**：`create_report` 生成 `reports/ai_report_<时间戳>.html`（自包含、内嵌最多 6 张 Base64 截图、zh/en/ko 按可用译文启用、亮/暗主题切换）。
- 完整内容（架构图、28 工具表、桥协议、十轮迭代记录、限制）见 [`docs/ai-features.md`](docs/ai-features.md)。

---

## 目录结构

```
app/          主程序：Ribbon 页签、四区布局、数据树、属性/参数面板、Console、状态栏、UI 自检
renderer/     OpenGL 渲染引擎：八叉树 LOD、相机、着色、色标条、网格轴、HUD、视口布局
algorithms/   四个算法 DLL（pcdv_denoise / pcdv_register / pcdv_defect / pcdv_measure）+ 公共校验
inference/    推理后端抽象（ORT / LibTorch / TensorRT / Open3D-ML）+ 模型注册表 + CUDA 上下文
algo_sdk/     DLL 契约（C ABI 头文件）+ Provider 加载与注册
common/       点云、标量场、SE(3)、KD 树、法线估计（含加权 PCA）、指标容器、自然语言指令映射、日志、图像帧/交互式分割引擎（ImageFrame/ImageSegmentation：DL 主模型 + 图割/区域生长/分水岭 + 传统辅助 + 相似目标）
io/           点云读写（PLY/PCD/ASCII/OBJ/STL）、深度图读写、图像读入（RGB/灰度/深度+RGB 自动配对）、分割结果导出（掩膜/叠加图/JSON）、CSV 指标导出
models/       模型仓库（manifest + 轻量 ONNX；segmentation/ 为 4 个分割模型）
samples/      示例点云；samples/seg/ 为智能分割样例（RGB/灰度/深度+RGB 与深度标定 sidecar）
tests/        gtest 套件
docs/         产品/架构/规格文档与 ADR
skills/       领域技能说明（defect-eval / param-sweep / failure-review）
tools/        依赖拉取脚本、fetch 开源权重拉取（fetch_seg_sota.py）、reportgen 报告/评测生成、mcp MCP 数据服务与自检、agent 确定性 Agent（Plan/Act + 审批 + 检查点）、synth 样例合成（含 seg_samples 生成）、train 训练脚本（特征先验 / 4 个分割模型）、ai AI 内核（助手/工具/快照/技能/报告/桥）
3rdparty/     eigen / glm / spdlog / rapidjson / SARibbon
```

## 文档

| 文档 | 内容 |
| --- | --- |
| `docs/index.html` | **HTML 文档中心入口**（概念导航：9 个功能模块的设计文档 + 使用指南、整体架构、16 张 UI 截图索引） |
| `docs/architecture.html` | **HTML 整体软件架构设计**（分层组件图、端到端数据流、线程/并发、DLL 契约、后端回退、一次推理完整时序、部署与构建验证） |
| `docs/modules/<模块>/design.html` | 每个功能模块的设计方案 + UML 类图 / 时序图 / 活动（流程）图 / 状态图 |
| `docs/modules/<模块>/guide.html` | 每个功能模块的交互与使用指南，含真实 UI 截图 |
| `docs/PRD.md` | 产品定位、用户故事、需求池与优先级 |
| `docs/ARCHITECTURE.md` | 技术选型矩阵、模块依赖、渲染管线、DLL 契约、推理后端分层 |
| `docs/SPEC.md` | 规格契约：MVP 范围、接口锁定、验收标准（EARS） |
| `docs/UIUX.md` | 设计系统、交互表、页面布局（含迭代 5 特征列表 / 特征高亮规范） |
| `docs/feature-extraction.md` | **点云特征自动识别抽取与逆向建模**：经典+DL 混合算法、融合公式、OCCT/STEP 流程、参数与指标 schema、UI 设计、≥10 个开源仓库与 SOTA 文献调研、五轮迭代验收记录 |
| `docs/segmentation.md` | **智能分割工作台（v1.8）**：RGB/灰度/深度+RGB 导入、点/矩形/圆/套索提示、4 个自训 ONNX（PromptUNet/PromptASPP/SaliencyNet/DeepRefine）+ 5 个开源 SOTA（SlimSAM/MobileSAM/SAM 2.1/DINOv3-Proto/PicoSAM3）+ 传统图割/区域生长/分水岭 + 辅助组合、相似目标评分、导出 schema、UIUX、测试证据；§13 含 SAM 3/3.1、DINOv3、SAM 2.1、EfficientSAM3、PicoSAM3、HQ-SAM 等调研与 v1.8（含 §13.6 PicoSAM3 接入）迭代记录 |
| `docs/dsnet.md` | **DSNet 渐进路由去噪（v1.9，`denoise.dsnet`）**：上游 cz-61/DSNet「Routing on Demand」的 C++ 解析移植——单位球归一、FPS 补丁、法向相似 ρ、反向单调对数决策 Γ、多级 MLS-jet 投影（法向门控 + 色散保边）、指数权拼接；上游逐函数对照、参数表、验证数据（94 项 gtest、法兰样例 RMSE）与局限（上游权重/许可未发布） |
| `docs/audit-remediation-2026-12-31.md` | **CodeChecker 静态审计整改记录**：P0 空指针（`RegistrationMetrics`）修复+回归、P1 异常安全/err33-c/索引拓宽、P2 递归改显式栈/死存储/重复分支、84 处窄化与 29 处循环转换等 MEDIUM 清零；复跑 150/150 后项目内 HIGH/MEDIUM/UNSPECIFIED=0，剩余仅批量风格类与第三方头告警 |
| `docs/api/ALGO_SDK.md` | 算法 DLL 的 ABI 与调用约定 |
| `docs/api/BACKEND_STATUS.md` | 四后端的就绪判定与回退链 |
| `docs/mcp.md` | MCP 数据服务（stdio JSON-RPC 2.0）：10 个工具、单飞行锁、只读模式与审计、客户端配置示例 |
| `docs/agent.md` | 确定性 Agent：Plan/Act 路由模板、审批语义、检查点与恢复、摘要字段与退出码、埋点、自检 73 项 |
| `docs/ai-features.md` | **内置 AI 助手（v1.5，参考 MossFlow）**：28 工具、桥协议、模型接入与掩码、工作区上下文、参数快照、技能 SHA-256 守卫、AI 报告、AI MCP server（10 工具）、10 轮迭代与验收 |
| `docs/panel-audit.md` | **工业级 AOI 界面巡检与改造（v1.6）**：13 张面板截图巡检、逐面板差距（Before→After）、10 轮迭代与回归、剩余 backlog |
| `skills/README.md` | 领域技能（缺陷评测 defect-eval / 参数扫描 param-sweep / 失败实例回流 failure-review）索引与约定 |
| `docs/decisions/` | 架构决策记录（ADR）与未决项登记册 |
| `models/README.md` | 模型清单、权重来源与校验方式 |

HTML 文档由 `tools/docgen/` 生成（需要 Python 3 与 Graphviz `dot`）：

```bat
python tools\docgen\build_docs.py
```

生成器会重写 `docs/*.html`、`docs/modules/*/*.html`、`docs/assets/diagrams/*.svg` 与 `docs/assets/doc.css`，并校验本地引用、SVG 合法性与占位符。功能升级/新增时请同步更新对应 `tools/docgen/content_*.py` 并重新生成；文档只描述当前实现，不保留历史修改记录。

## 已知限制

- 仅 Windows；仅深色主题（双档仅指视口背景深浅）。
- LAS / LAZ / E57 依赖 Open3D；未安装时导入会明确报错。
- 训练管道、HTML/PDF 报告导出、指标历史库属后续迭代，当前版本不含（测量报告为 JSON）。
- P0–P2 新增的深度学习算法（`denoise.score-denoise`、`denoise.upsample`、`defect.ptv3-seg`、`defect.anomaly-3d`、`defect.multimodal-seg`、`defect.text-prompt-seg`）尚无随附权重，当前自动回退到确定性经典基线并在日志明示。
- 随附权重为合成数据训练，见上文"模型"一节；`measure.feature-extract` 的 DL 先验仅用于置信度校准与边界补全，不替代经典几何拟合。
- 智能分割：4 个自训 ONNX 模型在合成工业场景上训练（PromptUNet 对区域提示偏保守、SaliencyNet 仅作无提示初筛）；实拍/复杂纹理目标可改用开源 SOTA 模型（SlimSAM / MobileSAM / SAM 2.1 Hiera-Tiny / DINOv3-Proto / PicoSAM3，均走本地 ONNX Runtime，SlimSAM / DINOv3-Proto / PicoSAM3 随仓库入库，MobileSAM / SAM 2.1 需 `tools/fetch/fetch_seg_sota.py` 拉取）并微调 `相似阈值/深度权重`；PicoSAM3 仅框提示且 ROI 框远大于目标时易过分割；`SegOnnxRunner` 默认 CPU EP（`PCDV_SEG_CUDA=1` 尝试 CUDA EP，失败回退），深度图与 RGB 必须同分辨率；DINOv3 为 Meta 自定义许可；SAM 3/3.1 权重 gated 未内置（详见 `docs/segmentation.md` §12、§13）。
- `measure.reverse-model` 的 OCCT 为可选依赖（默认探测 `E:/3rdparty/OpenCascade/occt_vc14-64`，可用 `-DPCDV_OCCT_ROOT=<路径>` 覆盖）；未找到时该算法明确回退报错，其余测量算法不受影响。当前按识别特征生成独立面片/缝合壳，尚未做面-面求交裁剪，法兰类样例的 STEP 通常为未闭合面片 Compound（`shells/solids=0`）。
- 解析 CAD 文档（`docs/modules/*.html`）由 `tools/docgen/` 生成；本轮迭代 5 的新增设计/调研先落在 `docs/feature-extraction.md` 与 `docs/UIUX.md`，HTML 文档中心待下次统一重生成。
- 内置 AI 助手（`docs/ai-features.md`）：回归测试用脚本化响应（`PCDV_AI_MOCK_FILE`）与本地 mock HTTP，未用真实外部模型做质量回归；桌面桥依赖 `python`（可用 `PCDV_PYTHON` 指定，缺失时回退本地离线指令）；`get_workspace` 读的是桌面端写出的 `out/ai/context.json`（应用未运行时可能过期）；`ui_capture_view` 抓整窗含侧栏。

## 许可

MIT，见 [LICENSE](LICENSE)。仓库内第三方组件（Eigen、glm、spdlog、rapidjson、SARibbon）与构建时可选引入的 Qt、OpenCV、ONNX Runtime、LibTorch、TensorRT、Open3D 均遵循各自上游许可证，商用前请自行核对对应版本条款。
