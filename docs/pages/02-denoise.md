# 页面提示词：点云去噪页签（Denoise Ribbon Tab）

> 权威依据：`docs/SPEC.md` v1.0 §2 F5 / §5.3 算法 ID / §7 页面 / §8 Token / §9 AC-04/08/10/11/13/14；`docs/UIUX.md` v1.2 §5/§6.2/§6.5/§6.6/§9.1。
> 主题：Dark-only，**双视口默认布局**。实现栈：Qt 6.5.3 + SARibbon + QOpenGLWidget + 自研 GLSL。
> **Token 前置**：所有颜色/字体/间距/尺寸/动效引用 `design-system/design-tokens.json` 与 `design-tokens.css` 变量；页面代码与 QSS 禁止裸色值。

---

## 1. 四区布局中的位置

```
┌─────────────────────────────────────────────────────────────────────┐
│ Ribbon 页签栏 [文件][点云去噪*][点云配准][缺陷检测]                   │
├─────────────────────────────────────────────────────────────────────┤
│ Ribbon: [算法选择][数据准备][参数配置][推理后端][执行][评估]          │
├──────────┬──────────────────────────────────────┬───────────────────┤
│ DB Tree  │ 视口1：原始含噪点云 │ 视口2：去噪结果 │ 属性/参数面板      │
│ 280px    │ ←──── 分割条 4px，相机同步 ────→     │ 320px             │
│          │ 色卡 60px（残差色带 coolwarm）        │ L1/L2/L3 结果层   │
├──────────┴──────────────────────────────────────┴───────────────────┤
│ Console（WARN/ERROR 分级）+ 状态栏（后端/进度/GPU/FPS）              │
└─────────────────────────────────────────────────────────────────────┘
```

- 分屏为本页**默认布局**：左原始、右结果，中间分割条 `var(--splitter-width)`，相机默认同步（可断开）。
- 左 DB Tree 与右属性面板宽同全局 Token（`--db-tree-width` / `--property-panel-width`）。

---

## 2. 控件清单

### 2.1 algo_id 映射（SPEC §5.3；由 `pcdv_list_algorithms()` 导出，UI 不预设）

| UI 显示名 | algo_id | 类型 | DLL |
|---|---|---|---|
| DMR-Denoise | `denoise.dmrdenoise` | SOTA（MIT） | `pcdv_denoise.dll` |
| 统计离群点移除 SOR | `denoise.sor` | 经典基线 | `pcdv_denoise.dll` |

- 下拉**只展示当前方向 1 个 SOTA + 1 个经典基线**（MVP 收敛）；选择后由 `pcdv_param_schema(algo_id)` 动态生成参数表单，不手写死字段。
- UI 逻辑/日志/报告用 algo_id；显示名来自元信息 JSON（架构 §4.3），不另造别名。

### 2.2 Ribbon Panel 组

| Panel 组 | 控件 | 图标语义（Lucide / 尺寸） | Token |
|---|---|---|---|
| 算法选择 | 算法下拉（DMR-Denoise / SOR）、算法说明 tooltip（一句话 + 出处） | `wand-sparkles`/32 | 下拉 `var(--surface)` + `var(--border)` |
| 数据准备 | 训练集选择、合成噪声参数（高斯 σ / 离群率）、验证集划分 | `folder-open`/20 | 字段标签 `var(--fg-2)` `--text-xs` |
| 参数配置 | 上下文动态表单（邻域半径、批大小、迭代次数、后处理阈值等，依 schema） | `sliders-horizontal`/20 | 输入框 `var(--bg)` + 1px `var(--border)`；focus `var(--accent)` |
| 推理后端 | 后端下拉 4 选 1：ort/torch/trt/open3d（见 §6.6，全局生效） | `cpu`/16 + 就绪状态点 8px | 就绪 `var(--success)` / 未就绪 `var(--warn)` 灰化 |
| 执行 | 「去噪推理」主按钮（全 Ribbon 唯一 accent 实色）、「训练此算法」次按钮（P1） | `play`/20 | `var(--accent)` / `var(--accent-on)`；hover `var(--accent-hover)` |
| 评估 | Chamfer / P2P MSE / 点数变化指标卡、「生成对比视图」 | `chart-no-axes-combined`/20、`columns-2`/20 | 数值 `var(--text-lg)` mono，标签 `var(--text-xs)` `var(--muted)` |

---

## 3. 状态与交互

### 3.1 执行流程（AC-04 / AC-10 / AC-11 / AC-14）

| 阶段 | UI 表现 | Token |
|---|---|---|
| 前置校验 | 未选算法 / 缺模型 / 后端未就绪 → 执行按钮 disabled，旁侧 `danger` 文字说明原因 | `var(--danger)` |
| Loading | 主按钮转 spinner + 「推理中 42%」；状态栏进度同步；提供「中止」按钮 | spinner `loader`/16；进度 `var(--accent)` |
| ChunkedRunner | 分块执行（Morton 序 ≤250k/块）；剩余显存 <2GB 自动减半 BLOCK（AC-14），Console `warn` 记录 | `var(--warn)` |
| Success | 结果点云入 DB Tree「结果」分组；视口 2 显示去噪结果；L1/L2/L3 指标面板填充 | 达标数值 `var(--success)`，超标 `var(--danger)` |
| Error | Console 记录 DLL 返回状态（BACKEND_UNAVAILABLE / EXEC_FAILED / NO_MODEL 等）语义化文案 + 重试 | `var(--danger)` |
| CPU 回退 | 无 CUDA 机器走 CPU EP，状态栏后端段显示设备=CPU，Console WARN 明示（AC-11） | `var(--warn)` |

### 3.2 异步中止（AC-10）

- 长推理任务期间按 **Esc** 或点「中止」→ `CancellationToken` 置位 → DLL 在分块边界返回 ABORTED，**≤2s 且 UI 不冻结**。
- 中止后：主按钮恢复默认态；状态栏进度段清空；已产生的部分结果不入库（避免半成品污染评估）；Console `warn` 记录「已中止」。
- 实现要点：工作线程（QThread / QtConcurrent）+ queued signal 回 UI，禁止阻塞 GUI 线程。

### 3.3 后端就绪灯（AC-08）

- 就绪状态只依赖 `InferenceManager::backend_status()` 返回的 `BackendStatus{id,ready,reason,device,modelFilePresent,engineFilePresent,cudaAvailable}`，UI 不硬编码探测。
- 切后端 → 状态栏后端段即时更新（`var(--motion-fast)`）；当前算法不支持所选后端 → 下拉旁 `danger` 文字 + 执行 disabled。
- 后端不可用走回退链 + Console WARN（不崩溃）；ORT TRT EP fallback 以 `ORT_LOG_SEVERITY_LEVEL=0` 记录，保证可复现。

### 3.4 结果面板三层（§6.5，MVP 单 SOTA 简化）

| 层 | 内容 | Token |
|---|---|---|
| L1 结论 | 合格/不合格徽章 + 一句话结论（含后端/设备元数据行，保证可复现） | 徽章 `var(--success)` / `var(--danger)`；元数据 `var(--muted)` `--text-xs` |
| L2 指标 | 3-4 核心指标 2 列网格：**Chamfer / P2P MSE / 点数变化** | 数值 `var(--text-lg)` mono；越界染 `var(--danger)`（不写彩色左边框） |
| L3 证据 | 左右双视口 before/after + 残差热力图（coolwarm LUT）+ 色卡 | 色卡与点色共用同一 LUT（单一数据源） |

- GT 存在 → L1 标注「与 GT 比对」；无 GT → 标注「无 GT，仅自评估」，避免误读。
- 阈值显示格式 `Chamfer 0.0231 / ≤0.0500`，达标 success、越界 danger。
- 5 态：Loading 骨架指标块 / Empty「尚无推理结果，点击执行」/ Error 原因 + 重试 / Populated 三层 / Edge 超长名截断。

### 3.5 NaN 标量（AC-13）

- 残差/标量场中 NaN 或越界点显示中灰 `var(--nan-point)`，不显示异常色；色卡越界区用 `var(--meta)` 标注。

---

## 4. Token 引用方式

```qss
QPushButton#primary          { background: var(--accent); color: var(--accent-on); border-radius: var(--radius-md); }
QPushButton#primary:hover    { background: var(--accent-hover); }
QPushButton#primary:pressed  { background: var(--accent-active); }
QPushButton#primary:disabled { background: var(--surface); color: var(--meta); }
QProgressBar::chunk          { background: var(--accent); }
QLineEdit:focus              { border: 1px solid var(--accent); }
QGroupBox                    { color: var(--fg-2); font: var(--weight-medium) var(--text-sm) var(--font-display); }
QLabel#metricValue           { color: var(--fg); font: var(--text-lg) var(--font-mono); }
QLabel#metricPass            { color: var(--success); }
QLabel#metricFail            { color: var(--danger); }
QSplitter::handle            { background: var(--border); width: var(--splitter-width); }
```

- 图标：`QIcon(":/icons/lucide/play.svg")`、`QIcon(":/icons/lucide/wand-sparkles.svg")`，尺寸取 `--icon-button` / `--icon-ribbon-lg`。
- 指标数值、点数、坐标一律 `var(--font-mono)`，保证跳动时小数点/千分位对齐。
- 动效只取 `var(--motion-fast)` / `var(--motion-base)`；reduced-motion 时置 0ms。
- **禁止**：裸 hex、emoji 图标、紫粉渐变、彩色左边框、空洞占位文案、写死算法名做逻辑判断（一律用 algo_id）。
