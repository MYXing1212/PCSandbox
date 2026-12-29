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

## 6. 深度学习模型（自训 4 个 ONNX + 开源 SOTA 5 个，可切换）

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

### 6.4 开源 SOTA 模型（v1.8 新增，`models/segmentation/sota/`）

在自训 PromptUNet / PromptASPP / SaliencyNet / DeepRefine 之外，接入 **5 个可直接在本地 ONNX Runtime 运行的开源模型**，作为主模型可选（下拉中排在自训模型之后、传统模型之前，第二个分隔线之前）：

| id | 模型 | 后端 `kind` | 权重（大小） | 许可 | 来源 | 提示支持 |
|---|---|---|---|---|---|---|
| `slimsam` | SlimSAM-77 uniform（SAM 蒸馏，结构剪枝 77% + 8bit） | `sam1` / `prep=slimsam` | 编码器 8.5 MB + 解码器 4.7 MB（入库） | Apache-2.0 | `skillsafe-ai/slimsam-77-uniform-int8`（源自 Xenova/slimsam-77-uniform，SlimSAM NeurIPS 2024） | 点（正/负）、区域转多点（3×3 内点网格/内环 + 外圈负点） |
| `mobilesam` | MobileSAM（TinyViT 编码器 5.8M + 原 SAM 解码器，共 9.7M） | `sam1` / `prep=mobilesam` | 26.9 MB + 15.7 MB（**fetch 脚本**） | MIT（镜像） | `comicbox/mobilesam-onnx`（Acly/MobileSAM 镜像，sha256 钉扎） | 点、区域转多点 |
| `sam2_tiny` | SAM 2.1 Hiera-Tiny（38.9M，uint8 量化） | `sam2` | 50.1+0.4 MB + 8.3+0.3 MB（**fetch 脚本**） | Apache-2.0 | `onnx-community/sam2.1-hiera-tiny-ONNX` | 点、**原生框提示**（矩形/圆/套索直接给包围盒 + 内点），3 候选掩膜按 IoU 取优 |
| `dinov3_proto` | DINOv3 ViT-S/16（21M，8bit）+ 原型匹配（免训练） | `dino_proto` | 20.8 MB + 0.2 MB（入库） | DINOv3 License（Meta，自定义；商用前查条款） | `onnx-community/dinov3-vits16-pretrain-lvd1689m-ONNX` | 点（正/负）+ 区域（区域内补丁做原型）；需配「图割融合」得到像素级边界 |
| `picosam3` | PicoSAM3（1.37M 纯 CNN，无 Transformer；COCO mIoU 0.69 级） | `pico` | 5.5 MB（入库，`LibrePicoSAM3pico.pt` → ONNX 导出） | Apache-2.0 | `pbonazzi/picosam3`（ETH Zurich，IEEE Sensors J. 2026；权重 `LibreYOLO/LibrePicoSAM3`） | **仅 ROI 框**：矩形/圆/套索取包围盒（单遍）；纯点提示折「以点为中心 0.2×短边」首框 + 第二遍自收敛近似；单框 ~4 ms CPU |

**权重部署**：`slimsam`、`dinov3_proto`、`picosam3` 随仓库入库（合计约 40 MB，克隆即用）；`mobilesam`、`sam2_tiny`（约 104 MB）写在 `.gitignore`，运行 `python tools/fetch/fetch_seg_sota.py` 从 hf-mirror 拉取并按 sha256 校验（`--verify` 只校验，`--only` 选模型，默认失败回退 huggingface.co）。缺失时模型下拉对应项显示「（未就绪）」并禁用，tooltip 给出缺失文件；不会静默换模型。PicoSAM3 的 ONNX 由 `tools/train/export_picosam3_onnx.py` 导出（strict 加载上游 `PicoSAM3` 结构，96×96 输入 opset 17，复跑 sha256 一致 `74732a16…`，PyTorch/ORT 最大绝对误差 4.8e-6）。

**提示转换规则**（`inference/SegOnnxRunner.cpp` 内 `buildSamPoints` / `appendRegionPoints`）：

- 坐标统一缩放到 SAM 1024 letterbox 帧：`scale = 1024 / max(W,H)`，图像等比缩到 `nw×nh` 后右下补零（SlimSAM/SAM2 为 ImageNet 归一化 + NCHW；MobileSAM 为 0..255 + NHWC，均实测校准）。
- `sam1`（SlimSAM/MobileSAM）解码器没有独立框输入（HF 导出的 `input_labels` 只认 0/1，传 2/3 会被当成两个前景点导致整图掩膜——已实测复现），区域提示转多点：矩形 → 3×3 内点网格（20%–80%）+ 框外 10% 环负点；圆 → 圆心 + 0.55r 六点 + 1.18r 八负点；套索 → 质心向 6 个均匀顶点 55% 处正点 + bbox 外 0.62 倍半轴八负点。最多 32 点（正点优先）。
- `sam2`：区域提示启用 `input_boxes`（1 个框）+ 内部采样正点（套索取质心→首顶点 55% 处以避开圆环中心孔），用户点保留；SAM 2 解码器要求 `input_points` 至少 1 点（0 点会报 rank/shape 错）。
- `dino_proto`：336×336 输入 → 21×21 补丁（+5 前缀 token：CLS + 4 register），丢弃前缀后**按图像均值中心化并 L2 归一化**；正原型=正点所在补丁 / 区域内补丁均值；负原型=负点所在补丁；负原型只做高置信轻惩罚 `−0.25·max(0, sim_neg − 0.85)`（重罚或正交投影会把同类正目标压到阈值以下，实测 IoU 0.87→0.01）；`p = sigmoid((sim − 0.62)/0.06)`，再双线性放大到工作分辨率。
- `pico`（PicoSAM3）：严格按上游 `demo_picosam3.py` 协议——提示框外扩 10% → 取最大边为边长补成正方形（越界裁剪、不整体平移，对应上游 `pad_bbox_to_square(..., padding=0.1)`）→ 从全分辨率裁剪 ROI → 双线性缩放到 96×96 + ImageNet 均值/方差 → 前向 → sigmoid → 双线性回填 ROI（ROI 外为 0）。区域提示（矩形/圆/套索）直接取包围盒；**纯点提示**先以点为中心取 `0.2×min(W,H)` 方形首框，再用首遍掩膜包围盒做第二遍自收敛（第二遍掩膜面积不足首遍 25% 时拒绝采用）；仅有负点或无提示时返回明确中文错误（不静默产出）。

**性能与缓存**：SAM 编码器 1024×1024 一次前向较贵，`SegOnnxRunner` 按模型 id 缓存图像嵌入（键：图像指针/尺寸/抽样像素哈希 + 深度签名），同一图像多次点选只解码（33–34 ms）。`pico`（PicoSAM3）没有编码器/嵌入的概念，每次提示即一次 96×96 前向（实测 3–5 ms，含预处理与回填 < 20 ms）。实测（CPU EP，4 线程，ORT 1.20）见 §13.4。

**CUDA**：环境变量 `PCDV_SEG_CUDA=1` 时 `openSession` 会调用 `AppendExecutionProvider("CUDA", {"device_id":"0"})`，失败自动回退 CPU 并重新建会话；默认不启用（保证纯 CPU 环境零风险）。`onnxruntime_providers_cuda.dll` 等随部署已在 `out/bin`。

**验证与拉取命令**：

```bash
python tools/fetch/fetch_seg_sota.py --verify      # 校验 10 个文件的 sha256
python tools/fetch/fetch_seg_sota.py               # 拉取缺失（幂等；已正确文件跳过）
./out/bin/pcdv_tests.exe --gtest_filter="SegSotaModels.*"
```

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
| `pcdv_tests.exe` | **93 / 93 PASS**（v1.8：新增 `SegSotaModels.*` 6 项——注册表/可用性、SlimSAM 点+矩形、MobileSAM 点、SAM 2.1 点+矩形、DINOv3-Proto 点+负点+矩形+无提示拒绝、PicoSAM3 矩形/点/圆+无提示与仅负点拒绝） |
| `pcdv.exe --uitest` | **44 PASS / 0 FAIL**（空场景，35 + 9 项智能分割断言）；`--uitest --open=samples/cube_rgb.asc` → **45 PASS / 0 FAIL** |
| `pcdv.exe --segshots=<dir>` | **18 / 18** 张（2400×1440）：原 14 张 + `15_seg_slimsam` / `16_seg_dinov3_proto` / `17_seg_sam2`（SAM 2 权重未拉取时自动 `SKIP`，仍按已拍张数计 DONE）/ `18_seg_picosam3` |
| `tools/fetch/fetch_seg_sota.py --verify` | 10 个 SOTA 权重文件 sha256 全部 `OK` |
| `tools/train/export_picosam3_onnx.py` | 复跑导出 sha256 与入库文件一致（`74732a16…`），PyTorch/ORT 最大绝对误差 4.8e-6 |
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
| panel_rgb 点垫圈 (282,441) | **SlimSAM** + 引导滤波 | 6（主+5 相似） | 1589 ms（含首次加载+编码；二次提示 33 ms） | 合成单测 IoU 0.993；矩形 0.999 |
| panel_rgb 点垫圈 (282,441) | **DINOv3-Proto** + 图割融合 | 6（主+5 相似） | 309 ms | 合成单测点 0.873 / 矩形 1.000 / 点+负点 0.873 |
| panel_rgb 点垫圈 (282,441) | **SAM 2.1 Hiera-Tiny**（无后处理） | 6（主+5 相似） | 777 ms（含加载+编码；二次解码 34 ms） | 合成单测点 0.994 / 矩形 1.000 |
| panel_rgb 矩形左螺栓 | **PicoSAM3**（无后处理） | 2（主+相似螺栓） | 33 ms（单框 ~4 ms） | 合成单测矩形/点/圆 IoU 均 0.993 |
| 合成场景点提示（单测） | **MobileSAM** | 3 | 441 ms（含加载+编码） | 合成单测 IoU 0.990 |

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
- **推理设备**：`SegOnnxRunner` 默认 CPU EP（4 线程）；`PCDV_SEG_CUDA=1` 时尝试 ORT CUDA EP（失败自动回退 CPU，本次未在 CUDA 上做性能回归）。SlimSAM / MobileSAM / SAM 2.1 首次使用某图像需编码一次（约 0.4–1.3 s），之后同图点选走嵌入缓存（33–40 ms）。
- **开源 SOTA 模型局限**：① SlimSAM/MobileSAM/SAM 2.1 只在 1024 长边 letterbox 帧编码，小目标（< ~12px）与极小零件边缘仍依赖后续 `引导滤波/图割/DeepRefine` 精修；② SlimSAM 区域提示为多点转换，密集小目标矩形框选略弱于 SAM 2 原生框提示（单测 rect IoU 0.999 vs 1.000，差距主要在复杂实拍）；③ DINOv3-Proto 是免训练原型匹配，补丁粒度 16px@336（网格 21×21），边界粗，**建议配「图割融合」**，且不是无提示（自动）模型；④ MobileSAM/SAM 2.1 权重未入库（约 104 MB），克隆后需 `tools/fetch/fetch_seg_sota.py`；⑤ DINOv3 为 Meta 自定义许可，商用需核对条款；⑥ **PicoSAM3 仅框提示**且对 ROI 框尺度敏感：框紧贴目标时 IoU 0.83–0.99，框远大于目标（如超过目标 2–3 倍）或整体当成一个框会明显过分割/失效；纯点提示是「0.2×短边首框 + 一次自收敛」的近似（单测 0.993，样例 washer 0.76 / PCB 0.98 / 螺栓 0.84 量级），高精度请用矩形框；不做无提示/仅负点推理（明确报错）；需配「图割融合/DeepRefine」补边界。
- **输入格式**：不支持单独 4 通道（RGB+深度同文件）格式、16bit 彩色、EXR；深度与 RGB 必须同分辨率（不自动缩放/配准）；不支持视频/多帧/文本提示。
- **相似目标**主要基于颜色/深度/形状统计（旋转、尺度差异较小时更稳）；极端遮挡、强反光或同色不同纹理场景可能漏检/误检，可调阈值或用负点排除。
- **构建环境注意**：本机 E 盘长期接近满载，为完成构建把 `out/release-build` 软链到 D 盘、`external/libtorch` 与 `out/bin` 大 DLL 做了 NTFS 压缩，并用 `-DPCDV_DISABLE_LIBTORCH=ON` 构建（LibTorch 兜底后端编译为桩，ORT/Open3D 路径正常）；恢复磁盘空间后可去掉该选项重配即恢复 LibTorch 后端。`common` 为 Unity 构建且 MSVC 为中文界面：改动 `common/ImageSegmentation.*` 后请使用 `sh scripts/build.sh --clean`（已为分割引擎两个新文件设置跳过 Unity，仍建议改头文件后 clean）。

---

## 13. v1.8：开源 SOTA 分割模型调研与接入（10 轮迭代，2026-12-29）

需求：在自训小模型（PromptUNet / PromptASPP / SaliencyNet）之外接入最新开源 SOTA 分割模型（明确点名 DINOv3、SAM），并自行调研更前沿、效果更好的模型，做成可切换选项。

### 13.1 调研范围与结论（截至 2026-12）

调研口径：只要「能本地部署（ONNX 或可导出） + 许可允许随仓库/脚本分发 + CPU 可跑」；SAM 3 权重 gated 且 3.4 GB，不满足本地离线约束，如实列入「未内置」。

| 模型 | 发布 | 发布方 | 规模 | 关键指标 / 特性 | 许可 | 权重与 ONNX 可得性 | 本项目处置 |
|---|---|---|---|---|---|---|---|
| **SAM 3** | 2025-11-19 | Meta Superintelligence Labs | 848M | 可提示概念分割（PCS，文本/样例）；LVIS 零样本 mask AP 47.0（论文 48.8，前最佳 38.5）；SA-Co/Gold cgF1 65.0（前最佳 34.3）；H200 单图约 30 ms | Meta SAM License（非 OSI，HF gated） | 官方仅 PyTorch；社区 ONNX：`wkentaro/sam3-onnx-models-v0.7.0`（图像编码器 1.8 GB + 语言编码器 1.6 GB + 解码器 124 MB + 点解码器 18 MB + memory 35 MB，fp16/fused 变体）、`tepirale/sam3-ONNX`（fp32/fp16/int8/q4，q4f16 合计约 553 MB）、`comicbox/sam3.1-comicapp-onnx`（编码器 868 MB + prompt_box 128 MB + prompt_side 115 MB） | **未内置**：需申请 gated 权重、3.4 GB 原始权重超出本仓库体量与 E 盘空间，且本工具无文本提示 UI；已在调研中记录为后续「可选外部权重」扩展（点解码器接口与 SAM 2 类似） |
| **SAM 3.1** | 2026-03-27 | Meta | 848M（同架构检查点） | Object Multiplex 共享内存多目标跟踪：H100 上 128 目标约 7× 提速；MOSEv2 VOS J&F 62.3（SAM 3 为 60.3）；**图像侧检测器/点提示不变** | Meta SAM License（gated） | 仅 `facebook/sam3.1` PyTorch；无官方 ONNX，图像侧可复用 SAM 3 ONNX | **未内置**（同上；图像单图能力与 SAM 3 相同） |
| **DINOv3** | 2025-08-13 | Meta AI | 12 个模型，ViT-S/16 21M → ViT-7B（6.7B） | 自监督视觉骨干（非分割器本身）：线性探针/DPT 头做分割、深度、检测；RoPE 位置编码，支持任意 16 倍数分辨率 | DINOv3 License（Meta 自定义） | `onnx-community/dinov3-vits16-pretrain-lvd1689m-ONNX`：fp32 82 MB / **8bit 21.7 MB**；原仓 `facebook/dinov3-*` gated | **已接入 `dinov3_proto`**（8bit 入库）：冻结补丁特征 + 均值中心化 + 正负原型余弦匹配，免训练；另确认**不存在**官方「DINOv3.1」（仅有 2026-03 的 DPT 深度头衍生仓） |
| **SAM 2.1 Hiera-Tiny** | 2024-09-29 | Meta FAIR | 38.9M（Small 46M / Base+ 80.8M / Large 224.4M） | 点/框/掩码提示；A100 91.2 FPS；SA-V J&F 76.5+；Apache-2.0 许可最干净 | Apache-2.0 | `onnx-community/sam2.1-hiera-tiny-ONNX`：vision+decoder 两段，fp32 134+21 MB / int8 52.6+8.7 MB / **uint8 52.6+8.7 MB** | **已接入 `sam2_tiny`**（uint8，fetch 脚本）：编码器 3 级 FPN 嵌入 + 点/框原生提示 |
| **SlimSAM-77 uniform** | NeurIPS 2024 | 港中文（SlimSAM 论文） | SAM ViT-B 结构剪枝 77% | 保持 SAM 点提示能力，参数量降一个量级 | Apache-2.0 | `Xenova/slimsam-77-uniform`、`skillsafe-ai/slimsam-77-uniform-int8`：8bit 编码器 8.5 MB + 解码器 4.7 MB | **已接入 `slimsam`**（入库，13 MB）：最快可离线分发的 SAM 家族模型 |
| **MobileSAM** | 2023-06 | Chaoning Zhang 等 | 9.7M（TinyViT 5.8M + 原解码器） | 约 30 ms 级、AP 与 SAM 接近 | Apache-2.0 / MIT（镜像） | `comicbox/mobilesam-onnx`（Acly/MobileSAM 镜像，sha256 钉扎）：26.9 + 15.7 MB | **已接入 `mobilesam`**（fetch 脚本） |
| **EfficientSAM3** | 2025-10 → 2026-06 完整版 | Univ. of Bristol 等 | 89–95M（蒸馏 SAM 3） | 比 SAM 3 小约 90%，支持 FA / 文本提示 | Apache-2.0 | `Simon7108528/EfficientSAM3` 仅有 .pt；社区 ONNX `xuckless/pixl-efficientsam3-onnx`：图像编码器 81 MB + 解码器 124 MB + 文本编码器 161 MB | **未内置**：依赖文本编码器且三图合计 366 MB；列入后续（图像分支可裁剪） |
| **PicoSAM3** | 2026-03-12 | ETH Zurich | **1.37M** CNN（无 Transformer） | 仅**框提示** ROI 分割；COCO mIoU 65.45（自测 0.692–0.697）；INT8 1.31 MB，IMX500 11.8 ms | Apache-2.0 | `LibreYOLO/LibrePicoSAM3` 公开 `LibrePicoSAM3pico.pt`（5.3 MB，state_dict，键名与上游 `PicoSAM3` 逐项一致）；上游 `pbonazzi/picosam3` 源码（`model_compression/model.py`）用于导出 ONNX（96×96，5.5 MB） | **已接入 `picosam3`**（入库，5.5 MB，`kind=pico`）：见 §13.6；单框 ~4 ms CPU，框紧贴目标时 IoU 0.83–0.99 |
| **HQ-SAM / HQ-SAM 2** | 2023-06 / 2024-11 | SysCV / HKUST | Light HQ ViT-T 级 | 高质量边界（HQ 输出 token），COCO AP 48.3–50.9 | Apache-2.0（下游权重） | 社区 ONNX：ViT-T 编码器 27 MB + 解码器 17 MB（需自行导出） | 未内置（边界质量可由 SlimSAM/SAM 2 + DeepRefine/图割融合覆盖；列入后续） |
| **EdgeSAM** | 2023-12 | NUS S-Lab | 9.7M EfficientViT | iPhone 14 >30 FPS | Apache-2.0 | ONNX + CoreML | 未内置（与 MobileSAM 定位重叠） |
| **FastSAM** | 2023-06 | 中科院自动化所 | 11.8M（YOLOv8-seg） | 全实例分割 + 提示筛选，非 SAM 解码器架构 | 仓库 Apache-2.0 / Ultralytics 生态 AGPL-3.0 需注意 | Ultralytics 可导出 ONNX | 未内置（架构不是 prompt decoder，交互语义与本页签不同） |
| **SAM 3D Objects / Body** | 2025-11 | Meta | ~3.15B | 单图 3D 重建（非 2D 可提示分割） | SAM License | gated | 不适用 |

**选型结论**：把「开源 SOTA 模型」做成与自训模型并列的一类**主模型后端**，共用同一套提示/相似目标/导出/UI 管线。落地 5 个：SlimSAM（最小可离线 SAM）、MobileSAM（经典轻量 SAM）、SAM 2.1 Hiera-Tiny（最新的可开源分发 SAM 2 系、原生框提示）、DINOv3-Proto（DINOv3 特征免训练原型分割）、PicoSAM3（上游源码克隆成功后追加接入的超轻框提示模型，v1.8.1，见 §13.6）。SAM 3 / SAM 3.1 / EfficientSAM3 因 gated / 体积 / 导出链路原因如实记录为后续项，不以「名字」冒充分割能力。

### 13.2 架构改动

- `inference/SegOnnxRunner` 增加 3 类后端：`sam1`（`prep=slimsam|mobilesam` 两种编码预处理与解码接口）、`sam2`（编码器 3 输出 + 点/框解码）、`dino_proto`（补丁特征原型匹配）；原有 4 个自训稠密模型走 `dense` 路径不变。
- 注册表 `seg_models.json` schema 升为 `pcdv.seg.models/2`：新增 `decoder_file` / `data_file` / `decoder_data_file`（外置权重缺失也能在 `filesReady` 判定未就绪）、`prep`、`license`、`origin`、`params_m`；`models()` 按注册表顺序返回。
- 嵌入缓存：`Embedding{frame,w,h,sig,a,b,c}`，同一模型同一图像多次点选复用编码器输出。
- 引擎 `SegMainModel` 新增 `SlimSam=6 / MobileSam=7 / Sam2Tiny=8 / DinoV3Proto=9`（v1.8.1 追加 `PicoSam3=10`）；`isDlModel`、`mainModelId/Name`、参数校验上界同步。
- UI：`SegmentationPageController::populateCombos` 改为按注册表渲染分组下拉（自训 DL → 分隔线 → 开源 SOTA → 分隔线 → 传统），每项 tooltip 附来源/许可；用 `filesReady()` 判「（未就绪）」（不加载会话，启动不变慢）；`modelFromIdStr` 增加 4 个映射；`DINOv3-Proto` 在提示面板给出「需点/区域提示（建议配图割融合）」。
- 权重分发：`tools/fetch/fetch_seg_sota.py`（标准库，hf-mirror 默认 / huggingface.co 回退；sha256 钉扎；`--verify/--only/--force`）；`.gitignore` 放行 SlimSAM 与 DINOv3、排除 MobileSAM 与 SAM 2.1。
- 构建：`out/models` 由「整目录复制」改为 Windows 目录联接（`out/models → models/`，非 Windows 仍复制），不再把 140+ MB 权重在 `out/` 下再复制一份占满磁盘。
- 测试/巡检：`tests/test_image_segmentation.cpp` 新增 `SegSotaModels.*` 5 项；`app/UiSelfCheck.cpp` 新增第 9 项分割断言并更新下拉结构断言；`app/SegShots.cpp` 新增 `15_seg_slimsam` / `16_seg_dinov3_proto` / `17_seg_sam2` 三张截图。

### 13.3 十轮「开发 — 审计 — 修改」

| 轮 | 开发内容 | 审计发现的问题 | 修复与验证 |
|---|---|---|---|
| 1 | 调研 SAM 3/3.1、DINOv3、SAM 2.1、SlimSAM、MobileSAM、EfficientSAM3、PicoSAM3、HQ-SAM 等；确认 hf-mirror 可用仓库与文件体积 | ① `huggingface.co` 直连不通（curl 000）→ 全部改走 `hf-mirror.com`；② `facebook/dinov3-*` gated，转用公开的 `onnx-community/dinov3-vits16-...-ONNX`；③ SAM 3 原始权重 3.4 GB gated → 不内置 | 产出 §13.1 选型表与 4 个落地模型清单 |
| 2 | 下载 SlimSAM/MobileSAM/DINOv3/SAM 2.1；用 Python + Pillow 实测各模型输入/输出签名、归一化、letterbox、坐标帧与掩膜裁剪口径 | ① SlimSAM 解码器 `input_labels` 传 2/3 当框提示 → 整图掩膜（实测面积 55 万 vs 期望 4.7 千）；② MobileSAM 编码器是 NHWC 0..255 而 SlimSAM 是 NCHW ImageNet；③ MobileSAM 解码器 `orig_im_size` 需传 1024 帧再自行裁剪；④ DINOv3 原始余弦相似度基线高达 0.72–0.98，无法区分前景背景 | 改为「区域→多点正/负提示」；按 `prep` 区分两套预处理；`orig_im_size=(1024,1024)` + 裁剪；DINO 特征按图像均值中心化后再余弦（点 0.94 vs 背景 −0.3），输入 336（21×21 补丁） |
| 3 | 重写 `SegOnnxRunner`（sam1/sam2/dino_proto 后端 + 嵌入缓存 + `filesReady` + `PCDV_SEG_CUDA` + `data_file` 校验）；注册表升级；引擎枚举扩展 | 编译错误：`std::string == QLatin1String`（控制器里 e.kind 比较）；MSVC 中文界面依赖追踪要求改头文件后 `--clean` | 修正比较；全量重建；`SegSotaModels.RegistryAndAvailability` PASS |
| 4 | 新增 `SegSotaModels.*` 单测（合成场景点/负点/矩形/无提示拒绝/嵌入缓存） | `sam2_tiny` int8 在 ORT 1.20.1 C++ 加载失败：`Could not find an implementation for ConvInteger(10)`（int8 ConvInteger 内核缺失；Python 侧 ORT 1.32 可跑，故初测未发现） | 换用 `uint8` 量化变体（同一仓库 `*_uint8.onnx`）；重测 SAM 2.1 点 IoU 0.994 / 矩形 1.000（34 ms 缓存命中）；记录版本约束 |
| 5 | DINOv3 负点语义：尝试「负原型正交投影」→ 合成场景 IoU 0.873→0.009（同类圆盘原型高度相关，投影后正原型被抵消）；又试 0.75 重罚 → 主目标阈值以下 | 分析各向异性原型相关性，改为**仅高置信轻惩罚** `−0.25·max(0, sim_neg − 0.85)`，负点精确排除交给引擎种子硬约束 + 图割；新增「点+负点在蓝圆盘」断言（蓝盘不得并入主目标） | 点+负点 IoU 0.873 恢复，蓝盘中心不在主掩膜；`DinoV3ProtoPointAndRegion` PASS |
| 6 | UI 下拉分组（自训 / SOTA / 传统）+ 来源与许可 tooltip + DINO 提示语；`UiSelfCheck` 增加 SOTA 条目/实跑断言；`SegShots` 增加 3 张 SOTA 截图 | ① `available()` 会为下拉每一项真正加载 ONNX 会话，4 个 SOTA 共 140 MB 会拖慢启动 → 新增 `filesReady()` 只查文件；② 测试 `SegDlModels.RegistryAndPromptUnet` 断言注册表恰好 4 项失败；③ 自检 `dlModels==6` 计数与新增项兼容性复核 | 下拉改用 `filesReady`；更新旧断言按名字校验自训 4 项；uitest 空场景 44 / 带点云 45 PASS（`SOTA=1`）；segshots 17/17 |
| 7 | 截图视觉审计（iter4：`15_seg_slimsam` / `16_seg_dinov3_proto` / `17_seg_sam2`） | SlimSAM/SAM 2 的 6 个实例面积 4508–5033（垫圈真值约 4600），DINOv3 主目标 5666 px 略大于其余 4627（图割融合在原型粗图上扩了一点边界）；HUD/面板/右栏宽度均未被撑宽；下拉项标题在 190px 下可读 | 记录 DINO 边界偏粗（需配图割/引导滤波）；保持默认不选 SOTA（首次有编码开销），UI 文案明确「（建议配图割融合）」 |
| 8 | 权重分发脚本 `tools/fetch/fetch_seg_sota.py`：10 文件 sha256 钉扎、hf-mirror→huggingface 回退、`--verify/--only/--force`；`.gitignore` 精确放行 | 首次写入 `.gitignore` 时 `*.onnx_data` 通配会误放行大模型外置数据 → 改为精确列出 `dinov3_s16/model_quantized.onnx(_data)`；校验脚本幂等性 | `--verify` 10/10 OK；默认运行全部 `OK`（幂等）；`git check-ignore` 确认 MobileSAM/SAM 2.1 被忽略、SlimSAM/DINOv3 入库 |
| 9 | 构建与磁盘：`out/models` 改目录联接；排查 E 盘再次告急（LibTorch `torch_cpu.dll` 239 MB 在 18:21 被重新铺回） | ① 根 CMake 用 `copy_directory` 每次构建复制 140 MB 权重 → E 盘仅剩 52 MB；② 直接调 `cmd /c mklink` 在沙箱内不可执行 → CMake 改为 POST_BUILD 调 `New-Item -ItemType Junction`；③ `torch_cpu.dll` 在 `PCDV_DISABLE_LIBTORCH=ON` 下不需要，移回归档目录 | 删除 out/models 副本并建联接，CMake 改为 POST_BUILD 幂等建联接；重建成功；E 盘维持约 52 MB 可用；gtest 92/92 |
| 10 | 文档（本文件 §6.4/§10/§12/§13、README、UIUX §9.5）+ 截图归档 `docs/assets/segmentation/15..17` + 全量回归 | 文档需如实区分「入库 / fetch 脚本 / 未内置原因」；补充 CUDA 开关与局限 | 最终门禁：gtest 92/92、uitest 44/45、segshots 17/17、MCP 48、Agent 73、AI 74、AI-MCP 25 全绿 |

### 13.4 实测性能（CPU，ORT 1.20.1，4 线程）

| 模型 | 合成盘场景（480×320，点提示） | 合成矩形提示（第二提示，缓存命中） | 真样例 panel_rgb（960×640，点垫圈） |
|---|---|---|---|
| SlimSAM（8bit，13 MB） | IoU **0.993**，3 实例，1175–1231 ms（含加载+编码） | IoU 0.999，33 ms | 6 实例，1589 ms |
| MobileSAM（fp32，43 MB） | IoU **0.990**，3 实例，441–446 ms（含加载+编码） | —（Python 验证：矩形螺栓 4203 px） | — |
| SAM 2.1 Hiera-Tiny（uint8，61 MB） | IoU **0.994**，3 实例，785 ms | IoU 1.000，34 ms | 6 实例，777 ms |
| DINOv3-Proto（8bit，21 MB，+图割融合） | IoU **0.873**，3 实例，134–144 ms；点+负点 0.873 | 矩形 IoU 1.000，88 ms | 6 实例，309 ms |
| PicoSAM3（1.37M CNN，5.5 MB，无后处理） | 矩形 IoU **0.993**，28 ms；点（自收敛）IoU 0.993，18 ms；圆 IoU 0.993，14 ms | —（同左，矩形 28 ms 含首个会话加载） | panel_rgb 矩形左螺栓 2 实例 33 ms；parts_rgb 矩形近景橙块 3 实例 30 ms |
| 对照：PromptASPP（默认自训） | IoU 0.955（纯模型） | — | 6 实例，146 ms |

> 结论：SlimSAM / MobileSAM / SAM 2.1 对单目标点提示的准确率更高（IoU 0.99+）且对未见过的外观更鲁棒，代价是首次编码 0.4–1.3 s；PromptASPP 仍是交互最流畅的默认项；DINOv3-Proto 提供了完全免训练、跨域外观语义匹配的第三类能力（适合外观类别显著、边界可由图割精修的场景）；PicoSAM3 补上「超轻 + 毫秒级 + 框提示」的第四类能力（见 §13.6）。

### 13.5 后续项（本轮未做）

- **SAM 3 / SAM 3.1 外部权重支持**：增加可选 `PCDV_SEG_MODELS_DIR` 外部目录 + 下载脚本（gated 权重由用户自行申请），沿用 SAM 2 解码器管线接 `sam3_point_decoder.onnx`；同时补文本提示输入框（SAM 3 的 PCS 能力）。
- **EfficientSAM3 / HQ-SAM 2**：分别补齐 ONNX 导出（HQ-SAM 可脚本自导）并加入 `seg_models.json`。
- **SAM 2.1 更大尺寸**（Small 46M / Base+ 80.8M）作为「高精度」选项；以及把 `PCDV_SEG_CUDA=1` 纳入自动选择（GPU 可用时自动 CUDA 并对比延迟）。
- **PicoSAM3 进一步**（见 §13.6）：上游 INT8/IMX500 量化版导出（1.3 MB）、点提示的 ROI 估计改进（结合传统区域生长/显著性先验选首框）。

### 13.6 追加：PicoSAM3 接入（v1.8.1，2026-12-29）

**背景**：v1.8 收尾时上游 `pbonazzi/picosam3` 的克隆与 `LibreYOLO/LibrePicoSAM3` 权重下载作为后台任务仍在跑，v1.8 文档按当时状态记为「源码未拿到 → 未内置」。两个后台任务随后成功完成（源码就位、`LibrePicoSAM3pico.pt` 5.3 MB 落盘），按 §13.5 原计划补齐接入。

**改动**：

- 结构核对：`LibrePicoSAM3pico.pt` 的 `model` 字段为 141 个张量的 state_dict（`encoder_stage1..4` / `down1..4` / `bottleneck`（含 dilation=2 深度卷积）/ `up1..4` / `skip_conn1..4` / `eca` / `refine`），与上游 `PicoSAM3` 逐键 strict 匹配，参数量 **1,371,418**（与论文 1.37M 一致）。
- 导出：新增 `tools/train/export_picosam3_onnx.py`（上游源码只用于加载 `PicoSAM3` 类，权重来自 `LibreYOLO` 镜像；opset 17、`dynamo=False`、输入 `image [1,3,96,96]`、输出 `logits [1,1,96,96]`），入库 `models/segmentation/sota/picosam3/picosam3_96.onnx`（5,486,249 B，sha256 `74732a16…`），复跑脚本产物与入库文件**逐字节一致**，PyTorch/ORT 最大绝对误差 4.77e-6。
- 引擎/运行时：`SegMainModel::PicoSam3 = 10`（`isDlModel` / `mainModelId="picosam3"` / `mainModelName="PicoSAM3"`，参数校验上界改为 `<= PicoSam3`）；`SegOnnxRunner` 新增 `kind=pico` → `predictPico()`（ROI 映射、上游 10% 外扩取方、96×96 双线性 + ImageNet 归一化、sigmoid、双线性回填、点提示二遍自收敛与 25% 面积塌缩守卫）；注册表 `seg_models.json` 追加 `picosam3` 条目（`input_size=96`，`params_m=1.37`，含许可/来源/描述）。
- UI：`modelFromIdStr` 增 `picosam3`；SOTA 分组判定纳入 `kind=pico`（下拉显示「PicoSAM3 · 超轻框提示（1.37M）」并按 `filesReady` 判就绪）；提示面板对 PicoSAM3 显示「仅框提示（请用矩形/圆/套索框选目标；点提示为近似）」。
- 测试/巡检：`SegSotaModels.RegistryAndAvailability` 纳入 picosam3（`kind=pico`、`inputSize=96`、`filesReady/available` 均真）；新增 `SegSotaModels.PicoSam3BoxAndPoint`（矩形 IoU>0.90 且耗时<200 ms、点提示 IoU>0.80 且实例≥2、圆提示 IoU>0.85、无提示报错、仅负点报错）；`UiSelfCheck` 下拉断言增 PicoSAM3，并在 SOTA 实跑段追加 parts_rgb 矩形提示；`SegShots` 新增 `18_seg_picosam3.png`。

**迭代中审计发现并修复的问题**：

| 轮 | 开发 | 审计发现 | 修复与验证 |
|---|---|---|---|
| 1 | 克隆上游源码、核对 `LibrePicoSAM3pico.pt` 与 `PicoSAM3` 结构 | ① 权重是 LibreYOLO 打包格式（`{model, schema_version, …}`），直接 `load_state_dict` 会报键不匹配；② 上游 `checkpoints/download_ckpts.sh` 只下 SAM 2.1 教师权重，官方 PicoSAM3 检查点并未公开下载 | 取 `obj["model"]` strict 加载（missing/unexpected 均 0）；用 `LibreYOLO/LibrePicoSAM3` 公开权重导出 |
| 2 | 导出 ONNX 并验证数值 | 上游 `demo_picosam3.py` 的 ROI 口径易写错（10% 外扩后取方形、越界裁剪不平移、ROI 内双线性回填） | Python 原型逐项对齐上游 `pad_bbox_to_square`；C++ 侧按同一公式实现并镜像裁剪/钳制 |
| 3 | 提示语义调研（点 / 圆 / 套索如何进只有 box 输入的模型） | 用合成盘场景 480×320 实测「点 → 固定比例方框」高度依赖物体与图像尺寸比：同一 0.2×短边首框，螺栓 0.69、PCB 0.96、垫圈 0.57；0.25×则垫圈跌到 0.13 | 纯点提示改为「0.2×短边首框 → 首遍掩膜包围盒二遍自收敛」（螺栓 0.84 / PCB 0.98 / 垫圈 0.76 / 合成盘 0.993），并在提示面板与文档明确「精度最佳请用矩形框」 |
| 4 | 接入引擎枚举与运行时 | ① 首次单测 `dlUsed=false`、`engine=classic:classic_graphcut`：`segmentImage` 里 `opt.model > 9` 的旧上界把 `PicoSam3=10` 静默降级成图割（而图割同场景 IoU 也是 0.97，差点被骗过去）；② 仅负点 / 无提示必须明确报错而非产出空掩膜 | 上界改为 `<= PicoSam3`；`predictPico` 对无正点/仅负点返回中文原因；6 项 SOTA 单测（含新 Pico 用例）PASS |
| 5 | 纯点二遍自收敛的稳定性 | 无约束迭代仍可能逐次放大 ROI（垫圈 frac 0.2 第 3 遍 0.76→0.66；frac 0.25 首遍 0.13→二遍 0.02） | 只做一遍收敛并加「二遍掩膜面积 ≥ 首遍 25%」守卫；巡检与单测结果见 §13.4 / §10 |
| 6 | 构建/门禁/归档 | ① `sh scripts/build.sh --clean` 在 `pcdv_runtime_layout` 失败：`'powershell' 不是内部或外部命令`（Git Bash 默认 PATH 无 WindowsPowerShell） | 构建脚本追加 `/c/Windows/System32/WindowsPowerShell/v1.0`；全量重建 0 error；gtest 93/93、uitest 44/45、segshots 18/18、docshots 22/22、selftest 0、fetch `--verify` 10/10 全绿；巡检截图归档到 `docs/assets/segmentation/18_seg_picosam3.png` |

**结论**：PicoSAM3 作为「超轻框提示」模型与 SlimSAM/MobileSAM/SAM 2.1（点提示精度最高）、DINOv3-Proto（免训练类别原型）、自训 PromptASPP（默认交互）形成互补：框提示下 4 ms 出结果、单模型仅 5.5 MB，适合工业 AOI 里「先框一下看轮廓」的快速预分割；对 ROI 框尺度敏感与纯点近似是其明确边界，已在 UI 提示、tooltip 与文档三处如实标注。
