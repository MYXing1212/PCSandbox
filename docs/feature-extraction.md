# 点云特征自动识别抽取与逆向建模（measure.feature-extract / measure.reverse-model）

> 适用版本：CloudSentry v1.3 + 五轮迭代（迭代 1–5）。  
> 入口：桌面端「点云测量」页签 →「特征识别」面板；CLI `pcdv_cli run --algo measure.feature-extract|measure.reverse-model`；MCP 同名工具参数透传。  
> 关联源码：`algorithms/pcdv_measure/AlgoFeatureExtract.*`、`AlgoFeatureDl.cpp`、`AlgoReverseModel.*`、`MeasureProvider.cpp`、`tools/train/train_feature_prior.py`、`app/FeatureListPanel.*`、`app/MeasurePageController.*`、`renderer/shaders/points.frag`。

---

## 1. 目标与结论

在点云测量页签中新增「由点云自动识别几何特征 → 抽取实例列表 → 按特征高亮预览 → 重建 BRep 并导出 STEP」的完整链路：

| 能力 | 算法 id | 实现路径 | 输出 |
| --- | --- | --- | --- |
| 自动特征识别与抽取 | `measure.feature-extract` | 经典 RANSAC 平面/圆柱/圆孔/球面拟合 **+** DL 局部形状先验（ONNX，ORT/CUDA→CPU 回退） | 逐特征实例（几何参数/点数/残差/置信度/DL 一致率）、逐点标签、逐点残差标量 |
| 逆向建模与 STEP 导出 | `measure.reverse-model` | 复用特征抽取 → OpenCascade（OCCT）BRep 面片/缝合/实体化 → STEP（AP214IS，单位 mm）→ 三角化面积加权采样预览 | `.step` 文件（默认 `out/jobs/reverse_model.step`）、拓扑指标、预览点云（视口直接显示） |

在工业法兰管件样例 `samples/industrial/flange_pipe.xyz`（37 180 点，XYZ+强度）上的实测（CPU，ONNX Runtime CPU EP；本机无可用 GPU，CUDA EP 自动回退）：

| 指标 | 启用 DL（默认 `use_dl=1`） | 纯经典（`use_dl=0`） |
| --- | --- | --- |
| 识别特征 | 11（平面 3 · 圆柱 2 · 圆孔 6） | 11（同） |
| 逐点归属率 `coverage` | 0.795 | 0.795 |
| 特征平均置信 `mean_confidence` | 0.562 | 0.634 |
| 根残差 `root_rms`（mm） | 0.0266 | 0.0266 |
| DL 特征一致率均值 `dl_mean_support` | 0.476 | — |
| DL 边界补全点数 `dl_completed_points` | 1 270 | — |
| 耗时 `elapsed_ms`（约） | 1.30–1.53 s（含模型加载/推理） | 0.47 s |
| `measure.reverse-model` | 面 11 / 边 44 / 壳 0 / 实体 0 / STEP 58 010 B / 预览 6 000 点 / 约 1.45 s | — |

说明：DL 先验的作用是**校准置信度 + 补全未归属边界点**，不替代经典几何拟合；小尺度螺孔（R3.2）因局部块跨面，`dl_support` 仍偏低，采用有界调制（±15%）避免被过度惩罚（见 §3.3）。

---

## 2. 总体架构

```
点云 (XYZ ± 强度/RGB)
        │
   ┌────▼───────────────────────────── measure.feature-extract ────────────────────────────┐
   │ 1. 法向/邻域准备（kNN normal_k=16）                                                    │
   │ 2. 经典几何拟合（algo_common/PrimitiveFit）                                            │
   │      RANSAC 平面 ×max_planes → 最小二乘平面                                            │
   │      RANSAC 圆柱/圆孔 ×max_cylinders（轴向+半径+孔判定）                               │
   │      球面 ×max_spheres                                                                 │
   │    → 逐点标签（label=1..N 对应特征实例）+ 残差 residual                                 │
   │ 3. 特征汇总（FeatureInstance：center/axis/radius/diameter/height/offset/bbox/点数/RMS） │
   │ 4. 可选 DL 局部形状先验（FeatureDl）                                                    │
   │      kNN(K=48) 局部块 → PCA 规范坐标系 + 尺度归一 + 二次单项式增强 [K,9]                │
   │      → ONNX 分块推理（ORT CUDA EP 优先，自动回退 CPU）→ 逐点 5 类概率                   │
   │ 5. 融合：置信度有界调制 + 未归属边界点补全                                             │
   │ 6. 输出：out_labels（uint8 特征标签）、out_scalar（残差 mm）、metrics JSON（features[]） │
   └────┬──────────────────────────────────────────────────────────────────────────────────┘
        │ 复用同一特征列表
   ┌────▼───────────────────────── measure.reverse-model（可选 OCCT）─────────────────────┐
   │ A. 构造 BRep 面片：平面 BRepBuilderAPI_MakeFace(Plane, umin..umax, vmin..vmax)          │
   │                   圆柱/孔 Geom_CylindricalSurface + MakeFace(0..2π, vmin..vmax)        │
   │                   球面 BRepPrimAPI_MakeSphere                                          │
   │ B. make_solid=1 时 BRepBuilderAPI_Sewing(sew_tolerance) 缝合，闭合壳转 MakeSolid         │
   │ C. STEPControl_Writer（AP214IS，MM）→ job_dir/reverse_model.step（写时静默 cout/cerr）  │
   │ D. BRepMesh_IncrementalMesh(deflection) → 三角化 → 按面积加权随机采样 preview_points     │
   │ E. 输出预览点云（out_xyz）+ 拓扑指标 + data{step_*, faces, edges, shells, solids, ...}  │
   └───────────────────────────────────────────────────────────────────────────────────────┘
        │
   UI：特征列表 Dock（4 列表格 + 详情条）→ 选中行 → 着色器 highlightLabel 高亮该特征
       Ribbon「特征识别」：特征抽取 / 逆向建模 / 特征列表 / 导出 STEP
       测量报告（measure.report）追加 feature_summary / reverse_model 摘要
```

---

## 3. 经典特征识别（`measure.feature-extract`）

### 3.1 流程

1. **邻域与法向**：kd-tree 取 `normal_k`（默认 16）邻域，PCA 最小特征向量为法向，供 RANSAC 距离计算与圆柱轴向初值。
2. **平面**：迭代 RANSAC（`iterations`，`distance_threshold` 默认 0.05 mm，`min_inliers` 默认 50），内点数达标则记录并用最小二乘精化；最多 `max_planes` 个。平面标签从 1 开始。
3. **圆柱 / 圆孔**：法向聚类 + 轴向采样 RANSAC，拟合半径与轴向，按圆柱面包裹角度/法向朝向区分外圆柱与内孔（`hole=true`）；最多 `max_cylinders` 个。孔判定用于 UI「圆孔」类目与孔位统计。
4. **球面**：最小二乘球拟合（最多 `max_spheres` 个），输出球心与半径。
5. **逐点归属与统计**：每个点归到残差最小的特征（≤ `distance_threshold`），写入 `out_labels[i]=feature.label`、`out_scalar[i]=residual`；对每个实例统计 `points / rms / max_residual / bbox`。
6. **置信度（几何部分）**：综合内点比例、残差相对阈值占比与点数规模，值域 0..1，写 `confidence`。

### 3.2 参数表（schema `measure.feature-extract/v1`）

| 参数 | 默认 | 范围 | 说明 |
| --- | --- | --- | --- |
| `max_planes` | 4 | 1–16 | 最多提取平面数 |
| `max_cylinders` | 8 | 0–16 | 最多提取圆柱/圆孔数（0 关闭） |
| `max_spheres` | 1 | 0–2 | 最多提取球面数 |
| `distance_threshold` | 0.05 mm | 0.001–10 | 内点距离阈值（应 ≥ 扫描噪声的 2–3 倍） |
| `min_inliers` | 50 | 3–100000 | 最小内点数，抑制误检 |
| `iterations` | 200 | 10–5000 | RANSAC 迭代次数 |
| `normal_k` | 16 | 4–64 | 法向估计邻域点数 |
| `use_dl` | 1 | 0/1 | 是否启用 DL 局部形状先验（模型/后端不可用自动回退纯经典并记 log） |
| `chunk_points` | 250000 | 32768–1000000 | 分块规模（兼容通用 schema，当前单次处理） |

`measure.reverse-model` 追加参数：

| 参数 | 默认 | 范围 | 说明 |
| --- | --- | --- | --- |
| `export_step` | 1 | 0/1 | 是否写出 STEP |
| `make_solid` | 1 | 0/1 | 是否缝合面片并尝试生成实体（失败/不闭合仍保留面片 Compound） |
| `sew_tolerance` | 0.08 mm | 0.001–5 | 缝合容差 |
| `mesh_deflection` | 0.05 mm | 0.005–2 | 预览三角化弦高偏差 |
| `preview_points` | 6000 | 0–200000 | 预览点云采样点数（0 = 不采样） |

### 3.3 指标与 data 字段

`metrics[]`：`features`、`planes`、`cylinders`、`holes`、`spheres`、`coverage`(ratio)、`mean_confidence`(ratio)、`root_rms`(mm)、`dl_mean_support`(ratio，启用 DL 时)、`elapsed_ms`。

`data`：`points_in, points_out, source("classic"|"classic+dl"), dl_used, dl_completed_points, features[]`；每个 feature 含 `id, label, type(plane|cylinder|hole|sphere), name, points, center[3], axis[3], radius, diameter, height, offset, bbox_min[3], bbox_max[3], rms, max_residual, confidence, dl_support, hole`。

`device`：`{"backend":"classic","device":"cpu"}`，启用 DL 时 `{"backend":"ort","device":"cuda|cpu","source":"classic+dl"}`。

---

## 4. 深度学习局部形状先验（FeatureDl）

### 4.1 动机与定位

纯 RANSAC 对噪声/密度敏感、且只能给「内点/非内点」二值归属；端到端基元分割网络（ParSeNet / PrimitiveNet / HPNet / Point2CAD 等，见 §8）需要大规模标注 CAD 数据，且难保证工业现场毫米级半径/位置的确定性。因此本项目采取**混合路线**：

- 经典拟合负责**可解释的几何参数与确定性**；
- 轻量 DL 网络对**每个点的局部形状类别**给出先验，用于置信度校准与边界点补全；
- 任何模型缺失、后端不可用或推理失败都回退纯经典，并在 `log_text` 明示（符合全平台「DL 缺失回退经典基线」契约）。

### 4.2 输入表示（K=48，DIN=9）

对每个采样点取 kNN 48 邻域补零到 48：

1. `canonicalize(patch)`：PCA 最小特征向量为法向并朝最远点定向；切平面投影最远点为 e1，e2 = n × e1；坐标按 RMS 半径归一化（非退化分支与 C++ 实现逐行一致）。
2. `augment(q)`：对每个点追加二次单项式 `[x,y,z,x²,y²,z²,xy,xz,yz]` → 每点 9 维，`[K=48, 9]`。
3. 推理分批（`kBatch=2048`，最多采样 `kMaxDlPoints=60000` 点），逐点 argmax + stable softmax 得到 `{class, prob}`，再扩散回全部点。

5 类：`0 plane / 1 cylinder / 2 sphere / 3 edge / 4 other`。

### 4.3 网络与训练（`tools/train/train_feature_prior.py`）

- 结构：PointNet 风格 max-pool 小网络 `fc1(9→96)+ReLU → fc2(96→96)+ReLU → fc3(96→192)+ReLU → ReduceMax(dim=1) → fc4(192→5)`。
- 训练数据：程序化参数化表面采样器（平面、圆柱、球、棱边 β∈[30°,150°]、鞍面/体积噪声），`R_norm ∈ [1.2, 14]`、噪声 σ∈[0.008,0.020]×RMS，默认每类 3000 样本（15 000，10% 验证），Adam lr=2e-3 + CosineAnnealingLR，40 epoch。
- 产物：`models/measure.feature-extract/1.0.0/model.onnx`（119 956 字节，opset 17，输入 `points[batch,48,9]`，输出 `output[batch,5]`）+ `model.json`（训练域、指标、许可说明）。
- 复现：`PYTHONPATH=<out/dlpkgs> python tools/train/train_feature_prior.py --out-dir models/measure.feature-extract/1.0.0`；脚本内含 `onnx.checker` 与 ORT↔PyTorch 数值对拍（实测 `max_abs_diff ≈ 2.7e-05`，验证集准确率 0.965）。
- 重训记录：首版 K=16、曲率域 R∈[0.5,2.2] 在真实法兰大曲率局部块上几乎无判别力；改为 K=48 + 二次增强 + 曲率域 [1.2,14] 后，真实圆柱/大孔块预测从近随机转为 cylinder/plane 主导，方块置信度明显改善。

### 4.4 融合规则（`AlgoFeatureExtract.cpp`）

1. **置信度有界调制（5a）**：对特征 `f`，统计其内点中 `dl->pointClass < 3` 的点，`dlSupport = Σ(dc==tc ? prob : 0)/cnt`（plane→0，cylinder/hole→1，sphere→2）。
   ```
   f.confidence = clamp01( f.confidence × (0.85 + 0.30 × f.dlSupport) )
   ```
   一致最高 +15%，不一致最低 −15%。相比线性加权，避免小尺度特征（局部块跨面导致先验退化）被过度惩罚。
2. **边界补全（5b）**：未归属点（`label==0`）若 `dl->pointClass < 3` 且 `prob ≥ 0.70`，并且到同类已有特征的几何残差 ≤ `1.5 × distance_threshold`，则补入该特征标签与残差，累加 `dl_completed_points`；随后重算点数/RMS/bbox 并按上式刷新置信度。

### 4.5 性能与 CUDA 加速

- 推理入口 `OrtBackend`：尝试 `AppendExecutionProvider_CUDA_V2`，失败自动回退 CPU EP，并在日志说明（「GPU 不可用：全功能 CPU 模式（AC-11 回退）」），不阻断任务。
- 采样上限 60 000 点 + kNN 批量推理；37180 点样例 CPU 端到端约 0.9–1.1 s 增量（相对纯经典 0.47 s）。
- 几何拟合为 CPU 确定性 SIMD 友好的 Eigen 实现；如启用 GPU，主要收益在 DL 先验部分。后续可把 kNN 与 PCA 规范化也下沉到可选 CUDA kernel（接口已隔离在 `AlgoFeatureDl.cpp`）。

---

## 5. OCCT 逆向建模与 STEP 导出（`measure.reverse-model`）

### 5.1 OCCT 接入方式（可选依赖）

- 检测 `PCDV_OCCT_ROOT`（默认 `E:/3rdparty/OpenCascade/occt_vc14-64`）下 `inc/STEPControl_Writer.hxx` 与 `win64/vc14/lib/TKDESTEP.lib`；存在则定义 `PCDV_WITH_OCCT=1`，链接 `TKernel TKMath TKG2d TKG3d TKGeomBase TKGeomAlgo TKBRep TKTopAlgo TKPrim TKBO TKBool TKShHealing TKMesh TKDESTEP TKXSBase TKDE`。
- 运行期把 25 个 `TK*.dll` 与 9 个第三方 DLL（TBB / jemalloc / FreeImage / FreeType / FFmpeg / OpenVR）同时复制到 `out/bin` 与 `out/bin/plugins`（Windows DLL 搜索路径不含插件子目录，缺一即插件加载失败）。
- 未找到 OCCT 时 `measure.reverse-model` 编译为桩：返回 `PCDV_ERR_BACKEND_UNAVAILABLE` 并提示「构建时未找到 OpenCascade（OCCT）库，回退为仅特征识别」，其余算法不受影响。

### 5.2 面片构造

- 平面：`BRepBuilderAPI_MakeFace(gp_Pln(center, dir), ...)`，用特征 bbox 8 角点在平面 `XDirection/YDirection` 投影取 `umin/umax/vmin/vmax`。
- 圆柱/圆孔：`Geom_CylindricalSurface(gp_Ax2(center, dir), radius)` + `MakeFace(surf, 0, 2π, vmin, vmax)`，v 向由 bbox 8 角点轴向投影确定。
- 球面：`BRepPrimAPI_MakeSphere(gp_Ax2(center, +Z), radius)`。
- `make_solid=1`：`BRepBuilderAPI_Sewing(sew_tolerance)` 缝合所有面片；对 `Closed()` 壳 `BRepBuilderAPI_MakeSolid(shell)` 装入 Compound；不闭合时直接以面片 Compound 输出（法兰样例即此情况：11 个独立未缝合面片）。
- 拓扑统计：`TopExp_Explorer` 统计 face / edge / wire / shell / solid 与 `closed`。

### 5.3 STEP 写出与预览

- `STEPControl_Writer`：`Interface_Static::SetCVal("write.step.unit","MM")`、`write.step.schema = "AP214IS"`，`Transfer(shape, STEPControl_AsIs)` → `out/jobs/reverse_model.step`。
- OCCT 写出时会向 `std::cout/std::cerr` 打印 `Statistics on Transfer (Write)` 等文本；实现中用 `std::ostringstream` 临时接管 `rdbuf`，避免污染 CLI 的 JSON stdout。
- 预览：`BRepMesh_IncrementalMesh(shape, mesh_deflection, false, 0.4, true)` → 取 `BRep_Tool::Triangulation` → 按三角面积加权随机采样（固定种子便于复现）→ 写 `out_xyz` 作为结果点云实体，视口直接显示重建曲面采样点。
- 实测 STEP 头：`ISO-10303-21;` + `FILE_SCHEMA(('AUTOMOTIVE_DESIGN { 1 0 10303 214 1 1 1 1 }'))`，含 11 处 `ADVANCED_FACE`、8 处 `CYLINDRICAL_SURFACE`、3 处 `PLANE`，58 010 字节。

### 5.4 data 字段

`source, dl_used, dl_completed_points, step_written, step_file("reverse_model.step"), step_bytes, faces, edges, shells, solids, closed, occt("7.9.1"), features[]`。

---

## 6. UI/UX 设计（迭代 5）

### 6.1 Ribbon「点云测量」页签（保持 ≤6 面板）

| 面板 | 动作 | 行为 |
| --- | --- | --- |
| 算法选择 | 算法下拉、算法说明 | 运行时来自 `pcdv_list_algorithms` |
| **特征识别** | **特征抽取** | 自动切到 `measure.feature-extract` 并执行（无输入时取数据树选中点云/首个点云） |
| | **逆向建模** | 自动切到 `measure.reverse-model` 并执行（`export_step=1`） |
| | **特征列表**（可勾选） | 显示/隐藏右侧「特征列表」Dock |
| | **导出 STEP** | 将最近一次逆向建模 STEP 复制到 `out/exports/reverse_model_<时间戳>.step`，校验 `ISO-10303-21` 头与体积 |
| 参数配置 / 推理后端 / 执行 | 原有 | 单 accent 主按钮仍为「测量推理」 |
| 评估与输出 | 评估指标、导出测量报告 | 报告新增 `feature_summary` / `reverse_model` 摘要 |

### 6.2 特征列表 Dock（右侧栏下半区，与属性/算法参数上下分栏）

- 宽 320（与 `property-panel-width` 一致），默认隐藏；点击「特征列表」或特征抽取/逆向建模产出结果后自动显示并置前。停靠在右栏内而非叠在视口上，也不与底部 Console 争横向宽度；状态栏长文本改为可裁切（`QSizePolicy::Ignored` + Tooltip），避免撑大主窗口。
- 表格 4 列（适配窄栏）：`特征`（类型 #id）/ `尺寸`（紧凑关键尺寸）/ `点` / `置信`；低置信（<0.5）只把数值染成 `warn` 警示色，不加边框。
- 顶部摘要：`特征 N（平面 x · 圆柱 y · 圆孔 z）· 归属 xx% · 均置信 0.xx · 根残差 0.0xx mm · DL classic+dl (backend/device) · 边界补全 n 点 · STEP xx KB · 面/边/壳/体 · OCCT 版本 · 耗时`。
- 详情条：选中行的完整几何（法向/轴/偏置/半径/直径/高）+ 点数 + 残差 RMS/最大 + 置信 + DL 一致率；未选中时给交互提示。
- 空态：明确写出下一步操作（「在点云测量页签点击特征抽取/逆向建模」），不显示假数据。
- 交互：单选行 → `featureSelected(label, entityId)`；「清除高亮」或清除选中 → `highlightCleared()`；悬停 Tooltip 给出完整信息。实体被删除时面板自动清空并提示。

### 6.3 视口特征高亮（着色器统一通道）

- `RenderObject::highlightLabel`（0=关闭）；`points.frag` 新增 `u_highlightLabel / u_highlightColor`（强调色来自设计 Token 渲染调色板 `selection`，不硬编码）：
  - 命中 `a.label == u_highlightLabel`：向强调色混合 62% 并提亮 16%，`alpha=1`；
  - 其余点：向中灰暗部混合 82%，`alpha×0.38`，保留轮廓上下文但明显退后。
- 高亮在任意着色模式（分类/标量/强度/RGB）之上生效；特征抽取结果默认 `Classify + Qualitative8` 且**关闭缺陷脉冲**（避免整片点云被脉冲糊成 NG 色，丢失逐特征配色）。
- 选中特征行时若主视口当前显示的是输入或其他实体，自动切到该结果对象再高亮，保证「点了就看得见」。

### 6.4 报告与导出

- `measure.report` 保持 `schema="pcdv.measure.report/2"` 兼容；当采集到特征/逆向结果时，顶层追加：
  - `feature_summary {algorithm_id, entity_id, feature_count, source, dl_used, dl_completed_points, device, features[]}`
  - `reverse_model {algorithm_id, entity_id, step_written, step_file, step_bytes, faces, edges, shells, solids, closed, occt, feature_count}`
- 「导出 STEP」只在存在成功逆向结果时可用，否则状态栏提示先执行逆向建模。

### 6.5 无头验收（`--uitest` 新增 3 项，共 23 项）

1. `特征 列表 Dock 结构 停靠=1 列=4 空态=1 默认隐藏=1`；
2. `特征 Ribbon 动作 命中=4/4 可用=4 列表开关联动=显示/隐藏`；
3. `特征 表解析（类型/几何/置信/摘要） 行=0 摘要=命中 选中/详情=命中 清空=1`（用合成 metrics JSON 验证解析、类型/几何文本、摘要、选中详情、清除与空态恢复）。

---

## 7. 性能、回退与已知限制

| 项 | 现状 | 说明/后续 |
| --- | --- | --- |
| 无 GPU 环境 | `OrtBackend` 自动回退 CPU EP，日志明示 | 有 CUDA 时 `AppendExecutionProvider_CUDA_V2` 自动启用 |
| 无模型/后端失败 | `use_dl=1` 自动回退纯经典，`data.dl_used=false`、`source="classic"` | 不阻断任务，`log_text` 含「回退」 |
| 无 OCCT 库 | `measure.reverse-model` 返回 `PCDV_ERR_BACKEND_UNAVAILABLE`，feature-extract 正常 | CMake 可选检测，缺库不导致构建失败 |
| 小尺度特征 DL 一致率低 | 置信度有界调制（±15%），列表对 <0.5 标 `warn` | 用真实工业标注数据微调模型可改善 |
| STEP 未形成闭合实体 | 法兰样例 shells/solids=0，仅面片 Compound | 后续可加平面/圆柱求交裁剪与拓扑缝合（BRepAlgoAPI） |
| 特征类别 | 平面 / 圆柱 / 圆孔 / 球面 | 圆锥、圆环、自由曲面可用新算法 id 扩展 |

---

## 8. 开源仓库与 SOTA 文献调研

### 8.1 参考/可借鉴的 GitHub 开源仓库（≥10）

| # | 仓库 | 方向 | 借鉴点 / 本项目的取舍 |
| --- | --- | --- | --- |
| 1 | [prs-eth/point2cad](https://github.com/prs-eth/point2cad)（Apache-2.0） | 点云→CAD 逆向重建（CVPR 2024） | 混合解析-神经方案：分割骨干 + 基元拟合 + 拓扑求交出 CAD；本项目借鉴其「分割/拟合/拓扑」分层思想，先用轻量先验 + RANSAC 保证确定性，再用 OCCT 直接写 STEP |
| 2 | [Hippogriff/parsenet-codebase](https://github.com/Hippogriff/parsenet-codebase) | 参数曲面拟合网络（ECCV 2020） | 参数化曲面（平面/柱/锥/球/环）表示与点级分割；本项目采用其参数化基元字段设计（radius/diameter/axis/height） |
| 3 | [hjwdzh/PrimitiveNet](https://github.com/hjwdzh/PrimitiveNet)（ICCV 2021） | 基元实例分割 | 局部基元嵌入 + 判别式度量；本项目用局部块分类而非实例嵌入，降低训练与集成成本 |
| 4 | [yuecideng/Misc3D](https://github.com/yuecideng/Misc3D)（含 `PrimitivesFittingLib`） | C++/Python 基元拟合库 | 平面/球/圆柱的 RANSAC 与 PCA 规范化实现参考；本项目以 Eigen 重写并保留相同确定性路径 |
| 5 | [GuiiFerrari/pyRANSAC-3D](https://github.com/GuiiFerrari/pyRANSAC-3D)（Apache-2.0） | RANSAC 基元拟合工具 | 轻量拟合接口与参数默认值参考（distance_threshold / min_inliers / iterations） |
| 6 | [PointCloudLibrary/pcl](https://github.com/PointCloudLibrary/pcl)（BSD） | 点云基础库 | `SACSegmentation` / `SampleConsensusModelCylinder` / `NormalEstimation` 的算法口径；本项目不引入 PCL 运行时以控制插件体积 |
| 7 | [isl-org/Open3D](https://github.com/isl-org/Open3D)（MIT） | 点云/几何处理 | 可选后端（LAS/E57 读入）与网格化 API 参考；OCCT 写入 STEP 后仍用本平台渲染器预览 |
| 8 | [isl-org/Open3D-ML](https://github.com/isl-org/Open3D-ML)（MIT） | 点云深度学习 | 平台第四推理后端（PointNet++/PointTransformer 权重格式），本特征先验模型保持 ORT 标准 ONNX 以复用现有后端 |
| 9 | [Open-Cascade-SAS/OCCT](https://github.com/Open-Cascade-SAS/OCCT) | 开源 CAD 内核（LGPL-2.1 with exception） | BRep 建模、Sewing/Solid、`STEPControl_Writer`（AP214IS）与 `BRepMesh` 三角化；本项目以可选动态库方式接入 |
| 10 | [CloudCompare/CloudCompare](https://github.com/CloudCompare/CloudCompare)（GPL-2.0） | 点云可视化与插件 | 工业点云 UI/UX 事实标准（侧栏渲染控件、色带、分类着色、点大小）；本项目 UI 只借鉴交互组织，不复用其代码 |
| 11 | [PozzettiAndrea/ComfyUI-Point2CAD](https://github.com/PozzettiAndrea/ComfyUI-Point2CAD)（GPL-3.0） | Point2CAD 的节点化工作流 | 展示了「分割→拟合→OCCT 输出→STEP」的工程流水线划分与节点拆分 |
| 12 | [filaPro/cad-recode](https://github.com/filaPro/cad-recode) | CAD-Recode（ICCV 2025） | 点云→CAD 代码/序列的前沿路线；本项目评估后未采用（需要大规模 CAD 序列训练与代码执行环境，不适合离线工业闭环） |
| 13 | [guohaoxiang/ComplexGen](https://github.com/guohaoxiang/ComplexGen) | B-Rep 链复形生成（SIGGRAPH 2022） | 复杂拓扑生成研究；说明纯神经网络拓扑生成离工业可用仍有距离，支撑本项目「解析几何 + OCCT 拓扑」的务实路线 |

### 8.2 SOTA 论文与经典文献

| 文献 | 会议/期刊 | 核心思想 | 与本项目关系 |
| --- | --- | --- | --- |
| Schnabel, Wahl, Klein, *Efficient RANSAC for Point-Cloud Shape Detection* | Computer Graphics Forum, 2007 | 带连通性约束的高效 RANSAC 自动检测平面/球/圆柱/圆锥/圆环 | **经典基线**：本项目 RANSAC 流程与阈值口径的来源 |
| Fischler & Bolles, *Random Sample Consensus* | CACM, 1981 | RANSAC | 迭代拟合基础 |
| Liu et al., *Point2CAD: Reverse Engineering CAD Models from 3D Point Clouds* | CVPR 2024 | 分割 + 基元拟合 + 拓扑求交的混合式 CAD 重建 | 逆向建模总体分层参考 |
| Sharma et al., *ParSeNet: A Parametric Surface Fitting Network for 3D Point Clouds* | ECCV 2020 | 点级分割 + 参数曲面拟合（含 B-spline 曲面） | 参数化基元字段与分割-拟合解耦 |
| Yang et al., *PrimitiveNet: Primitive Instance Segmentation with Local Primitive Embedding under Adversarial Metric* | ICCV 2021 | 局部基元嵌入 + 对抗度量学习 | 局部块先验思路来源（本项目简化成 5 类分类） |
| Yan et al., *HPNet: Deep Primitive Segmentation Using Hybrid Representations* | ICCV 2021 | 点级 + 超点级混合表示 | 说明了局部与几何混合特征的必要性（本项目用二次增强 + max-pool） |
| Fang et al., *ComplexGen: CAD Reconstruction by B-Rep Chain Complex Generation* | SIGGRAPH 2022 | 端到端生成 B-Rep 拓扑 | 对比评估：端到端拓扑生成成本高，未采用 |
| Uy et al., *Point2Cyl: Global 3D Geometry Segmentation of Point Clouds* | 3DV / TPAMI | 点云到可拉伸面片/圆柱的全局分割 | 圆柱/孔识别的相关工作 |
| Rukhovich et al., *CAD-Recode: Reverse Engineering CAD Code from Point Clouds* | ICCV 2025 | 点云 → CAD 代码序列（LLM） | 对比评估：精度/部署门槛，未采用 |
| Qi et al., *PointNet: Deep Learning on Point Sets for 3D Classification and Segmentation* | CVPR 2017 | 逐点 MLP + 对称 max-pool | DL 先验网络的骨架（fc×3 + max-pool + fc） |
| Qi et al., *PointNet++* | NeurIPS 2017 | 分层局部特征聚合 | 平台缺陷分割算法使用；特征先验刻意保持更轻量 |
| Wu et al., *Point Transformer V3* | CVPR 2024 | 序列化点云 Transformer | 平台 `defect.ptv3-seg` 使用；未用于毫秒级测量先验 |
| Lambourne et al., *BRepNet: A Topological Message Passing System for Solid Models* | CVPR 2021 | 在 B-Rep 拓扑上做消息传递 | 未来「B-Rep 级特征识别」方向 |
| Guo et al., *Deep Learning for 3D Point Clouds: A Survey* | TPAMI 2020 | 3D 点云深度学习综述 | 方法选型与取舍依据 |
| Joglekar / *Supervised Fitting of Geometric Primitives to 3D Point Clouds*（Li et al.） | CVPR 2019 | 监督拟合基元参数 | 端到端参数回归的对照路线，本项目保留经典拟合确定性 |
| Kazhdan et al., *Poisson Surface Reconstruction* | SGP 2006 | 隐式曲面重建 | 与「BRep 重建」不同路线，仅作对比（OCCT 输出可编辑 CAD，泊松网格不可参数化） |

---

## 9. 五轮迭代记录（本轮交付摘要）

| 迭代 | 内容 | 关键验收 |
| --- | --- | --- |
| 1 | 视口面板从悬浮层改为左侧「视图与显示」停靠栏（不遮视口、控件不裁切）；XYZ+RGB（含表头列映射、0..1 浮点 RGB、`//` 注释）导入/解析/着色 + 侧栏「RGB 增益」滑块（`u_rgbGain`） | `--uitest` 20 项；`out/_rgb01.png` 等截图；`pcdv_tests` |
| 2 | 经典特征识别 `measure.feature-extract`（平面/圆柱/圆孔/球面、逐点标签+残差、features JSON），算法总数 18→19 | flange_pipe 识别 11 特征，rms≈0.024 mm |
| 3 | DL 局部形状先验重训（K=48 / 二次增强 9 维 / 曲率域 1.2–14 / val_acc 0.965）与 ORT 接入；融合改为有界调制 + 边界补全；CUDA EP 自动回退 CPU | `dl_completed=1270`、大孔 `dl_support` 0.89；算法 id 19→20 |
| 4 | 可选接入 OCCT 7.9.1；`measure.reverse-model`（BRep 面片/缝合/STEP AP214IS/三角化预览采样）；STEP 输出静默化；20 个算法清单/manifest/测试同步 | STEP 58 010 B、11 面/44 边；`pcdv_tests` 73/73 |
| 5 | 测量页签「特征识别」Ribbon 面板（4 动作，页签保持 6 面板）；特征列表 Dock（4 列+详情条+空态+清除高亮）；着色器 `highlightLabel` 特征高亮；导出 STEP；报告追加 `feature_summary`/`reverse_model`；`FeatureListPanel` 单元测试式自检；文档 | `--uitest` 23 PASS 0 FAIL；`pcdv_tests` 73/73；MCP selftest 48；Agent selftest 73；DocShots 20 张截图（含 `14b_measure_features.png` / `14c_feature_highlight.png` / `14d_reverse_model.png`） |

> 附：本轮同时修复 Python `run_digest` 与 C++ `RunStore::canonicalDigest` 的浮点序列化差异（Qt6 Compact JSON 数字格式），50 条历史 run 摘要逐条一致，MCP 自检恢复全绿。

---

## 10. 复现与命令

```bash
# 训模（可选，仓库已含 119 956 字节权重）
PYTHONPATH=E:/Hexagon/ni_ai/out/dlpkgs python tools/train/train_feature_prior.py \
  --out-dir models/measure.feature-extract/1.0.0

# CLI 特征抽取 / 逆向建模（输出 JSON 到 stdout；Windows 需 Qt6 bin 在 PATH）
./out/bin/pcdv_cli run --algo measure.feature-extract \
  --input samples/industrial/flange_pipe.xyz --params '{"use_dl":1}' --json
./out/bin/pcdv_cli run --algo measure.reverse-model \
  --input samples/industrial/flange_pipe.xyz --params '{"export_step":1}' --json

# 无头 UI 自检 / 文档截图（含特征列表与高亮）
./out/bin/pcdv.exe --uitest
./out/bin/pcdv.exe --docshots=out/docshots_iter5
```
