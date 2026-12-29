# 智能分割工作台（Ribbon 第 6 页签）设计与实现

> 版本：v1.7（2026-12-29）｜入口：Ribbon「智能分割」页签 / 快捷键 `6`
> 参考产品形态：目思 MossFlow 文档中的 **MossSAM 图像分割工作台**（前景点 / 背景点 / 边界框、掩膜导出）与
> 统一 ROI 交互；在交互式提示之外扩展为「**主目标 + 相似物体**」实例分割，并同时提供多套可切换的
> 深度学习 ONNX 模型与传统图像处理方法（区域生长、分水岭、图割）以及可组合的传统辅助后处理。

---

## 1. 能力总览

| 能力 | 说明 |
|---|---|
| 图像导入 | RGB / 灰度图（PNG / JPG / BMP / TIFF，8/16bit）；**深度+RGB 多通道**：显式选择 RGB+深度图（8/16bit PNG、32F TIFF，尺寸必须一致），或 RGB 文件同目录自动配对 `<base>_depth.png` / `<base>_rgb.png → <base>_depth.png`；深度标定 sidecar `<depth>.json`（`scale`/`offset`，`mm = raw*scale + offset`） |
| 交互提示 | 点提示（左键正点可多个；`Shift+左键` 负点排除）；矩形 / 圆形 / 套索（左键拖拽，松开即分割）；`清除提示`；区域提示与点可叠加（先画区域再点选可修正） |
| 主模型切换 | 深度学习：**PromptUNet**、**PromptASPP**、**SaliencyNet**（无提示显著性，可无提示自动分割）；传统：**图割 GraphCut**、**区域生长 RegionGrow**、**分水岭 Watershed** |
| 传统辅助/后处理 | `无后处理` / `引导滤波细化` / `区域生长精修` / `分水岭修边` / `图割融合` / `DeepRefine 边界细化`（第 4 个 ONNX 模型，可作用于任意主模型结果） |
| 相似物体 | 主目标之外按「颜色直方图 + 深度直方图 + 形状」综合相似度自动搜索其它实例；`相似物体` 开关、`相似阈值`、`深度权重`、`最小面积比` 可调；负点所在区域不参与匹配 |
| 预览与高亮 | 2D 画布覆盖 3D 视口：半透明实例色叠加、实例徽标（`1 主` / `2`…）、选中实例高亮其余压暗、逐实例勾选显隐、区域/点提示绘制；滚轮以光标为中心缩放、中键拖拽平移、双击适应窗口；HUD 与底部工具/像素读数 |
| 显示通道 | 原图 RGB/灰度、深度伪彩（Viridis）、深度灰度；分割始终使用原图 + 深度通道（显示通道不影响算法输入） |
| 导出 | `out/exports/seg_<时间戳>/`：`mask_primary.png`（0/255 主目标）、`mask_labels.png`（0..N 标签图）、`overlay.png`（原图 + 实例色 55% 叠加）、`result.json`（引擎/提示/参数/实例统计）；另有单文件导出掩膜（多实例附带标签图）与叠加图 |
| 上下文/快捷键 | 快捷键 `6` 切页签；`workspaceContext()` 增加 `segmentation` 节点供 AI/外部 MCP 读取；上下文条显示 `智能分割 · <图像 · 实例数>`；命令面板/短指令支持「智能分割 / 图像分割 / 分割推理」 |
| 右侧面板 | 图像信息（尺寸/类型/位深/深度有效像素/标定范围）、显示通道下拉、提示与结果摘要、参数滑块（相似阈值/深度权重/最小面积比 + 相似物体开关）、实例列表（颜色块/面积/相似度/占比、勾选显隐、选中行高亮与详情条） |

截图（`--segshots` 实机巡检，2400×1440）：

| 空态 | 点提示自动分割（6 实例） |
|---|---|
| ![](assets/segmentation/01_seg_empty.png) | ![](assets/segmentation/03_seg_point_auto.png) |
| **选中实例高亮（其余压暗）** | **矩形提示（螺栓 + 相似螺栓）** |
| ![](assets/segmentation/04_seg_instance_selected.png) | ![](assets/segmentation/05_seg_rect_prompt.png) |
| **深度+RGB（深度加权排除远景同色块）** | **SaliencyNet 无提示自动分割** |
| ![](assets/segmentation/09_seg_depth_rgb.png) | ![](assets/segmentation/12_seg_saliency_auto.png) |

---

## 2. 快速上手

1. 启动 `out/bin/pcdv.exe`，按 `6` 或点击 Ribbon「智能分割」。
2. 点击「示例图像」循环载入 `samples/seg/panel_rgb.png` → `panel_gray.png` → `parts_rgb.png`（自动配对深度）；或「导入图像」/「深度+RGB」选择自己的文件。
3. 选择提示工具：`点提示` 点击目标（垫圈请点在环带上，不要点在中心孔）；或 `矩形` / `圆形` / `套索` 框住目标。松开鼠标后**自动执行分割**（提示完成后自动重算；也可点击「执行分割」）。
4. 主模型默认 `PromptASPP`（区域提示与点提示都较稳）；`PromptUNet` 在点提示上更锐利、`图割/区域生长/分水岭` 不依赖模型文件；`SaliencyNet` 可在无提示时直接自动分割当前画面主目标。
5. 辅助默认 `图割融合`（把主模型概率图作为一元先验并入图割，与颜色/深度模型和平滑项联合优化）；也可改为 `引导滤波细化`、`区域生长精修`、`分水岭修边`、`DeepRefine 细化` 或 `无后处理` 对比。
6. 右侧「分割实例」列表：勾选控制显隐，选中行 → 画布高亮该实例（其余压暗），底部详情条显示面积/包围盒/均值颜色/深度。
7. 「导出结果包 / 导出掩膜 / 导出叠加图」写入 `out/exports/`（文件名带时间戳，不覆盖历史结果）。

> 提示：对带孔目标（垫圈）点提示请点在环体材料上；区域提示的套索/矩形应完整包住目标；`Shift+左键` 添加背景点可排除误选的相邻物体或相似目标。

---

## 3. 架构与数据流

```
              SegCanvasWidget（覆盖 m_views 的 2D 画布）
 鼠标手势 ──►  pointRequested / regionRequested（图像像素坐标）
 绘制      ◄── setPrompts / setResult / setSelectedLabel / setHiddenLabels / setDisplayMode
                        │
                        ▼
        SegmentationPageController（页签状态机）
   prompts / frame / options(模型+辅助+参数) / result / 导出 / workspaceContext
     │            │                    │                       │
     ▼            ▼                    ▼                       ▼
SegmentationPanel  Ribbon 动作/下拉   common/ImageSegmentation    io/SegmentationIO
(右栏 params/list) (seg.* + 2 combo)  segmentImage(...)           mask/overlay/result.json
                                            │
                             ┌──────────────┴──────────────┐
                             ▼                             ▼
                 经典引擎（纯 C++）                 SegDlProvider（接口）
                 图割 / 区域生长 / 分水岭            │
                 引导滤波 / 区域生长精修 / 分水岭修边   ▼
                 相似目标搜索（颜色+深度+形状）      inference/SegOnnxRunner
                                                  ONNXRuntime C++ API（CPU，4 个 ONNX 模型）
                                                  models/segmentation/seg_models.json
```

**分层原则**

- `common/ImageFrame.*`、`common/ImageSegmentation.*`：纯 C++、无 Qt/OpenCV/ORT 依赖；单测直接构造 `ImageFrame`，DL 通过抽象接口 `SegDlProvider` 注入。
- `io/ImageIO.*`：解码 RGB/灰度/深度（OpenCV `IMREAD_UNCHANGED`），自动配对与标定 sidecar；`io/SegmentationIO.*`：PNG/JSON 导出。
- `inference/SegOnnxRunner.*`：ONNX Runtime C++ 实现 `SegDlProvider`；未找到 ORT 时编译 `SegOnnxRunnerStub.cpp` 桩。
- `app/SegCanvasWidget.*`：只负责显示与手势，不持有业务状态；`app/SegmentationPanel.*`：右栏控件与访问器；`app/SegmentationPageController.*`：业务编排；`app/SegShots.*`：`--segshots` 实机巡检。
- `tools/synth/gen_seg_samples.py`：样例图像生成（numpy + 手写 PNG，不依赖 Pillow/OpenCV）；`tools/train/train_seg_models.py`：4 个 ONNX 模型训练/导出（PyTorch CPU）。

---

## 4. 图像读入与多通道约定

| 项目 | 规则 |
|---|---|
| RGB/灰度解码 | PNG/JPG/BMP/TIFF；1 通道 → 灰度（`sourceGray=true`，RGB 三通道复制；16bit 灰度按 min-max 归一化到 8bit 显示）；3/4 通道 → RGB（BGRA 丢弃 alpha）；16bit 彩色 `>>8`；32F 按 min-max 归一化；上限 16384×16384 / 6400 万像素 |
| 深度解码 | 单通道 8U / 16U / 32F（TIFF）；行列必须与 RGB 完全一致，不缩放；`raw<=0` 或非有限值视为无效（样本含 0 时 0 即无效）；全 0 → 报错 |
| 标定 | `<depth>.json`：`{"scale":0.02,"offset":200.0}` → `mm = raw*scale + offset`；`scale==0 && offset==0` 视为未标定；`ImageFrame::depthValue()` 已标定返回 mm，否则返回原始值 |
| 自动配对 | `readSegImage(rgb)` 查找：`<base>_depth.{png,tif,tiff}`、`<base>.depth.*`；若 `<base>` 以 `_rgb`/`_color` 结尾，同时尝试去掉后缀的 `<stem>_depth.*`（如 `parts_rgb.png → parts_depth.png`）；找到但尺寸不匹配时保留 RGB 并写日志告警，显式「深度+RGB」导入则直接报错 |
| 深度进入 DL 的归一化 | 训练域约定：背景≈0.5、物体在 0.5±0.32 偏移。推理端（`SegOnnxRunner::resizeDepth`）按**有效深度中位数=背景**中心化：`d = clamp(0.5 + 0.38 * (raw - median) / (max - min), 0, 1)`，无效像素=0。经典算法/相似度内部分别使用全图 min-max 归一化（对绝对尺度不敏感） |

---

## 5. 提示语义与交互细节

- **点提示**：`PromptSet.points` 存全分辨率像素坐标与正/负标志；提示点以点击像素颜色为参照在半径 `rPos = clamp(min(w,h)*0.01, 2, 8)`（工作分辨率）圆盘内只取近色像素（ΔE≤19）作为种子，避免点击在边缘时把背景半像素纳入前景模型。
- **负点**：优先于正点（与种子重叠时剔除前景种子）；负点半径 1.8 倍内区域不参与相似目标匹配（显式排除）。
- **区域提示**：新画一个区域会清空旧区域与旧点（视为一次新的目标指定）；已有区域时再点击正/负点为「区域 + 点」组合修正。矩形/圆/套索分别为 `Rect(x,y,w,h)`、`Circle(cx,cy,r)`、`Lasso(polygon[])`；最小有效尺寸：矩形边长 ≥4px、圆半径 ≥4px、套索 ≥3 顶点且非零面积。
- **自动执行**：`点/区域提示完成`、`切换主模型/辅助`、`修改参数（滑块释放/勾选，防抖 180ms）` 时若已有提示（或主模型为 SaliencyNet）自动重新分割；`执行分割` 按钮强制重算并给 toast 结果提示。
- **SaliencyNet 自动模式**：无提示时 `autoSegmented=true`，引擎选择概率和最大的连通域为主目标；有提示时按提示选择连通域（区域则取 ROI 内重叠最大）。
- **画布手势**：滚轮以光标为中心缩放（0.5×–16×，`fitScale * zoom`）；中键拖拽平移；双击左键复位；悬停显示像素坐标 / RGB / 深度读数；`Shift+左键` 负点。
- **清空语义**：`清除提示` 同时清空提示与结果；`清除结果` 只清结果保留提示（可再次执行）；`导入新图像` 重置提示、结果、缩放与通道视图。

---

## 6. 深度学习模型（4 个 ONNX，可切换）

### 6.1 模型清单（`models/segmentation/seg_models.json`）

| id | 结构 | 输入通道（160×160） | 参数量 | ONNX 大小 | 合成验证 IoU | 定位 |
|---|---|---|---|---|---|---|
| `prompt_unet` | PromptUNet：深度可分离 U-Net（编码 16→32→48→64，跳跃连接，base16） | 7 = R,G,B,Depth,Pos,Neg,Region | 34,641 | 144,990 B | 0.876 | 点提示锐利；小模型最低延迟（CPU 纯模型 ~25 ms） |
| `prompt_aspp` | PromptASPP：深度可分离编码 + 多尺度空洞卷积 ASPP（rate 1/2/4/8 + 全局池化）+ 轻量解码 | 7（同上） | 18,277 | 78,315 B | 0.840 | **默认主模型**：区域提示（矩形/圆/套索）与点提示都较稳 |
| `saliency_net` | SaliencyFPN：4 层深度可分离编码 + FPN 横向连接与自顶向下融合 | 4 = R,G,B,Depth | 44,801 | 184,034 B | 0.524（最大目标显著性） | 无提示自动分割 / 无提示初筛；精度有限，属「初筛」定位 |
| `boundary_refiner` | DeepRefine：轻量 U-Net（base16） | 5 = R,G,B,Coarse,Depth | 34,353 | 143,838 B | 0.935（粗掩膜→真值） | 辅助后处理：对任意主模型全分辨率掩膜做边界贴合 |

- 输入输出：`image [1,C,160,160] float32 → prob [1,1,160,160] float32`（sigmoid 已包含在图中）；输出按双线性缩放回工作分辨率。
- `prompt_unet`/`prompt_aspp` 的提示通道：正/负点为半径 2.6px（按 160 基准）圆盘；区域在 160 栅格上按全图坐标重新栅格化填充（矩形/圆/套索判定与引擎一致）。
- 预处理与训练对齐：RGB 等比拉伸到 160×160（与训练生成分辨率一致）、深度按 §4 中心化、无深度通道全 0。
- 推理运行时：`inference/SegOnnxRunner`（ORT C++ API，CPU EP，`SetIntraOpNumThreads(4)`，按模型 id 懒加载并缓存会话；线程互斥保护）。若构建时无 ORT 或模型文件缺失，`available()` 返回原因，界面在模型下拉中标记「（未就绪）」并禁用该项；已选 DL 模型不可用时 `segmentImage` 返回明确中文错误，不静默失败。
- CUDA：本次部署环境 Python 侧仅有 CPU PyTorch，模型推理默认 CPU EP；ORT CUDA/TensorRT EP 的 DLL 已随仓库部署（`out/bin/onnxruntime_providers_cuda.dll` 等），如需 GPU 可在 `SegOnnxRunner` 的 `SessionOptions` 追加 CUDA EP（接口未变）。

### 6.2 训练数据与训练脚本（`tools/train/train_seg_models.py`）

- 场景：160×160 程序化合成工业场景——拉丝/渐变/噪声背景 + 1–5 个物体（垫圈环、圆盘、矩形、六边形、椭圆、径向多边形；径向明暗 + 高光弧 + 倒角暗边）；35% 概率多个物体同色；50% 概率带深度通道（物体相对背景 ±0.32 偏移、噪声、无效斑），28% 概率灰度图。
- 提示：按点 / 区域 / 点+区域混合采样；区域类型 矩形（bbox 外扩 1–7px）/ 圆（bbox 对角 0.6 倍 + 2–8px）/ 套索（半径抖动径向多边形）；正点 1–2 个，45% 概率叠加 1–2 个负点。
- 目标：PromptUNet / PromptASPP 预测被提示目标物体；SaliencyNet 预测面积最大的物体；DeepRefine 学习「膨胀/腐蚀/模糊/平移扰动后的粗掩膜 → 真值」。
- 损失：`BCE + 0.5 × Dice`；AdamW（lr 2e-3 → cosine 1e-4，weight decay 1e-4），batch 16，`torch.set_num_threads(16)`；训练完成导出 ONNX（opset 13，legacy TorchScript exporter）并用 onnxruntime CPU 对 2 个样本做数值一致性校验（最大误差 ~2e-6）。
- 复现命令（依赖 torch / onnx / onnxruntime / numpy，可用 `out/dlpkgs` 或归档目录）：

```bash
export PYTHONPATH=<dlpkgs 目录>
python tools/synth/gen_seg_samples.py                    # 重新生成 samples/seg/*.png（numpy + 标准库）
python tools/train/train_seg_models.py --model prompt_unet --steps 900
python tools/train/train_seg_models.py --model prompt_aspp --steps 900
python tools/train/train_seg_models.py --model saliency_net --steps 600
python tools/train/train_seg_models.py --model boundary_refiner --steps 600
```

本次训练结果（CPU，约 0.21–0.30 s/step）：

| 模型 | 步数 | best val IoU | 导出字节 | ONNX Runtime 最大差值 |
|---|---|---|---|---|
| prompt_unet | 900 | 0.876 | 144,990 | 2.4e-6 |
| prompt_aspp | 900 | 0.840 | 78,315 | 2.1e-6 |
| saliency_net | 600 | 0.524 | 184,034 | 1.5e-6 |
| boundary_refiner | 600 | 0.935 | 143,838 | 5.5e-6 |

### 6.3 已知模型特性（实测）

- PromptASPP（默认）在样例上：点提示 6 个铜垫圈（主目标区域 4363px，其余 5 个相似目标相似度 0.98–0.99）；矩形螺栓（主 3671px + 相似螺栓 4019px）；圆形 PCB（9042px，单实例）；套索垫圈（4554px + 5 相似）；深度+RGB 近景橙块（主 + 2 近景相似，远景同色块被深度排除）。
- PromptUNet 点提示表现好（合成单测 IoU 0.955 纯模型 / 0.990 引导滤波 / 1.000 图割融合），但**区域提示（无点）偏保守**（垫圈圆提示约 2677px vs 4530px）；因此默认模型为 PromptASPP，PromptUNet 适合点选交互；该差异记入迭代记录，后续可通过区域样本加权微调。
- SaliencyNet 仅作无提示初筛（合成最大目标 IoU 0.925 的单目标场景；真实多目标样例上主目标略收缩 10–15%），建议叠加 `图割融合` 并按点击修正。

---

## 7. 传统方法（主算法 + 辅助后处理）

### 7.1 主算法（`SegMainModel`）

- **ClassicGraphCut（图割）**：工作分辨率（长边 ≤448，box 下采样）Lab 颜色 + 归一化深度特征；种子直方图（8³ 颜色 + 16 深度，3D 1-2-1 平滑 + 拉普拉斯平滑）得到一元项；对比度敏感平滑项 `λ·exp(-βc‖Δc‖² - wd·βd·Δd²)`（8 邻域，λ=1.2+2.6×edgeSensitivity）；Dinic 最大流；点提示迭代 1–2 轮（直方图由当前分割重估）。
  - 种子构建：点提示——正点局部颜色直方图 → 全图非种子像素中「前景似然最低的 60% 阈值以下全部像素（含并列像素）」作为背景直方图采样，硬约束仅保留 2px 边框带与负点（避免稀疏颜色箱被钉死为背景）；区域提示——区域外 2–6px 环带作为背景种子，区域内按背景异常度选最深 25% 像素作前景种子（无点时）。
- **ClassicRegionGrow（区域生长）**：`score = ln(pFg/pBg) + 2.2·exp(-ΔE²/(2·22²))`（颜色/深度似然比 + 种子均值颜色邻近奖励）；从前景种子出发，按 score 最优优先出队、四邻域扩张；`score < 0`、背景种子、区域外即停止。
- **ClassicWatershed（分水岭）**：梯度图（Lab 颜色距离/100 + 深度跳变，95 分位归一化）；前景标记 = 前景种子；背景标记 = 负点/区域外/2px 边框 + 8px 网格上 `score < -1.2` 的低似然点；Meyer 优先队列淹没（`cost = max(prev, g)`），标记前景盆地即主目标。

### 7.2 辅助/后处理（`SegAssist`，可叠加在任意主模型上）

| 辅助 | 行为 | 说明 |
|---|---|---|
| `无后处理` | 不做工作分辨率后处理，最近邻上采样到全分辨率 | 最快，用于对比原始模型输出 |
| `引导滤波细化`（经典默认） | 全分辨率灰度引导滤波（半径 `clamp(maxDim/160,3,8)`，ε=0.0025，积分图实现）阈值 0.5，并仅保留与粗掩膜重叠的连通域（面积 <25% 时回退最近邻） | 边缘贴合且保留孔洞 |
| `区域生长精修` | 粗掩膜内缩 2px 为核心，在「内缩 ∩ 外扩 2px」边界带内按前景/背景直方图似然比 >0 从核心向外区域生长 | 修补边缘缺口/毛刺 |
| `分水岭修边` | 若为 DL 主模型：`prob≥0.85` 为前景标记、`prob≤0.15` 为背景标记；否则腐蚀/膨胀 2px 为标记；在梯度图上重新淹没边界带 | 把边界吸附到颜色/深度梯度脊线 |
| `图割融合`（DL 默认） | 一元项 = 颜色/深度直方图（若有种子）+ `-6·log(p)` / `-6·log(1-p)`（DL 概率先验），平滑项同上，硬约束保留提示种子与区域外；与颜色模型联合优化边界 | DL 概率 + 传统图割混合；实测把 PromptUNet 点提示 0.955 → 1.000、PromptASPP 套索垫圈 4272 → 4554 |
| `DeepRefine 细化` | 对每个实例的全分辨率粗掩膜调用 `boundary_refiner` ONNX 网络（160×160 内部推理后双线性回全分辨率），阈值 0.5 取与粗掩膜重叠连通域；面积骤减 >75% 时保留原掩膜 | 模型不可用时自动退回引导滤波并写 `note` |

### 7.3 相似目标搜索（主目标 → 其它实例）

1. 以最终主目标掩膜（工作分辨率）统计颜色 512 维直方图 pHC 与深度 16 维直方图 pHD，全图其余像素为背景直方图；
2. 逐像素对数似然比 → `sigmoid(0.8·s)` 概率图，3×3 均值平滑，候选阈值 `0.30 + 0.30×similarityThreshold`；排除主目标膨胀 2px 区域；
3. 候选连通域面积过滤 `[max(12, minAreaRatio×主面积), maxAreaRatio×主面积]`；与任一负点半径内区域相交的候选丢弃；
4. 每个候选打分：
   - 颜色 BC 系数（Bhattacharyya `Σ√(p·q)`）；深度 BC（有深度时）；形状项 = 0.5×纵横比相似 + 0.5×紧致度（面积/bbox）相似；
   - 有深度：`score = (1-wd)(0.68·BCc + 0.32·shape) + wd(0.55·BCd + 0.27·BCc + 0.18·shape)`；
   - 无深度：`score = 0.70·BCc + 0.30·shape`；
   - `score ≥ similarityThreshold` 接受，按分数降序，总数 ≤ `maxInstances`（默认 12）；
5. 标签：主目标=1，相似=2..N；全分辨率时主目标优先写入 labelMap。

---

## 8. 导出格式（`out/exports/`）

| 文件 | 内容 |
|---|---|
| `seg_<ts>/mask_primary.png` | 8bit 灰度，主目标 255 / 其它 0（与图像同尺寸） |
| `seg_<ts>/mask_labels.png` | 8bit 灰度标签图：0 背景，1 主目标，2..N 相似目标 |
| `seg_<ts>/overlay.png` | RGB：背景=原图；实例像素 = `原图×0.42 + 实例色×0.58`（调色板与 UI 一致：蓝/琥珀/绿/红/紫/青/橙/品红/黄绿/钢蓝/卡其/薄荷） |
| `seg_<ts>/result.json` | `schema=pcdv.seg.result/1`；`engine`（`dl:prompt_aspp` / `classic:classic_watershed`…）、`assist`、`dl_used`、`auto_segmented`、`used_depth`、`elapsed_ms`、`source_kind`、`note`、`image{width,height}`、`prompts{positive_points,negative_points,region}`、`options{model,assist,find_similar,similarity_threshold,depth_weight,min_area_ratio}`、`instances[{label,primary,similarity,area,area_ratio,bbox_xywh,centroid,mean_rgb,has_depth,mean_depth}]`、`instance_count`、`similar_count`、`files` |
| 单文件导出 | `seg_mask_<ts>.png`（+ 多实例时 `seg_labels_<ts>.png`）、`seg_overlay_<ts>.png`；同名已存在时追加 `_2`、`_3` 序号，不覆盖 |

颜色调色板单一来源：`pcdv::seg::instanceColor(label, rgb)`（UI 叠加/徽标、面板色块、导出 overlay 共用）。

---

## 9. UI/UX 设计

- **Ribbon「智能分割」页签（第 6 个，快捷键 `6`）**：5 个 Panel（≤6）：`图像输入`（导入图像 / 深度+RGB / 示例图像）· `提示工具`（点提示 / 矩形 / 圆形 / 套索 / 清除提示，互斥可勾选）· `模型与执行`（`segModelCombo` + `执行分割` 唯一 accent 主按钮）· `传统辅助`（`segAssistCombo` + `相似物体` 开关）· `结果导出`（导出结果包 / 导出掩膜 / 导出叠加图 / 显示叠加 / 清除结果）。图标沿用 Lucide（新增 `lasso.svg` 属同一套）。
- **画布覆盖层**：`SegCanvasWidget` 作为 `m_views` 子控件仅在页签 6 可见，随视口 resize/move 同步几何并 `raise()`；空态为 660×330 引导卡（标题 + 三步流程 + 支持格式/样例 + 手势提示）；有图时 HUD 左上两行（文件名·尺寸·类型·位深·缩放 / 提示计数·实例数·耗时·引擎+辅助），底部 34px 工具提示条右侧显示悬停像素 RGB 与深度；不透明自绘避免闪烁。
- **叠加层颜色纪律**：普通实例 alpha 108（主）/86（相似），选中实例 175，存在选中时其它实例降为 85/58（压暗），隐藏实例不绘制；点提示正点绿色 `+`、负点红色 `−`（半径 8px 白描边），区域提示虚线 accent 描边 + 淡填充，拖拽中实时预览多边形/矩形/圆（含半径线）。
- **右栏复用**：`SegmentationPanel` 为 `m_rightStack` 第 3 页（页签 6 时显示），Dock 标题切换为「智能分割」；Panel 全部标签 `wordWrap` + `QSizePolicy::Ignored` + `minimumWidth=0`，滑块/下拉不撑宽 320px 停靠栏；窗口在 `--uitest` 中保持 1600×960 逻辑像素不被顶宽。
- **反馈分级**：状态栏 `statusMessage` 持续显示最近动作；toast 只用于关键事件（导入成功/失败、导出成功、分割失败、清除结果、显式「执行分割」完成），避免自动重算连点造成 toast 堆叠遮挡画面。
- **窗口上下文条**：页签 6 显示 `智能分割 · <文件名> · <类型> · <N 实例/尚无结果>`。
- **无头自检（`--uitest` 新增 8 项）**：页签结构/模型下拉/画布对齐、工具互斥、RGB 点提示自动分割+相似目标（6 实例）、实例选中/显隐/详情、清除提示、深度+RGB 深度加权/通道切换/导出文件与掩膜像素数、传统模型切换（分水岭+分水岭修边）与页签还原。

---

## 10. 测试与验收证据

| 关卡 | 结果 |
|---|---|
| `pcdv_tests.exe` | **87 / 87 PASS**（新增 14 项：`ImageSegmentation.*` 7、`SegImageIO` 1、`SegDlModels.*` 3、`SegClassicModels` 1、`SegSampleSmoke` 1、`SegmentationExport` 1） |
| `pcdv.exe --uitest` | **43 PASS / 0 FAIL**（空场景，35 + 8 项智能分割）；`--uitest --open=samples/cube_rgb.asc` → **44 PASS / 0 FAIL** |
| `pcdv.exe --segshots=<dir>` | **14 / 14** 张（2400×1440）实机交互链路（点/矩形/圆/套索/灰度/深度+RGB/深度伪彩/PromptASPP→PromptUNet→SaliencyNet 切换/导出/缩放） |
| Python 自检 | MCP 48 / Agent 73 / AI 74 / AI-MCP 25 全部 PASS（回归） |

关键实测（CPU，`segshots` 日志，2400×1440 截图对应）：

| 场景 | 模型 + 辅助 | 实例数 | 耗时 | 备注 |
|---|---|---|---|---|
| panel_rgb 点垫圈 (170,131) | PromptASPP + 图割融合 | 6（主+5 相似） | 146 ms | 六角螺栓/PCB 未误匹配 |
| panel_rgb 矩形左螺栓 | PromptASPP + 图割融合 | 2（主+相似螺栓） | 98 ms | 主 70×78@3671px |
| panel_rgb 圆形 PCB | PromptASPP + 图割融合 | 1 | 87 ms | 142×80@9042px |
| panel_rgb 套索垫圈 | PromptASPP + 图割融合 | 6（主+5 相似） | 139 ms | 主 83×82@4554px |
| panel_gray 点圆盘 | PromptASPP + 图割融合 | 4（主+3 相似） | 110 ms | 灰度通道 |
| parts_rgb 点近景橙块 | PromptASPP + 图割融合 | 3（主+2 近景） | 118 ms | `usedDepth=1`，远景同色块被排除 |
| parts_rgb 点橙块 | PromptUNet + 区域生长精修 | 3 | 73 ms | 切换模型/辅助自动重算 |
| parts_rgb 无提示 | SaliencyNet + 图割融合 | 3 | 139 ms | 自动分割主目标 + 相似目标 |
| 合成单测（圆盘/圆环） | 图割 / 区域生长 / 分水岭 | — | 15–58 ms | IoU 1.000（圆环内孔保留） |
| 960×640 合成大图点提示 | 图割 | 6 | ~220 ms | 交互级 |

---

## 11. 十轮「开发 — 审计 — 修改」迭代记录

| 轮 | 开发内容 | 审计发现的问题 | 修复与验证 |
|---|---|---|---|
| 1 | `ImageFrame`/`ImageIO`（RGB/灰度/深度+RGB、自动配对、标定 sidecar）+ 样例生成脚本 | `cv::Mat::width()` 误用；深度自动配对只认 `<base>_depth` 不认 `parts_rgb.png → parts_depth.png`；测试对无效深度斑数量预期错误 | 改用 `cols/rows`；配对增加剥离 `_rgb/_color` 候选项；修正断言；`SegImageIO` PASS |
| 2 | 经典图割引擎（直方图一元项 + 对比度敏感平滑 + Dinic + 引导滤波细化）+ 首批单测 | 圆环内孔被吞（IoU 0.763）：背景直方图只取最低 20% 像素且上限 2 万，蓝色内孔与背景同分被随机截断，未被采样 → 无数据偏好被平滑项并入前景 | 背景直方图采样改为「最低 60% 阈值以下全部像素（含并列）」并去掉硬约束泛化；圆环 IoU 1.000（内孔保留） |
| 3 | 矩形/圆/套索区域提示、负点、点+区域组合、异常度前景种子 | 发现本机 MSVC 中文界面 `/showIncludes` 导致 Unity 编译的 `ImageSegmentation.cpp` 改动不被增量构建感知（调试输出不生效，误以为修复无效） | 为新文件设置 `SKIP_UNITY_BUILD_INCLUSION`，引擎改动后走 `--clean`；区域/负点/圆环测试全 PASS（IoU 1.000） |
| 4 | 相似目标搜索（颜色/深度 BC + 形状评分）、深度加权、负点排除相似、深度分离单测 | 负点所在相似目标仍会被匹配；`depthWeight=0` 时远景同色块行为需可验证 | 负点半径 1.8×内区域阻断候选；深度单测：0.65 权重 3 实例、0 权重 4 实例 |
| 5 | 4 个自研 DL 模型训练 + `SegOnnxRunner`（ORT C++）+ 引擎接入 DL 主模型 / 传统辅助 | ① PromptASPP 融合层通道写错（5b vs 6b）导致训练失败；② torch 2.16 默认 dynamo 导出缺 onnxscript → legacy exporter；③ ORT `Session` 路径需宽字符；④ **深度通道 min-max 归一化分布外**：近景物体把背景推到 0.9+，模型整图误判为前景（面积 74k）；⑤ 无 LibTorch DLL（磁盘满被归档）导致 exe 启动 0xc0000135/退出 127 | 修复通道 `b*6` 重训；`dynamo=False` + 校验按 batch1；`fs::path::c_str()`；深度通道改为**中位数中心化 0.5+0.38·Δ/span**（3 实例、均值深度 303–313mm）；根 CMake 增加 `option(PCDV_DISABLE_LIBTORCH)` 并用缺失桩重编（ORT 主链路不受影响） |
| 6 | `SegCanvasWidget`、`SegmentationPanel`、`SegmentationPageController`、Ribbon 页签、导出 IO、`--segshots` | ① 模型下拉文字截断、辅助下拉截断；② 面板导入时 `onSliderChanged` 触发防抖 → 180ms 后无谓重算重置选中；③ 每次自动分割都弹 toast，3 条堆叠遮挡画布与 HUD；④ 实例表 3 行显示不全；⑤ 巡检脚本样例游标错位（第二次仍载入 RGB）；⑥ 叠加层 alpha 132 过强掩盖原图颜色 | 缩短下拉项并在 tooltip 保留完整描述；`setImageInfo` 期间置 `m_updating` 压掉防抖；新增独立 `toastMessage` 仅关键事件；表高 `34+row*28+8`；巡检初始用 `loadSampleImage()` 推进游标；alpha 降为 108/86（选中 175） |
| 7 | `--uitest` 新增 8 项分割断言（结构/工具/点提示/选中显隐/清除/深度/导出/传统切换） | 程序化选中实例行不触发选中（`setCurrentItem` 未选中；选中态被 180ms 防抖重算重置），细节未刷新 | 新增 `SegmentationPanel::selectRow()` 统一选中与详情刷新，`setSelectedLabel` 同步更新详情；定位并修复防抖根因后，选中联动 PASS；uitest 43/44 PASS |
| 8 | 巡检截图视觉审计（`segshots iter1→iter3`） | ① PromptUNet 在区域提示下欠分割（垫圈圆提示 2677px、螺栓矩形 1796px）；② 点提示默认图割在套索/矩形上表现稳定；③ 缩放巡检锚点在画布中心落在空白处；④ SaliencyNet 默认引导滤波主目标偏小（5260px） | 默认主模型改为 **PromptASPP**（区域/点都稳）；巡检第 11 步改为 PromptUNet 点提示 + 区域生长精修展示切换；缩放锚点改为主目标质心；SaliencyNet 巡检改图割融合（5896px）；iter3 全部 14 张复核通过 |
| 9 | 鲁棒性/回归 + 依赖环境收敛（LibTorch 可选、压缩 external 释放磁盘、清理诊断代码） | 诊断测试 `SegDiag` 无断言；实例表选中与防抖 bug 复发风险；E 盘满导致 pcdv.exe 截断（2.5MB）无法启动 | 移除诊断测试、保留 `SegSampleSmoke` 6 个场景硬断言 + 新增 `SegmentationExport` 导出断言；实例表选择改为 `selectRow`；`touch` 触发重链后 exe 2.66MB 正常启动；全量 87 gtest + 43/44 uitest + MCP/Agent/AI/AI-MCP 全绿 |
| 10 | 文档（本文件、README、UIUX §9.5、样例 README）、截图归档 `docs/assets/segmentation/`、最终全量回归与提交 | 文档中缺少模型局限与可复现训练/测试命令；截图未入库 | 补齐 §12 限制、§6.2 训练复现、§10 证据；归档 8 张巡检截图；最终门禁复跑与提交 |

---

## 12. 已知限制与后续方向

- **PromptUNet 区域提示弱于 PromptASPP**：训练数据中点/区域混合但区域无点样本偏少；后续可在 `train_seg_models.py` 提高区域样本比例或对区域样本加权，再导出覆盖 `models/segmentation/prompt_unet.onnx`。
- **SaliencyNet 精度有限**（val IoU 0.524，真实多目标样例主目标边缘略收缩）：定位为无提示初筛，默认配合 `图割融合` 使用；可换更大 FPN 或更多训练步数。
- **边界误差**：全分辨率引导滤波/细化后与真值仍有约 1–2px 边缘差（合成单测 IoU 0.955–1.000；实拍样例略有 1–3px 毛边）；`DeepRefine` 可改善但增加一次前向。
- **推理设备**：`SegOnnxRunner` 当前固定 CPU EP（4 线程）；首次加载会话 ~数十毫秒；未在 C++ 侧追加 CUDA EP（DLL 已就绪，可在 `SessionOptions` 增加 `AppendExecutionProvider_CUDA`）。
- **输入格式**：不支持单独 4 通道（RGB+深度同文件）格式、16bit 彩色、EXR；深度与 RGB 必须同分辨率（不自动缩放/配准）；不支持视频/多帧/文本提示。
- **相似目标**主要基于颜色/深度/形状统计（旋转、尺度差异较小时更稳）；极端遮挡、强反光或同色不同纹理场景可能漏检/误检，可调阈值或用负点排除。
- **构建环境注意**：本机 E 盘长期接近满载，为完成构建把 `out/release-build` 软链到 D 盘、`external/libtorch` 与 `out/bin` 大 DLL 做了 NTFS 压缩，并用 `-DPCDV_DISABLE_LIBTORCH=ON` 构建（LibTorch 兜底后端编译为桩，ORT/Open3D 路径正常）；恢复磁盘空间后可去掉该选项重配即恢复 LibTorch 后端。`common` 为 Unity 构建且 MSVC 为中文界面：改动 `common/ImageSegmentation.*` 后请使用 `sh scripts/build.sh --clean`（已为分割引擎两个新文件设置跳过 Unity，仍建议改头文件后 clean）。
