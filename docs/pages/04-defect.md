# 页面提示词：缺陷检测页签（Defect Ribbon Tab）

> 权威依据：`docs/SPEC.md` v1.0 §2 F7 / §5.3 算法 ID / §7 页面 / §8 Token / §9 AC-07/08/10/13/15；`docs/UIUX.md` v1.2 §5/§6.4/§6.5/§6.6/§7.1/§9.1。
> 主题：Dark-only。实现栈：Qt 6.5.3 + SARibbon + QOpenGLWidget + 自研 GLSL。
> **Token 前置**：所有颜色/字体/间距/尺寸/动效引用 `design-system/design-tokens.json` 与 `design-tokens.css` 变量；页面代码与 QSS 禁止裸色值。
> **许可证硬约束**：PointCleanNet（CC BY-NC）、PointCore（无 LICENSE）不得进入 MVP 及任何构建（SPEC §10）；本页仅 PointNet++（自有实现）+ 法向异常基线。

---

## 1. 四区布局中的位置

```
┌─────────────────────────────────────────────────────────────────────┐
│ Ribbon 页签栏 [文件][点云去噪][点云配准][缺陷检测*]                   │
├─────────────────────────────────────────────────────────────────────┤
│ Ribbon: [算法选择][参数配置][推理后端][执行][评估][缺陷高亮]          │
├──────────┬──────────────────────────────────────┬───────────────────┤
│ DB Tree  │ 中央视口：逐点类别着色 + 缺陷高亮     │ 属性/参数面板      │
│ 280px    │ 色卡 60px（置信度 turbo）            │ 320px             │
│          │ 缺陷类别列表（选中联动视口高亮）      │ L1/L2/L3 结果层   │
├──────────┴──────────────────────────────────────┴───────────────────┤
│ Console + 状态栏（后端/进度/GPU/FPS）                                │
└─────────────────────────────────────────────────────────────────────┘
```

- 本页默认单视口（检测结果为逐点类别标量场，前后对比可用双视口切换）。
- 缺陷类别列表置于右属性面板 L3 证据层，行 hover 高亮 `var(--selection-bg)`，选中联动视口对应点高亮。

---

## 2. 控件清单

### 2.1 algo_id 映射（SPEC §5.3；`pcdv_list_algorithms()` 导出，UI 不预设）

| UI 显示名 | algo_id | 类型 | DLL |
|---|---|---|---|
| PointNet++ 有监督语义分割 | `defect.pointnet2-seg` | SOTA（自有实现，无第三方 license 风险） | `pcdv_defect.dll` |
| 法向量异常检测 | `defect.normal-anomaly` | 经典基线 | `pcdv_defect.dll` |

- MVP 每方向 1 SOTA + 1 基线；参数表单由 `pcdv_param_schema(algo_id)` 动态生成。
- **不得在 UI 文案出现 PointCore / PointCleanNet**（许可证排除，SPEC §10）。

### 2.2 Ribbon Panel 组

| Panel 组 | 控件 | 图标语义（Lucide / 尺寸） | Token |
|---|---|---|---|
| 算法选择 | 算法下拉（PointNet++ / 法向异常）、说明 tooltip | `wand-sparkles`/32 | 下拉 `var(--surface)` + `var(--border)` |
| 参数配置 | 上下文表单：体素大小、类别数（OK/凹坑/划痕/气泡…可编辑）、置信度阈值、最小缺陷面积 | `sliders-horizontal`/20 | 输入框 focus `var(--accent)` |
| 推理后端 | 后端 4 选 1：ort/torch/trt/open3d（§6.6，全局） | `cpu`/16 + 就绪状态点 | 就绪 `var(--success)` / 未就绪 `var(--warn)` |
| 执行 | 「缺陷推理」主按钮（唯一 accent 实色）、「训练此算法」次按钮（P1）、中止 | `play`/20、`octagon-x`/16 | `var(--accent)` / `var(--accent-on)` |
| 评估 | 每类召回率/误检率、有 GT 附 AUROC 指标卡 | `chart-no-axes-combined`/20 | 数值 `var(--text-lg)` mono；越界 `var(--danger)` |
| 缺陷高亮 | 「缺陷高亮显示」开关；缺陷类别列表（选中联动视口） | `scan-search`/20、`tags`/20、`hash`/20 | 开关 checked `var(--selection-bg)` + `var(--accent)` |

---

## 3. 状态与交互

### 3.1 执行流程（AC-07 / AC-10 / AC-08）

| 阶段 | UI 表现 | Token |
|---|---|---|
| 前置校验 | 未选算法 / 缺模型 / 后端未就绪 → 执行 disabled + `danger` 文字 | `var(--danger)` |
| Loading | 主按钮 spinner + 「检测中 42%」；状态栏进度同步；「中止」可用 | 进度 `var(--accent)` |
| Success | 输出逐点类别标量场（`out_labels`）；视口分类着色；L1/L2/L3 填充；DB Tree「结果」分组新增实体 | 达标 `var(--success)`，超标 `var(--danger)` |
| Error | Console 语义化 DLL 状态 + 重试；不暴露技术堆栈 | `var(--danger)` |
| CPU 回退 | 无 CUDA 走 CPU EP，状态栏显示设备=CPU + WARN（AC-11） | `var(--warn)` |

### 3.2 异步中止（AC-10）

- 长任务期间 Esc 或点「中止」→ `CancellationToken` → DLL 分块边界返回 ABORTED，**≤2s UI 不冻结**。
- 中止后按钮复位、进度清空、部分结果不入库、Console WARN「已中止」；工作线程 queued signal 回 UI。

### 3.3 后端就绪灯（AC-08）

- 只依赖 `InferenceManager::backend_status()` 的 `BackendStatus`，UI 不硬编码探测；ready→`var(--success)`、未就绪→`var(--warn)` 灰化。
- 切换后端即时更新状态栏（`var(--motion-fast)`）；不支持则该算法执行 disabled + `danger` 提示；不可用走回退链 + Console WARN。

### 3.4 着色与高亮（AC-13 / AC-15）

| 元素 | 规范 | Token |
|---|---|---|
| 分类着色 | 逐点类别用定性色板（分类着色，8 类循环，深底可辨），由 LUT 生成 | LUT 纹理（非 QSS） |
| 置信度热力 | turbo 色带（高对比快速定位），色卡贴视口右缘显示数值范围 + 单位 | LUT 纹理；色卡边 `var(--border)` |
| 缺陷高亮 | 开关打开 → 缺陷点按类别着色，阈值超标区用 `var(--defect-ng)` 红色标记 | `var(--defect-ng)`；合格 `var(--defect-ok)` |
| 缺陷点脉冲 | 800ms 循环脉冲——**功能性动效**（承载「哪里有缺陷」信息），非装饰 | `var(--motion-defect-pulse)` |
| NaN 标量 | NaN/越界点显示中灰，不显示异常色（AC-13） | `var(--nan-point)` |

- 色卡与 3D 点颜色共用同一 LUT 数组（单一数据源，架构 `ColorMapLut`）。
- 视口内只有数据色 + 三色坐标轴是彩色；UI 装饰色一律中性灰，避免与色带语义冲突。

### 3.5 结果面板三层（§6.5）

| 层 | 内容 | Token |
|---|---|---|
| L1 结论 | 合格/不合格徽章 + 一句话结论 + 后端/设备元数据行 | 徽章 `var(--success)` / `var(--danger)`；元数据 `var(--muted)` |
| L2 指标 | **每类召回率 / 误检率**；有 GT 附 **AUROC** | 数值 `var(--text-lg)` mono；越界 `var(--danger)` |
| L3 证据 | 视口逐点类别着色 + 缺陷类别列表（选中联动视口高亮） | 列表行 hover `var(--selection-bg)`；选中 `var(--accent)` 边框 |

- GT 存在 → L1 标注「与 GT 比对」并附 AUROC；无 GT → 标注「无 GT，仅自评估」，不显示 AUROC。
- 5 态：Loading 骨架指标块 / Empty「尚无推理结果，点击执行」/ Error 原因 + 重试 / Populated 三层 / Edge 类别过多折叠「其他」。

---

## 4. Token 引用方式

```qss
QPushButton#primary          { background: var(--accent); color: var(--accent-on); border-radius: var(--radius-md); }
QPushButton#primary:hover    { background: var(--accent-hover); }
QPushButton#primary:pressed  { background: var(--accent-active); }
QCheckBox#defectHighlight:checked { color: var(--accent); }
QLabel#metricValue           { color: var(--fg); font: var(--text-lg) var(--font-mono); }
QLabel#metricPass            { color: var(--success); }
QLabel#metricFail            { color: var(--danger); }
QTreeWidget#defectClasses::item:hover { background: var(--selection-bg); }
QTreeWidget#defectClasses::item:selected { border: 1px solid var(--accent); }
```

- 图标：`QIcon(":/icons/lucide/scan-search.svg")`、`QIcon(":/icons/lucide/tags.svg")`、`QIcon(":/icons/lucide/hash.svg")`，尺寸 `--icon-button`。
- 类别名、指标数值、点数一律 `var(--font-mono)` 或 `var(--text-xs)`。
- 动效只取 `var(--motion-fast)` / `var(--motion-base)` / `var(--motion-defect-pulse)`；reduced-motion 时 ThemeManager 置 0ms（缺陷脉冲保留，因其承载信息）。
- **禁止**：裸 hex、emoji 图标、紫粉渐变、彩色左边框、空洞占位文案、PointCore/PointCleanNet 字样、写死算法名做逻辑判断（一律用 algo_id）。
