# 页面提示词：点云配准页签（Register Ribbon Tab）

> 权威依据：`docs/SPEC.md` v1.0 §2 F4 / §5.2 数据结构 / §5.3 算法 ID / §7 页面 / §8 Token / §9 AC-05/06/08/10/12/13；`docs/UIUX.md` v1.2 §5/§6.3/§6.5/§6.6/§9.1。
> 主题：Dark-only，**双视口默认布局 + 红绿叠加**。实现栈：Qt 6.5.3 + SARibbon + QOpenGLWidget + 自研 GLSL。
> **Token 前置**：所有颜色/字体/间距/尺寸/动效引用 `design-system/design-tokens.json` 与 `design-tokens.css` 变量；页面代码与 QSS 禁止裸色值。

---

## 1. 四区布局中的位置

```
┌─────────────────────────────────────────────────────────────────────┐
│ Ribbon 页签栏 [文件][点云去噪][点云配准*][缺陷检测]                   │
├─────────────────────────────────────────────────────────────────────┤
│ Ribbon: [算法选择][源/目标][参数配置][推理后端][执行][评估][变换导出] │
├──────────┬──────────────────────────────────────┬───────────────────┤
│ DB Tree  │ 视口1：源点云      │ 视口2：目标点云  │ 属性/参数面板      │
│ 280px    │ ← 分割条 4px，相机同步；可切红绿叠加 → │ 320px             │
│          │ 色卡 60px（误差 coolwarm）            │ L1/L2/L3 结果层   │
├──────────┴──────────────────────────────────────┴───────────────────┤
│ Console（尺度归一提示 WARN）+ 状态栏（后端/进度/GPU/FPS）            │
└─────────────────────────────────────────────────────────────────────┘
```

- 双视口默认：左右分别源/目标，中间分割条 `var(--splitter-width)`，相机默认同步（可断开）。
- 「叠加显示结果」切换为红绿叠加视图：源染 `var(--axis-x)`（红）、目标染 `var(--axis-y)`（绿），对齐后重合区呈黄调；仅用于视觉判定，不写入导出数据。

---

## 2. 控件清单

### 2.1 algo_id 映射（SPEC §5.3；`pcdv_list_algorithms()` 导出，UI 不预设）

| UI 显示名 | algo_id | 类型 | DLL |
|---|---|---|---|
| GeoTransformer + ICP | `register.geotrans-icp` | SOTA（MIT，直出 4×4，无需 RANSAC） | `pcdv_register.dll` |
| ICP 精配 | `register.icp` | 经典基线 | `pcdv_register.dll` |

- MVP 每方向 1 SOTA + 1 基线；参数表单由 `pcdv_param_schema(algo_id)` 动态生成，不写死。
- 逻辑/日志/报告用 algo_id；显示名来自元信息 JSON。

### 2.2 Ribbon Panel 组

| Panel 组 | 控件 | 图标语义（Lucide / 尺寸） | Token |
|---|---|---|---|
| 算法选择 | 算法下拉（GeoTransformer + ICP / ICP 精配）、说明 tooltip | `wand-sparkles`/32 | 下拉 `var(--surface)` + `var(--border)` |
| 源/目标 | 两个拖入槽位，从 DB Tree 拖点云指定源与目标；槽位显示实体名 + 点数 | `import`/20（源）、`crosshair`/20（目标） | 槽位 `var(--bg)` + 1px `var(--border)`；拖入目标高亮 `var(--accent)` 虚线框 |
| 参数配置 | 上下文表单：采样数、特征维度、对应关系阈值；基线 ICP 保留迭代次数/收敛阈值（GeoTransformer 无 RANSAC / ICP 迭代项） | `sliders-horizontal`/20 | 输入框 focus `var(--accent)` |
| 推理后端 | 后端 4 选 1：ort/torch/trt/open3d（§6.6，全局） | `cpu`/16 + 就绪状态点 | 就绪 `var(--success)` / 未就绪 `var(--warn)` |
| 执行 | 「配准推理」主按钮（唯一 accent 实色）、「训练此算法」次按钮（P1）、中止 | `play`/20、`octagon-x`/16 | `var(--accent)` / `var(--accent-on)` |
| 评估 | RMSE / RRE / RTE / 重叠率指标卡、「叠加显示结果」开关 | `chart-no-axes-combined`/20、`blend`/20 | 数值 `var(--text-lg)` mono；越界 `var(--danger)` |
| 变换导出 | 导出 4×4 变换矩阵（行主序 JSON / CSV） | `upload`/20 | 次按钮 `var(--surface-warm)` |

---

## 3. 状态与交互

### 3.1 尺度归一（AC-06，本页关键差异）

- GeoTransformer 原实现基于 3DMatch 的 **2.5cm 体素**；工业件尺度往往不一致。
- 执行前预处理层显式归一（`RegisterPreprocess` 与 `dataset_prep.py` 共用 `models/register/voxel.json`），**不静默出错**：
  - 检测到尺度差异 → Console `var(--warn)` 提示「检测到尺度与 2.5cm 体素不一致，已按比例归一（系数 X）」，并在参数面板显示归一系数（mono，`var(--fg-2)`）。
  - 用户可确认/调整系数后重试；不得直接跑出错结果。
- 此提示为信息性 WARN，不阻断执行（默认自动归一 + 明示）。

### 3.2 执行流程（AC-05 / AC-10 / AC-08）

| 阶段 | UI 表现 | Token |
|---|---|---|
| 前置校验 | 源/目标槽位未填、缺模型、后端未就绪 → 执行 disabled + `danger` 文字 | `var(--danger)` |
| Loading | 主按钮 spinner + 「配准中 42%」；状态栏进度同步；「中止」可用 | 进度 `var(--accent)` |
| Success | 输出 4×4 变换（写入 `ResultEntity.transform`）；L1/L2/L3 填充；视口可切红绿叠加验证 | 达标 `var(--success)`，超标 `var(--danger)` |
| Error | Console 语义化 DLL 状态（INVALID_ARG / NO_MODEL / BACKEND_UNAVAILABLE / EXEC_FAILED）+ 重试 | `var(--danger)` |
| CPU 回退 | 无 CUDA 走 CPU EP，状态栏显示设备=CPU + WARN（AC-11） | `var(--warn)` |

### 3.3 异步中止（AC-10）

- 长任务期间 Esc 或点「中止」→ `CancellationToken` → DLL 分块边界返回 ABORTED，**≤2s UI 不冻结**。
- 中止后按钮复位、进度清空、部分变换不入库、Console WARN「已中止」；工作线程 queued signal 回 UI。

### 3.4 后端就绪灯（AC-08）

- 只依赖 `InferenceManager::backend_status()` 的 `BackendStatus`，UI 不硬编码探测；ready→`var(--success)`、未就绪→`var(--warn)` 灰化。
- 切换后端即时更新状态栏（`var(--motion-fast)`）；不支持则该算法执行 disabled + `danger` 提示；不可用走回退链 + Console WARN，不崩溃。

### 3.5 结果与叠加

| 层 | 内容 | Token |
|---|---|---|
| L1 结论 | 合格/不合格徽章 + 一句话结论（如「配准 RMSE 0.082mm，优于阈值 0.1mm」）+ 后端/设备元数据行 | 徽章 `var(--success)` / `var(--danger)` |
| L2 指标 | **RMSE / RRE / RTE / 重叠率** 2 列网格 | 数值 `var(--text-lg)` mono；越界 `var(--danger)` |
| L3 证据 | 双视口 before/after + 误差热力图（coolwarm，0 居中对称）+ 红绿叠加开关 | 源 `var(--axis-x)`、目标 `var(--axis-y)`；色卡与点共用 LUT |

- 4×4 变换导出后 Console `INFO` 记录路径；导出的点云可被 CloudCompare 打开（AC-12）。
- NaN 标量点显示中灰 `var(--nan-point)`（AC-13）。

---

## 4. Token 引用方式

```qss
QPushButton#primary          { background: var(--accent); color: var(--accent-on); border-radius: var(--radius-md); }
QPushButton#primary:hover    { background: var(--accent-hover); }
QPushButton#primary:pressed  { background: var(--accent-active); }
QLineEdit:focus              { border: 1px solid var(--accent); }
QFrame#sourceSlot, QFrame#targetSlot { background: var(--bg); border: 1px solid var(--border); border-radius: var(--radius-sm); }
QFrame#sourceSlot[dragOver="true"], QFrame#targetSlot[dragOver="true"] { border: 1px dashed var(--accent); }
QLabel#metricValue           { color: var(--fg); font: var(--text-lg) var(--font-mono); }
QLabel#metricPass            { color: var(--success); }
QLabel#metricFail            { color: var(--danger); }
QSplitter::handle            { background: var(--border); width: var(--splitter-width); }
```

- 叠加视图红/绿只取 `var(--axis-x)` / `var(--axis-y)`，不新造颜色（与坐标轴同源，语义一致）。
- 变换矩阵、RMSE/RRE/RTE 一律 `var(--font-mono)` + `var(--text-xs)`。
- 图标：`QIcon(":/icons/lucide/crosshair.svg")`、`QIcon(":/icons/lucide/blend.svg")`，尺寸 `--icon-button`。
- 动效只取 `var(--motion-fast)` / `var(--motion-base)`；reduced-motion 置 0ms。
- **禁止**：裸 hex、emoji 图标、紫粉渐变、彩色左边框、空洞占位文案、静默尺度转换（必须明示）。
