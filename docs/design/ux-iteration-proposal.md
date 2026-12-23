# CloudSentry 交互升级设计提案（UIUX 第 2 轮）

> 设计师：颜好看 | 日期：2026-12-23 | 状态：方向裁决 + 可实施规格
> 依据：`docs/UIUX.md`（本轮已同步 §6.1 / §6.5.1 / §9.1 / §13）、`docs/SPEC.md` §8 设计 Token、`docs/ARCHITECTURE.md` §4.4 metrics_json、`docs/research/desktop-ai-tooling-benchmark.md`、`reports/raw/*.png`（28 张现网截图）、`app/*.cpp` 现网实现。
> 设计寄存器：**Product**（工具型工业软件，标杆"赢得熟悉感"）。三轴继承：**Variance=3 / Motion=2 / Density=6**。
> 本轮硬约束（架构 / PM 已定稿，全部遵守）：
> 1. **图标零新增**：探针 `design.icon_style` 断言库内恰好 official=42 / extended=4。新增 UI 只用这 7 个既有名：`history`、`chart-no-axes-combined`、`list-tree`、`play`、`circle-check`、`circle-x`、`octagon-x`。
> 2. **颜色零新增**：只引用既有 Token；Token 改动必须 `app/resources` 与 `design-system` **四份镜像逐字节一致**。
> 3. **Agent = 批处理编排者**（预设文件 + 样本目录 + 报告目录 + `pcdv_cli` 回放，产物落盘可审计），不是"替用户点鼠标"；运行中实时接管列 P1 不做。
> 4. **`--uitest` 19 项断言不新增**：新 UI 的自动断言**全部由 `--probe` 承担** → 每个新控件必须有稳定 `objectName` 与可断言状态。
> 5. Agent 面板按钮 objectName **不得用 `floatTool` / `segmented`**（`--uitest` 会按这两个名字枚举控件）。

---

## 0. 本轮要解决的 5 个空洞

| # | 空洞 | 现状证据 | 落点 |
|---|---|---|---|
| 1 | 无运行历史 / 无结果对比 | 每次推理只在 DB Tree 多一个"结果"实体，历史只留在导出 CSV | §2 运行历史 Dock + 运行对比对话框 |
| 2 | 无命令面板 | Ribbon 各页签动作都登记在 `RibbonSetup::m_actions`，但全局快捷键只有 `1–5 / F / G / Esc / Ctrl+`` | §4 命令面板（Ctrl+K，图标 `list-tree`） |
| 3 | 指标面板层级崩坏 + 数值被裁 | `denoise_04_sor_gt.png`：右栏 `0.0243828` / `0.962567rat…` 贴边裁切；key 与阈值拼成 `chamfer / 50 ≤`；70–80 字口径说明压在结论卡里 | §3 四层重排 + 溢出修复；§3.6 评测明细卡 |
| 4 | 智能助手无反馈、无编排 | 未识别只在状态栏闪 hint；命中后直接执行，无步骤、无中止、无产物清单 | §5 指令回执 + Agent Dock（Plan/Act） |
| 5 | 空 / 错 / 加载 / 快捷键提示不统一 | `showError()` 只有原因、无重试 | §6 |

---

## 1. 容器决策：两个新 Dock + 一个非模态对话框（不动 Console）

按架构定稿，**Console Dock 保持原样（不页签化）**，新增两个默认隐藏的 Dock 与一个对话框；入口挂在文件页签新增的第 5 个 Panel「记录」。

```
主窗口
├─ Ribbon（五页签不变）
│   └─ 文件页签 Panel：导入 / 导出 / 深度图显示 / 智能助手 / ★记录（新增）
│        └─ 记录：[运行历史 history]  [运行对比 chart-no-axes-combined]   ← 两个 large action
├─ 数据树（280px，不变）
├─ 视口（不变）
├─ 右栏（320px）：属性 /（属性+算法参数+★指标面板四层）
├─ 底部 Dock 区：Console（不变，独立）｜ ★运行历史 Dock（独立底部 Dock，默认 hide()，不 tabify）
├─ ★Agent Dock（默认隐藏）
└─ 状态栏（不变）

★ 运行对比 — 非模态 QDialog（可同时看视口）
★ 完整混淆矩阵 — 非模态 QDialog（类目 >4 时由评测明细卡唤起）
```

| 新容器 | 类型 | 默认 | 显示方式 | 尺寸 Token |
|---|---|---|---|---|
| 运行历史 | `QDockWidget#runHistoryDock` | 隐藏（`hide()`） | **独立底部 Dock**（架构已定，**不做 `tabifyDockWidget`**）；仅由三种入口点亮：文件页签 Panel「记录」的 `record.history` large action、命令面板 `view.history`、指标面板「与上次对比」 | 新增 `layout.runHistoryPanelHeight: 320px` |
| Agent | `QDockWidget#agentDock` | 隐藏（`hide()`） | 命令面板 `Tab` → 「编排」提交 / 任务入口 | 新增 `layout.agentPanelHeight: 320px` |
| 运行对比 | 非模态 `QDialog#compareDialog` | 隐藏 | 历史行勾选 2 条 → 「对比」/ 文件页签「运行对比」/ 指标面板「与上次对比」 | 新增 `layout.compareDialogWidth: 720px`、`layout.compareDialogHeight: 480px` |
| 命令面板 | 无边框 `QDialog#paletteFrame`（`Qt::Popup`） | 隐藏 | `Ctrl+K` / `Ctrl+Shift+P` | 新增 `layout.commandPaletteWidth: 560px`、`layout.commandPaletteMaxRows: 8` |

**新增 Token（6 个，全是布局值，零颜色；名称已由架构定稿，不许再改名）**，四处镜像同改（`app/resources/design-tokens.json`、`design-system/design-tokens.json`、两份 `design-tokens.css`）：
`layout.runHistoryPanelHeight` = `320px`、`layout.agentPanelHeight` = `320px`、`layout.compareDialogWidth` = `720px`、`layout.compareDialogHeight` = `480px`、`layout.commandPaletteWidth` = `560px`、`layout.commandPaletteMaxRows` = `8`（**计数型，不写 `8px`**——前端用它乘行高算 max-height）。
改完必须重跑 `--probe`，确认既有 `design.tokens` 步仍 PASS（要求 JSON 两处逐字节一致、CSS 两处逐字节一致、8 个关键 token 运行时命中）。

**Dock 标题与关闭**：`QDockWidget` 标题「运行历史」「Agent（批处理编排）」；`setFeatures(QDockWidget::DockWidgetClosable | DockWidgetMovable)`，不加浮动按钮（避免第二套窗口壳）。标题栏 QSS 沿用现有 `QDockWidget::title` 规则，不新增样式。

> **架构决定（不再是备选）**：不用 `tabifyDockWidget(consoleDock, runHistoryDock)`——Console 的固定高度折叠逻辑与页签共用区域会互相抢高度约束（收敛成本 > 收益），且 tabify 会把「记录」与「控制台」并成一个心智入口，与文件页签第 5 个 Panel「记录」的语义不符。
> 落地：`runHistoryDock` 独立底部、初始 `hide()`、显示时设 `layout.runHistoryPanelHeight`；`consoleDock` 的 objectName / 折叠高度 / `Ctrl+`` 快捷键与折叠行为**一个字节都不动**。
> **探针纪律**：新 step 只**追加**到既有 `shell` 模块（不重排既有步骤序号）；截图前显式 `show()` + `raise()` + 给内容 320px 高，不靠默认布局猜尺寸。

---

## 2. 运行历史 Dock + 运行对比对话框（P0）

### 2.1 借鉴来源

| 来源 | 借什么 | 不借什么 |
|---|---|---|
| **CloudCompare** | 「结果即实体」（每次运算 → DB Tree 子实体，父→子挂接）；结论同时落 Console | 它没有 run 概念，历史只是树里平铺实体，不可比较 |
| **FiftyOne Model Evaluation 面板** | Runs 列表 + 每 run 汇总 + **选两个 run 给差异**（对比才是结论）+ 差异可下钻 | 六分类需实例级匹配数据（本轮数据未就位，见 §2.5） |
| **Rerun Viewer** | 记录的**表格视角**：一行一 run、可按列排序；选中项决定侧面板内容 | Blueprint 概念（对工业验证台过重） |

### 2.2 数据模型（UI 侧最小事实源，字段对齐 PM 的 run manifest）

新增 `app/RunHistoryStore.{h,cpp}`（QObject 单例，同 `ThemeTokens::instance()` 风格 → **不改任何 Controller 构造签名**）：

```cpp
struct RunRecord {
    QString runId;        // 单次运行：yyyyMMdd-HHmmss-<seq>；与 CSV 的 session 级 run_id 区分，另存 sessionId
    QString sessionId;
    QString timestamp;    // ISO local
    QString algoId;       // metrics_json.algorithm_id
    QString algoName;     // ProviderRegistry 的 name（取不到则显示 algoId）
    QString backend;      // metrics_json.device.backend
    QString deviceName;   // metrics_json.device.name
    QString inputName;    // metrics_json.data.input（缺则用 SceneEntity::name）
    QString status;       // 执行状态："done" | "error" | "aborted"
    QString verdict;      // run 级结论："" | "pass(合格)" | "fail(不合格)" | "unknown(已出结果)"
    QString verdictReason;// unknown 时的一行原因（见 §2.3）
    bool hasGt = false;
    bool fallback = false;
    QString fallbackReason;
    double elapsedMs = 0;
    QString metricsJson;  // metrics_json 原文快照
    QString errorText;
};
```

* **结论词只三个**：`合格`（pass）/ `不合格`（fail）/ `已出结果`（unknown）。**`unknown` 必须带原因**，三类原因文案（PM 已锁，按此写）：
  * `无 GT 通道（未绑定参考标签）`
  * `缺少判定指标：<缺的指标名，点出轴>（尚未配置 <缺的 key>）`——例：`缺少判定指标：aabb_y_dev、aabb_z_dev（尚未配置 nominal_y / nominal_z）`。**不得写成笼统的「指标缺失」**
  * `未配置验收规则（仅报告）`
* **measure 家族措辞（写死）**：
  * `measure.dimensions` 未配名义尺寸/公差 → 只写「未配置名义尺寸与公差，仅出测量值」，**不得出现合格/不合格徽标**。
  * `measure.primitive-seg` 本 MVP 无验收规则 → 只出测量值（扁平度 / 基元计数等），**不得出现合格/不合格徽标**。
* **结论徽标 tooltip 必须写全**（家族 + 参与判定的指标与阈值 + 阈值来源），例：
  * `结论判定：defect 家族 · 必达 precision ≥ 0.80、recall ≥ 0.85、f1 ≥ 0.80 · 来源：默认阈值`
  * `结论判定：register 家族 · 必达 rmse ≤ 5.0 mm · 来源：默认阈值（尺度相关，量级不同请用预设覆盖）`
  * `结论判定：measure.dimensions · 按 AABB 公差带判定（无固定阈值数值）· 来源：公差带`
  * 有预设覆盖时：`来源：预设覆盖（rmse ≤ 0.5 mm）+ 默认（precision ≥ 0.80）`
  > 这条 tooltip 也是 register 默认阈值兜底的关键——缺了会被当成算法缺陷报障。
* **执行状态与结论分开**：`error` / `aborted` 属执行状态，**不写成"失败"结论**。
* 落盘：`out/runs/run_history.jsonl`（与 `out/reports/` 同目录约定，append-only），单行 `{"schema":"pcdv.run/1", ...}`。上限：内存 50 条、文件 200 行（超裁最旧）。
* 读取：`MainWindow` 构造尾部 `RunHistoryStore::instance().load()`；文件缺失/半行损坏 → 忽略并只记 Console WARN，不弹窗。
* 写入：`AlgorithmPageController::onFinished` 两处 —— 成功分支在 `m_metrics->showResult(...)` 之后 append；失败分支 append `status="error", errorText=message`（**失败也进历史**）。中止由 `abort()` 路径 append `status="aborted"`。
* 所有字段都能从 `metrics_json` 反解（`algorithm_id` / `params` / `device` / `data` / `metrics[]`，见 ARCHITECTURE §4.4），不给 Controller 加参数。
* 预留：manifest 落地后改为读 `out/runs/<run_id>/manifest.json`，Store 作为适配层，UI 不动。

### 2.3 运行历史 Dock 结构（`app/RunHistoryPanel.{h,cpp}`，新文件）

```
┌ 运行历史 ───────────────────────────────────────────────────────────────────┐
│ [算法 ▾] [后端 ▾] [仅当前输入 ☐]        [对比]（需勾 2 条，否则禁用）   [清空] │  ← 工具条 28px
├──┬────────┬────────────────┬─────────┬───────────────┬────────┬──────────┬──────────┤
│☐ │ 时间    │ 算法            │ 后端     │ 输入           │ 状态   │ 结论      │ 主指标     │
│☐ │14:47:07│ denoise.sor    │ ort/cpu │ flange_pipe   │ 完成   │ 合格      │ chamfer 0.0244│
│☑A│14:46:12│ denoise.sor    │ ort/cpu │ flange_pipe   │ 完成   │ 合格      │ chamfer 0.0281│
│☐ │14:41:30│ denoise.dmr    │ ort/gpu │ flange_pipe   │ 完成   │ 已出结果* │ chamfer 0.0244│
│☐ │14:38:02│ defect.pointnet2│ ort/gpu│ weld_seam     │ 已失败 │ —         │ —             │
└──┴────────┴────────────────┴─────────┴───────────────┴────────┴──────────┴──────────┘
   列头 id：col_time / col_algo / col_backend / col_input / col_status / col_verdict / col_metric
   * 「已出结果」行 tooltip = 结论判定 tooltip（家族 + 指标阈值 + 来源）或 unknown 原因之一（见 §2.2）
```

* **列（已定稿 7 列，顺序不许变）**：选择框 / 时间(mono) / 算法 / 后端 / 输入 / 状态 / **结论** / 主指标（mono，取 metrics 首项 `key value`）。列头 id 固定：`col_time` / `col_algo` / `col_backend` / `col_input` / `col_status` / `col_verdict` / `col_metric`（**不叫「列 6 / 列 7」**）。
  * 「结论」列词表**锁死三词**：`合格` / `不合格` / `已出结果`——与 `MetricsPanel` 徽标词完全同源，**不得出现「通过 / 达标 / PASS」**。`verdict.result == unknown` → 显示 `已出结果` 且 tooltip 给三类 unknown 原因；`status != succeeded` 的行 → 结论列显示 `—`。
  * **不做**「状态列内拼 `完成 · 合格`」：两个维度要能分别过滤（后续要按结论筛），拼一列还得重排。
* 默认按时间倒序；点表头切排序（`setSortingEnabled(true)`，数值列把 double 放 `Qt::UserRole`，保证按数排不按串排）。
* **状态列用文字**：`完成` / `已失败` / `已中止`（不靠色点）；**结论列用文字**：`合格`/`不合格`/`已出结果`，只有文字着色（success / danger / muted）。
* 筛选 4 控件（算法 combo、后端 combo、仅当前输入、清空）≤ 认知负荷上限；「对比」按钮在勾满 2 条前置灰。
* 空态 `runEmptyHint`：「尚无运行记录 / 在任一算法页签执行一次推理后，这里会留下可对比的记录」。
* 选中行 → 该 run 的结果实体在 DB Tree 选中（顺手复用现有联动）。

### 2.4 运行对比对话框（`app/CompareDialog.{h,cpp}`，新文件，非模态）

```
┌ 运行对比 ───────────────────────────────────────────────────────────────────┐
│ ┌ A ────────────────────────┐  [⇄ 交换]  ┌ B ─────────────────────────┐    │
│ │ 14:46:12 · denoise.sor     │            │ 14:47:07 · denoise.sor      │    │
│ │ ort/cpu · flange_pipe      │            │ ort/cpu · flange_pipe       │    │
│ │ 合格 · GT 有               │            │ 合格 · GT 有                │    │
│ └───────────────────────────┘            └─────────────────────────────┘    │
│  [结果一致（抽样） history]  ← 徽标三态之一，见 §2.7 与 tooltip               │
├──────────────┬────────────────┬────────────────┬──────────────────────────────┤
│ 指标          │ A              │ B              │ Δ                            │
│ chamfer      │ 0.02812        │ 0.02438        │ -0.00374  改善 · -13.3%      │
│ p2p_mse      │ 0.00102        │ 0.00118        │ +0.00016  退化 · +15.7%      │
│ point_ratio  │ 0.99497        │ 0.99497        │ 0         未变                │
│ elapsed_ms   │ 1310           │ 1280           │ -30       参考（不判好坏）     │
├──────────────┴────────────────┴────────────────┴──────────────────────────────┤
│ 摘要：6 项 · 改善 3 · 退化 1 · 未变 1 · 参考 1                                 │
│ [实例级差异（六分类）区块 → 无数据则空态，不显示 0 占位]                        │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                       [导出对比 CSV（P2）] [关闭] │
└─────────────────────────────────────────────────────────────────────────────┘
```

Δ 判定（**诚实优先，不虚构判据**）：
1. 两侧都有阈值 → 用 `higherIsBetter` 判方向；**跨阈值翻转单独加重**（旁注「跨阈值」：A 合格 → B 超标 = 退化）。
2. 任一侧 `passState == -1`（报告值，如 `elapsed_ms`）→ 只给数值差，标 `参考`，**不判好坏**。
3. 任一侧 `verdict == 已出结果` → 表顶一行提示（warn 语义）：「一侧无判定条件（A: 已出结果 / B: 合格），Δ 仅作参考」，并原样带出该侧 unknown 原因文案（§2.2 三类之一）。
4. 输入不同（`inputName` 不同）→ 提示「两侧输入不同（A: X / B: Y），数值不可直接比较」。
5. 算法不同 → 提示「跨算法对比，仅作参考」。**允许比，但必须标注**。
6. **Δ 只染数值文字**：改善 = 正语义（success）、退化 = 负语义（danger）、未变/参考 = 中性（muted）。**不铺底色、不加左边框**。

公开 getter（`--probe` 直接断言，不依赖鼠标）：`void setPair(const RunRecord& a, const RunRecord& b)`、`QStringList deltaRows() const`、`QString summaryText() const`、`QString badgeText() const`、`QString badgeTooltip() const`、`QString warnText() const`。

### 2.5 实例级六分类（P1，数据依赖；本轮只落容器与空态）

```
┌ 实例级差异 ─────────────────────────────────────────────────────────────────┐
│ [hithit 42] [hitmiss 3] [misshit 5] [missmiss 1] [hithit+ 7] [hithit- 2]     │  6 个计数 chip
│ 过滤: [全部|仅 hitmiss|仅 misshit|仅退步]      排序: [IoU 升序 ▾]              │
│ ┌ 实例列表 ────────────────────────────────────────────────────────────────┐  │
│ │ #128  hitmiss  IoU 0.31  GT 孔缘   | 预测 无                            │  │
│ │ #204  hithit-  IoU 0.88  GT 划痕   | 预测 划痕（定位偏移 1.8mm）         │  │
│ └──────────────────────────────────────────────────────────────────────────┘  │
└──────────────────────────────────────────────────────────────────────────────┘
```
* 数据可用性：`out/runs/<run_id>/instances.jsonl` 存在且 `schema=="pcdv.instances/1"` → 渲染；否则 `compareInstanceEmptyHint`：「实例级匹配尚未产出（需要 run manifest v1 落盘逐实例匹配）」。
* 图标：实例列表区块用 `list-tree`；改善类 chip `circle-check`、误报类 `circle-x`、漏检类 `octagon-x`。
* 字段定稿后设计复核一次（避免前端返工）。

### 2.6 「结果一致」徽标三态（历史 / 对比 / 报告 runs 页共用）

| 三态 | 文案（**必须带文字**） | 图标 | 语义 |
|---|---|---|---|
| 严格一致 | `结果一致（严格）` | `circle-check` | 全量哈希一致（≤2M 点） |
| 抽样一致 | `结果一致（抽样）` | `history` | 抽样命中，**不保证未采样区间** |
| 不一致 | `不同` | `circle-x` | 抽样/全量命中差异 |

* **tooltip 固定文案**：「抽样一致不保证未采样区间相同；需要对 ≤2M 点云全量哈希才能严格一致」。
* **文案禁用「等价」**（工业语境会被读成"质量相当/可互换"）；**禁止**把 sampled 写成「可复现保证」，也禁止写「完全一致」。
* **tooltip 分工**（两者并排时不混用）：①「结果一致（抽样/严格）」徽标 = 上句**固定文案**（只讲抽样口径）；②**结论徽标**（`合格`/`不合格`/`已出结果`）= 「结论判定」tooltip，写全 **家族 + 参与判定的指标与阈值 + 阈值来源（默认/预设覆盖/公差带）**，例：`结论判定：defect 家族 · 必达 precision ≥ 0.80、recall ≥ 0.85、f1 ≥ 0.80 · 来源：默认阈值`。
* 位置：对比对话框 A/B 身份条下方一行；历史列表若加该列，**只做 tooltip + 小徽标**，不做独立列（P2）。

### 2.7 Token 对应（只写语义，不写色值）

| 元素 | Token（名称） | 语义 |
|---|---|---|
| 面板底 | `surface` | 二级表面 |
| 表头 | `bSlot.treeHeaderBg`（复用现有 `QHeaderView::section` 规则） | 固定表头 |
| 选中行 | `bSlot.treeSelectionBg` | 与数据树同一选中语言（整行高亮） |
| 行分隔 | `bSlot.borderSoft` | 内部分隔 |
| 主/次/元数据/时间戳 | `fg` / `fg-2` / `muted` / `meta` | 四级前景 |
| 数值 / 状态词 | `font-mono` + `text-xs`，右对齐 | 等宽对齐 |
| 改善 / 退化 / 中性 | `success` / `danger` / `muted` | 仅 Δ 文字 |
| 警示（GT 口径、跨算法、输入不同） | `warn` | 提示行 |
| A/B 身份块 | `surfaceWarm` + `border` 1px + `radius.md` | 无投影（`elevation.flat`） |
| 对话框底 | `bg` + 1px `border` | 与主窗一致，无投影堆叠 |

新增 QSS 选择器（只引用既有 token）：`QTreeWidget#runTable`、`QLabel#deltaBetter` / `#deltaWorse` / `#deltaFlat`、`QFrame#compareIdentityCard`、`QLabel#compareIdentityText`（mono xs）、`QLabel#compareWarn`、`QLabel#consistencyBadge`（文字级，非底色块）、`QDialog#compareDialog`、`QDockWidget#runHistoryDock`。

### 2.8 涉及文件

`app/RunHistoryStore.{h,cpp}`（新）、`app/RunHistoryPanel.{h,cpp}`（新）、`app/CompareDialog.{h,cpp}`（新）、`app/MainWindow.{h,cpp}`（新 Dock + 入口 + 显示逻辑）、`app/RibbonSetup.cpp`（文件页签「记录」Panel 两个 action：`record.history` / `record.compare`）、`app/AlgorithmPageController.cpp`（`onFinished` / `abort` 处 append）、`app/ThemeManager.cpp`、`app/CMakeLists.txt`。

### 2.9 验收（全部 `--probe`）

| step id | 断言 | 载荷 |
|---|---|---|
| `history.append` | 同一会话 `denoise.sor` 以 `std_mul=2.0` 与 `1.0` 各跑一次 → `out/runs/run_history.jsonl` 新增 2 行；末行 `schema=="pcdv.run/1"`；含 `algo_id/status/verdict/metrics`；两行 `run_id` 不同 | 行数、末行 run_id |
| `history.verdict_words` | 跑 `measure.dimensions` 未配公差 → `verdict=="已出结果"` 且 `verdictReason` 含「未配置名义尺寸与公差，仅出测量值」；`measure.primitive-seg` → 同 verdict 且界面无合格/不合格徽标；`verdictReason` 命中三类 unknown 文案之一（点出缺的轴，不出现笼统「指标缺失」）；`verdictTooltip()` 含「结论判定：」与「来源：」 | verdict、reason、tooltip |
| `history.error` | 输入不存在的实体触发失败 → 新增 `status=="error"` 行且 `verdict==""` | 状态 |
| `history.list` | `runHistoryDock->show(); raise();` 后 `runTable->topLevelItemCount()==RunHistoryStore::count()`；勾「仅当前输入」后行数减少且每行 `inputName` 相同 | 行数、筛选后行数 |
| `history.columns` | `runTable->columnCount()==8`（含选择框）；列 id `col_time/col_algo/col_backend/col_input/col_status/col_verdict/col_metric` 与 `headerItem(i)` 一一对应；`col_verdict` 取值 ∈ {`合格`,`不合格`,`已出结果`,`—`}，**不出现 `通过/达标/PASS`** | 列头数组 |
| `history.dock_independent` | `tabifiedDockWidgets(consoleDock)` 不含 `runHistoryDock`；`consoleDock` 高度与 objectName 与改动前一致 | tabify 关系、高度 |
| `history.dock_shown` | 新 step 仅在 `shell` 模块**追加**（既有 step id/顺序不变）；截图前显式 `show()+raise()` 且内容高 == `layout.runHistoryPanelHeight`(320px) | 步骤序号、高度 |
| `history.compare` | `CompareDialog::setPair(...)` → `deltaRows()` 行数 == 指标数（含 elapsed_ms）；`chamfer` 行含「改善」或「退化」；`elapsed_ms` 行含「参考」 | `deltaRows` 前 4 行 |
| `history.compare_warn` | 一侧 `已出结果` / 输入不同 / 算法不同 → `warnText()` 非空且命中对应文案 | 文案 |
| `history.consistency_badge` | 三态之一 → `badgeText()` ∈ {`结果一致（严格）`,`结果一致（抽样）`,`不同`}，且 `badgeTooltip()` == 固定文案；**断言不等于「等价」** | 文案、tooltip |
| `history.empty` | 清空后 `runEmptyHint` 可见且非空、`runTable` 行数 0、`对比` 按钮 disabled | 文案 |
| 截图 | `history_01_list.png`（含 ≥3 条）、`history_02_compare.png`（对比对话框） | — |

---

## 3. 指标面板四层重构（P0）+ 评测明细卡（P1）

### 3.1 现状问题（`reports/raw/denoise_04_sor_gt.png`）

1. **数值被裁**：`metricValue/metricPass/metricFail` 全用 `text-xl`(22px) mono（`ThemeManager.cpp:446-452`），320px 右栏下 `outlier_precision / 0.9 ≥` 的 label 占近半宽 → `0.0243828`、`0.962567rat…` 贴边裁切。
2. **key 与阈值混写**：`MetricsPanel.cpp` 里 `labelText + " / " + threshold + " ≥/≤"`，把"判定条件"伪装成"指标名"。
3. **层级坍塌**：L1 结论卡塞了 `metricDimHint`（70+ 字）、`metricPrimitiveHint`（80+ 字）、meta、fallback 说明 → 结论被说明淹没。
4. **无对比入口**。

### 3.2 借鉴

* **Rerun Selection 面板**：先身份行，再分节；节内 key 左值右对齐；长内容折叠或 hover 提示，不撑破布局。
* **FiftyOne**：summary 只放决定性数字，全量在表里；状态与数值分离。
* **CloudCompare Properties / SF 编辑器**：参数与说明分栏。

### 3.3 新四层结构

```
┌ ▛ 结论 ────────────────────────────────────────────────────┐  QFrame#metricCard（保留）
│ [合格]  全部指标在阈值范围内                [与上次对比]    │  L1 行1：徽标 + 结论句 + 次级按钮
│ [基线回退]（仅回退时，tooltip=原因）                         │  L1 行2
│ denoise.sor · ort/gpu/RTX 4070 · 1.28 s · GT ✓             │  L1 行3：meta（xs；算法 id 用 mono）
└───────────────────────────────────────────────────────────┘
┌ ▛ 关键指标 ────────────────────────────────────────────────┐  L2：≤3 项
│ chamfer            0.0244            ≤ 50                  │  key 12px | 值 22px mono | 阈值 12px
│ outlier_recall     0.9626            ≥ 0.90                │
│ point_ratio        0.9950            —                     │  无阈值 → 「—」
└───────────────────────────────────────────────────────────┘
┌ 评测明细（仅当结果含评测对象时出现，见 §3.6）──────────────┐
┌ 全部指标 (6)                                        [展开] ┐  L3：折叠，默认收起
│ chamfer   0.0244    ≤50    合格                            │  值 16px mono + 状态词
└───────────────────────────────────────────────────────────┘
┌ 口径与来源                                          [展开] ┐  L4：折叠，默认收起
│ AABB/OBB 口径、孔特征判定、fallback 原因、单位说明            │  长说明全部搬这里
└───────────────────────────────────────────────────────────┘
```

| 层 | 内容 | 字号/字重 | 颜色语义 | 折叠 |
|---|---|---|---|---|
| L1 | 结论徽标 + 一句话结论 + 「与上次对比」 | 徽标 `text-md` semibold；句 `text-sm` | 徽标 success / danger / muted（已出结果）；句 fg | 常驻 |
| L1 副行 | 算法 / 后端·设备 / 耗时 / GT | `text-xs`（算法 id mono） | meta；GT 仍为徽标 | 常驻 |
| L2 | 关键指标 ≤3 | key `text-xs`；值 `text-xl` mono semibold；阈值 `text-xs` | 值：达标 success / 超标 danger / 无阈值 fg | 常驻 |
| L3 | 全量指标 | key `text-xs`；值 `text-lg` mono semibold；阈值 `text-xs` + **状态词**（合格/超标/已出结果） | 同上；状态词同色 | 默认收起 |
| L4 | 口径与来源 | `text-xs` | muted（fallback 原因 warn） | 默认收起 |

* **结论词**：`合格` / `不合格` / `已出结果`（+ 原因行，三类文案见 §2.2）。徽标 objectName 沿用 `metricBadgePass` / `metricBadgeFail`；新增 `metricBadgeUnknown`（muted 语义，复用现有 `metricBadgeWarn` 尺寸规则，颜色取 `muted`）。**不写"失败"**。
* **结论徽标 tooltip = 结论判定**（`结论判定：<家族> · 必达 <指标 阈值…> · 来源：<默认阈值|预设覆盖|公差带>`）——这是 register 默认阈值兜底的可解释性入口，缺了会被当算法缺陷报障。`measure` 家族不显示合格/不合格徽标（见 §2.2）。
* **关键指标挑选（确定性）**：① 候选 = `hasThreshold` 的指标，按相对阈值距离 `|value−threshold|/|threshold|` 升序，**超标项强制排最前**；② 取前 3，不足按 `metrics` 原顺序补齐；③ 总数 ≤3 时 L2 显示全部且 **L3 整块不显示**（不制造重复）；④ 无任何阈值指标 → 取前 3，值用中性色；⑤ `elapsed_ms` 永不进 L2（报告值不是质量指标），只进 L1 副行。

### 3.4 溢出修复（硬规则）

1. **精度**：值 `QString::number(v, 'g', 4)`（原 `'g', 6`）；阈值仍 `'g', 5`；`elapsed_ms` 取整。
2. **单位**：值不再拼单位（现在会拼出 `0.0243828mm`）；单位随阈值列（`≤ 0.05 mm`）或进 tooltip。
3. **key 与阈值彻底分离**：删掉拼接，阈值移第三列；长 key 用 `QFontMetrics::elidedText(..., Qt::ElideRight, 96)` 预截断 + `setToolTip(完整 key/阈值/单位)`（沿用现有 Edge 截断约定）。
4. **网格列策略**：`QGridLayout` `setColumnStretch(0,0)` / `(1,1)` / `(2,0)`；值 `AlignRight|AlignVCenter`；不给值设固定宽度。
5. **窄宽回退**：面板可用宽 < 280px 时 L2 改两行块（key+阈值一行、值一行 22px），在 `resizeEvent` 内重建局部布局。

### 3.5 折叠区实现（不动图标集）

* 折叠头用 `QToolButton`（`setCheckable(true)`，`ToolButtonTextOnly`），**文本在「展开」/「收起」间切换**（12px muted）——**不引入箭头新图标**，不用 Qt 内置箭头，不用 emoji。
* objectName：`sectionToggleAll`（L3）、`sectionToggleNotes`（L4）；展开状态会话内保持（成员变量，不落盘）。
* `QToolButton#sectionToggleAll, #sectionToggleNotes { color: <muted>; }` `:hover{ color:<fg-2> }` `:focus{ border:1px solid <accent> }`。

### 3.6 「评测明细」卡片（P1，仅当结果含评测对象时出现）

`metrics_json` 含评测对象（逐类混淆矩阵 / 逐类 P/R/F1 / 阈值-召回数据）时，在 L2 与 L3 之间追加卡片 `evalDetailCard`；**不含评测对象的结果不出现该卡片、不留空占位**。

| 区块 | 规范 |
|---|---|
| 混淆矩阵 | 行=GT 类、列=预测类，类名顺序取评测对象自带顺序（UI 不自造类目）。表头 `bSlot.treeHeaderBg`；单元格 `font-mono` 12px 右对齐；对角（正确）= success 文字、非对角非零 = danger 文字、0 显示 `·`（meta）。**不铺底色、不加色边框**。类名过长按 8 字省略 + tooltip |
| 每类 P/R/F1 | 三行式（类名 / P / R / F1），值 mono 12px，无该类样本显示 `—`；仅数值染色（低于阈值 `danger`） |
| PR 曲线 | **单色 `accent` 折线（1.5px，无渐变/无填充/无发光）** + `borderSoft` 网格 + 轴标签 `text-xs` meta；QPainter 自绘 `QWidget#evalPrCurve`，随宽重绘 |
| 类目 >4 | 卡片只给摘要「行=GT 类 / 列=预测类 / 共 N 类」+ 次级按钮 `evalFullMatrixButton`「查看完整矩阵」→ 非模态 `EvalMatrixDialog`（复用对比对话框表格样式，可滚动）。**不在 320px 右栏硬塞 N×N** |
| 状态 | Loading=骨架头+两行占位条；Error=原因 + 「重试」；Empty=卡片不出现；Edge=类目 >4 折叠为摘要+对话框；非法/NaN 显示 `—` 并在 tooltip 说明来源字段 |
| 只读 | 不做阈值二次编辑、不做类目重命名（阈值走参数表单） |

文件：`app/EvalDetailCard.{h,cpp}`（新，含 `EvalPrCurve` 自绘控件）、`app/EvalMatrixDialog.{h,cpp}`（新）。颜色全部既有 Token：`accent` / `success` / `danger` / `meta` / `muted` / `borderSoft` / `bSlot.treeHeaderBg`。
验收（`--probe`）：`eval.card_present`（含评测对象时 `evalDetailCard` 存在）、`eval.no_fake_zero`（无评测对象时卡片不出现且无占位）、`eval.matrix_diag`（对角格文本==该类样本数）、`eval.pr_curve`（`evalPrCurve` 存在且 `sizeHint` 高度 ≤160）、`eval.more_than_4`（类目 >4 → 卡片含「查看完整矩阵」按钮，点击后 `EvalMatrixDialog` 可见）。截图 `defect_05_fallback.png` 等 `defect_*` 重拍复核。

### 3.7 与历史联动

`MetricsPanel` 新增信号 `void compareRequested();`（L1 行1 的「与上次对比」按钮 `metricCompareButton` emit）。`MainWindow` 接住：取 store 里**同算法 + 同输入**最近两条（当前 + 前一条）→ `CompareDialog::setPair` → `show()`。
* 无第 2 条可比 → 按钮 disabled，tooltip「同一算法至少运行两次后可对比」。
* 输入/算法不同也允许打开，由 §2.4 第 4/5 条的提示兜（诚实）。

### 3.8 涉及文件

`app/MetricsPanel.{h,cpp}`（主重构：`addCollapsible()`、`pickHeroMetrics()`、`compareRequested` 信号、`metricBadgeUnknown`）、`app/EvalDetailCard.{h,cpp}`（新）、`app/EvalMatrixDialog.{h,cpp}`（新）、`app/ThemeManager.cpp`、`app/MainWindow.cpp`（接线 + `m_metrics` 成员）。
QSS 变更：`metricValue/metricPass/metricFail` 字号 `text-xl` → `text-lg`；新增 `QLabel#metricHero`（`text-xl` mono semibold）、`#metricKey`、`#metricThreshold`、`#metricMeta`、`#metricBadgeUnknown`、`QToolButton#sectionToggleAll/#sectionToggleNotes`、`QWidget#evalDetailCard`、`QWidget#evalPrCurve`。
**不得改动**：`pointSizeSlider` / `lodBudgetSpin` / `shadingCombo` / `colorMapCombo` 的 objectName 及 `viewportControls` 容器内既有控件。

### 3.9 验收（`--probe`）

| step id | 断言 |
|---|---|
| `metrics.no_clip` | 遍历 `metricsPanel` 下所有 `metricHero/metricValue/metricPass/metricFail`：`fontMetrics().horizontalAdvance(text) <= width()`；记录最大占宽比（**当前裁切的直接修复证据**） |
| `metrics.hierarchy` | `metricBadgePass` 存在；`metricHero` 计数 ≤3；L1 卡内不出现 >40 字长说明（`metricDimHint`/`metricPrimitiveHint` 必须落在 L4 容器 `notesSection` 内） |
| `metrics.threshold_split` | `metricKey` 文本不含 `'/'`、`≥`、`≤`；`metricThreshold` 含 `≥` 或 `≤` |
| `metrics.precision` | `metricHero` 数字有效位数 ≤4；`elapsed_ms` 为整数、不拼单位 |
| `metrics.collapse` | 点 `sectionToggleAll` → L3 行可见；再点 → 不可见（`isVisibleTo`） |
| `metrics.verdict_words` | 徽标文本 ∈ {`合格`,`不合格`,`已出结果`}；`已出结果` 时必带原因行（三类文案之一）；徽标 `toolTip()` 含「结论判定：」+「来源：」；界面不出现「失败」作为结论 |
| `metrics.compare_entry` | ≥2 条同算法记录时按钮 enabled；触发后 `compareDialog->isVisible()` 且 `deltaRows()` 非空 |
| 截图 | `denoise_*` / `measure_*` / `defect_*` 全部重拍，人工复核 2 张 |

---

## 4. 命令面板（P1）

### 4.1 借鉴

* **Rerun**：`Ctrl/Cmd+K` 或 `P` 打开；输入即过滤；`Enter` 执行、`Esc` 取消；**`Tab` 切 Agent 模式**；可直接输入文件路径打开。
* **VS Code**：`>` 前缀限定命令域；右侧显示快捷键（我们显示只读 chip）。
* **CloudCompare**：功能同时有菜单 + 图标入口——命令面板是**第三入口，不取代 Ribbon**。

### 4.2 结构（`app/CommandPalette.{h,cpp}`，新文件，无边框 `QDialog` + `Qt::Popup`）

```
      ┌ 命令面板（560px，surfaceWarm，1px border，radius.md）────────────────────┐
      │ 〔list-tree〕输入命令、文件名或一句话指令                   [命令 | 编排] │  ← QLineEdit#paletteInput + 模式 chip
      ├─────────────────────────────────────────────────────────────────────────┤
      │ 俯视                              点云测量 · F                          │  ← 选中行 = 选中语义实底
      │ 等轴测                            点云测量 · —                          │
      │ 四视口                            点云配准 · —                          │
      │ 导入点云…                         文件 · —                              │
      │ …（最多 8 行可见，可滚）                                                  │
      ├─────────────────────────────────────────────────────────────────────────┤
      │ ↑↓ 选择 · Enter 执行 · Tab 切编排 · Esc 关闭                             │  ← QLabel#paletteHint
      └─────────────────────────────────────────────────────────────────────────┘
```

* 位置：水平居中、距顶约 10% 窗口高；宽 `layout.commandPaletteWidth`；高 ≤ `8×32 + 36 + 24`。
* 输入框前置图标 **`list-tree`**（架构指定），行图标取 `QAction` 自带图标（既有文件，不新增）。
* 行：图标（16）+ 标题（13px）+ 归属（12px meta，如「点云测量」）+ 快捷键 chip（mono 12px meta）。

### 4.3 数据源与匹配

1. **动作**：`RibbonSetup::m_actions`。新增只读访问器 `QVector<QPair<QString, QAction*>> actionEntries() const`；`addAction()` 内补 `action->setProperty("iconName", icon)`。
2. **页签导航**（伪命令，不入表）：`tab.file/denoise/register/defect/measure` → 「转到 文件 / 点云去噪 / 点云配准 / 缺陷检测 / 点云测量」→ `ribbonBar()->setCurrentIndex(i)`。
3. **路径**：输入含 `/`、`\` 或后缀属于 `supportedDropPaths()` → 首行「导入 <basename>」→ `MainWindow::importPath`。
4. **匹配**：小写化后分级 `前缀(3) > 子串(2) > 字序列子序列(1) > 英文 key 子串(1)`；同级按"最近使用 5 条"+ 原顺序；中文按字包含。
5. **两种模式**（`Tab` 切换，`eventFilter` 拦 `Key_Tab`，焦点留输入框）：
   * `命令`：动作 / 页签 / 路径。
   * `编排`：首行「把「<输入>」交给 Agent」，其后最多 3 条 `matchCommandIntent` 命中项，末行「打开 Agent 面板」。Enter → 关面板 + 显示 `agentDock` + 把文本交给 §5 入口。
6. **未命中**：`paletteEmptyHint`「没有匹配的命令」+「Tab 交给 Agent」。**不再静默失败**。

### 4.4 快捷键与冲突

| 键 | 处理 |
|---|---|
| `Ctrl+Shift+P` | 主入口（与现有无冲突） |
| `Ctrl+K` | 次入口。`QLineEdit` 把 `Ctrl+K` 当 kill-line（焦点在输入框时才生效）→ 用 `QShortcut`(WindowShortcut) 且在 Ribbon `nlCommandEdit` 上装 `eventFilter` 拦 `Ctrl+K` 打开面板 |
| `Tab` | 面板内切模式（`eventFilter`） |
| `Esc` | 关闭 + 焦点还给 `m_views->primary()`；面板可见时**不触发**主窗 abort（`Qt::Popup` 吃掉 Esc，`--probe` 断言一次） |
| `↑/↓/Enter` | 列表导航 / 执行 |

现有 `1–5 / F / G / Esc / Ctrl+`` 不变。

### 4.5 Token / QSS

`QFrame#paletteFrame`（`surfaceWarm` + 1px `border` + `radius.md` + `elevation.raised`）、`QLineEdit#paletteInput`（复用现有规则 + `:focus` 边框）、`QListWidget#paletteList`（item 32px，`:hover` 表面抬一档，`:selected` 用 `bSlot.treeSelectionBg`）、`QLabel#paletteHint`（meta, xs）、`QLabel#paletteRowTitle`（fg, sm）、`QLabel#paletteRowMeta`（meta, xs, mono）、`QPushButton#paletteModeChip`（**新 objectName，不复用 `segmented`**，样式对齐分段选中态）。无毛玻璃、无渐变、只一档投影。

### 4.6 文件

`app/CommandPalette.{h,cpp}`（新）、`app/RibbonSetup.{h,cpp}`（`actionEntries()` + `iconName` 属性）、`app/MainWindow.{h,cpp}`（`showCommandPalette()` + `QShortcut` + 公共 `runAssistantText()`）、`app/ThemeManager.cpp`、`app/CMakeLists.txt`。

### 4.7 验收（`--probe`）

| step id | 断言 |
|---|---|
| `palette.open` | `paletteFrame->isVisible()`；Esc 后不可见且 `m_views->primary()` 有焦点；期间未中止当前任务 |
| `palette.entries` | `matchCount() == actionEntries().size() + 5` |
| `palette.filter` | `setQuery("俯视")` → 首行含「俯视」；`setQuery("zzzz")` → 0 条且 `paletteEmptyHint` 可见 |
| `palette.exec` | 选中「俯视」回车 → 视口预设生效（复用现有 `view.top` 断言方式） |
| `palette.tab_agent` | Tab → 模式 chip 文本「编排」，首行含「交给 Agent」；Enter → 面板关闭且 `agentDock->isVisible()` |
| `palette.path` | `setQuery("samples/industrial/flange_pipe.xyz")` → 首行含「导入 flange_pipe.xyz」 |
| 截图 | `shell_01_command_palette.png`（新增，不改旧图） |

公开 getter：`setQuery(QString)`、`int matchCount()`、`QString topTitle()`、`void acceptCurrent()`、`void toggleMode()`、`bool agentMode() const`。

---

## 5. 指令回执（P1a）+ Agent Dock（P1b，默认隐藏）

> 定位（已定稿）：**Agent 是批处理编排者**——用预设文件 + 样本目录 + 报告目录 + `pcdv_cli` 回放编排批量任务，产物落盘可审计。设计侧文案只用：**生成方案 / 待审批 / 执行 / 观测结果 / 恢复检查点**；**禁用**「帮您操作界面 / 帮您点按钮 / 实时操控」这类措辞。不做运行中视口联动开关，不做默认自动批准（YOLO 式按钮）。

### 5.1 两层职责切分

| 入口 | 是什么 | 本轮 |
|---|---|---|
| Ribbon 指令框 `nlCommandEdit` | **快捷指令**：一句话 → 意图键 → 触发 Ribbon 动作（现有行为不变） | 补「回执轨迹」：让用户看见解析/校验/执行到哪、能中止（Console 里记 + 状态栏），**不进 Agent Dock** |
| `agentDock` | **编排者**：状态标签 / 模式（Plan·Act）/ 当前 run_id / 步进列表 / 选中步参数与观测 JSON（只读）/ 底部「运行 · 批准 · 拒绝 · 中止」 | 新建面板 |

### 5.2 Agent Dock 结构

```
┌ Agent（批处理编排） ───────────────────────────────────────────────────────┐
│ [Idle]  模式(Plan ▾)                    run_id: 20261223-145310-01   [×]   │  ← 顶部：状态标签 / 模式下拉 / 当前 run_id
├───────────────────────────────────────────────────────────────────────────┤
│ #  工具                状态      摘要                                        │  ← 步进列表（序号·工具名·状态·摘要）
│ 1  list_algorithms     完成      4 个可用算法：denoise.sor / …              │
│ 2  query_runs          完成      命中 12 条 run（同输入 8 条）              │
│ 3  read_metrics        完成      chamfer 0.0244 / 0.0281；Δ -13.3%          │
│ 4  write_preset        待审批    生成 presets/denoise.sor.std2.0.json       │
│ 5  pcdv_cli replay     等待      —                                          │
├───────────────────────────────────────────────────────────────────────────┤
│ 选中步：#4 write_preset                            （只读 JSON 摘要区）      │
│ { "path": "presets/denoise.sor.std2.0.json", "params": { "std_mul": 2.0 } } │  ← 参数/观测 JSON 只读
├───────────────────────────────────────────────────────────────────────────┤
│                        [运行]  [批准]  [拒绝]  [中止]                        │  ← 底部 4 按钮
└───────────────────────────────────────────────────────────────────────────┘
```

* **顶部**：状态标签（`Idle` / `方案生成中` / `待审批` / `执行中` / `已完成` / `已中止`）、模式下拉（`Plan` / `Act`，默认 `Plan`）、当前 `run_id`（mono）。
* **中部**：步进列表（`QTreeWidget#agentStepTable`，列：`#` / 工具 / 状态 / 摘要）。状态词：`等待` / `执行中` / `完成` / `待审批` / `已拒绝` / `失败` / `已中止`——**每个状态都带文字**（不只靠颜色）。状态色：完成 success、失败 danger、待审批 warn、其余 muted。图标只在「完成」用 `circle-check`、「失败」用 `circle-x`、「已中止」用 `octagon-x`、「执行中」用 `play`（其余无图标）。
* **选中步**：`QLabel#agentStepJson`（`font-mono`, 12px, 只读，`Qt::TextSelectableByMouse`，可滚动），展示该步参数/观测 JSON 摘要；**只读**，不提供编辑控件。
* **底部 4 按钮**：`agentRunButton`（运行）、`agentApproveButton`（批准）、`agentRejectButton`（拒绝）、`agentAbortButton`（中止）。**objectName 不得用 `floatTool` / `segmented`**。按状态启用：Idle→仅「运行」；待审批→「批准」「拒绝」亮、「运行」灰；执行中→「中止」亮；已完成/已中止→「运行」可再次。**无自动批准开关**。
* 默认 `Plan` 模式：只挂只读能力（`list_algorithms` / `query_runs` / `read_metrics` / `read_report`）；`Act` 才出现写文件步（`write_preset` / `write_samples` / `write_report`）与 `pcdv_cli replay`，且每个写步进入 `待审批`，需「批准」才落盘。
* 审批信息最小三样（写步的摘要列必须含）：**文件（新增/覆盖 + 路径）、参数（from → to）、回放命令原文**。
* 执行完 → 追加审计行（`agentAudit`）：`已执行 · 产物 out/reports/x.json · 审计 out/runs/agent_audit.jsonl`；产物路径可点（点开走系统文件管理器；不可用时复制路径）。
* 检查点（P2）：每步执行前可「恢复检查点」（参数快照 + run 指针还原）——按钮位预留在底部工具条右端，本轮不实现。

### 5.3 快捷指令回执（P1a，不动 Ribbon 指令框语义）

`MainWindow::runAssistantText(text)`（Ribbon 指令框与命令面板「编排」模式共用）：
1. 未命中 → 状态栏 + Console 各一条 hint（现有行为），**不**弹窗、**不**在 Agent Dock 造垃圾步。
2. 命中 → 4 步回执写进 Console（`UI` 模块 INFO，带 `步骤 n/4` 前缀）：解析意图 → 校验前置（输入实体 / 后端就绪）→ 派发执行 → 结果；`AlgoJobRunner::progress(percent, stage)` 的 `stage` 文案随步骤进 Console 与状态栏。中止（`Esc` / 「中止」）时补一条「已中止」。
   > 为什么进 Console 而不是 Agent Dock：Console 已是进度/日志的事实入口，回执进 Console 不污染 Agent 的"编排"语义；同时避免与 §5.2 步进列表抢同一块 UI。
3. 校验失败（如未导入点云）→ 一步失败 + 「怎么办」一行（「先在文件页签导入点云」），不进入执行。
4. `↑/↓` 翻最近 10 条输入（`nlCommandEdit` 的 `eventFilter`）。

### 5.4 涉及文件

`app/AgentPanel.{h,cpp}`（新）、`app/MainWindow.{h,cpp}`（`agentDock` 装配、`runAssistantText()`、`m_runner` 提为成员以连 `progress/finished`、`nlCommandEdit` 的 `eventFilter`）、`common/CommandIntent.{h,cpp}`（可选 `suggestIntents()`）、`app/ThemeManager.cpp`（`QTreeWidget#agentStepTable`、`QLabel#agentStepJson`、`QLabel#agentStatusTag`、`QPushButton#agentRunButton/#agentApproveButton/#agentRejectButton/#agentAbortButton`）、`app/CMakeLists.txt`。

公开 getter（`--probe`）：`int stepCount() const`、`QString stepState(int) const`、`QString stepSummary(int) const`、`void submit(const QString& text)`、`void setMode(bool act)`、`bool isActMode() const`、`void runNow()` / `approve()` / `reject()` / `abort()`、`QString statusTag() const`、`QString runIdText() const`、`bool auditVisible() const`、`QString auditText() const`。

### 5.5 验收（`--probe`）

| step id | 断言 |
|---|---|
| `agent.hidden_default` | 启动后 `agentDock->isVisible()==false` |
| `agent.plan_trace` | 模式 `Plan`，`submit("对比去噪参数并生成报告")` → `stepCount()>=3`；出现 `write_*` 步但状态=`待审批`；**未**写任何文件（`QFile::exists` 为 false） |
| `agent.approve` | `approve()` → 对应文件存在；`auditVisible()==true` 且 `auditText()` 含产物路径；状态标签 `已完成` |
| `agent.reject` | `reject()` → 文件仍未写；该步状态 `已拒绝`；状态标签回到 `待审批` 或 `Idle` |
| `agent.buttons_text` | 4 按钮文本严格为 `运行` / `批准` / `拒绝` / `中止`；objectName 不含 `floatTool` / `segmented` |
| `agent.byte_no_window` | 全程无新增顶层窗口（`QApplication::topLevelWidgets()` 计数不增），仅 dock 内变化 |
| `command.receipt` | 快捷指令「去噪推理」→ Console 新增含 `步骤 1/4` 与 `结果：` 的行（复用现有 `command.nl_top` 步的方式读 Console 文本） |
| `command.miss` | 「你好世界」→ Console/状态栏含示例提示，且 **Agent 步数不变** |
| 截图 | `shell_03_agent_plan.png`（Plan 待审批）、`shell_04_agent_done.png`（执行完成 + 审计行） |

---

## 6. 通用设计细节（P1/P2）

| 项 | 规则 | 落点 |
|---|---|---|
| **空状态** | 统一 `QLabel#emptyHint`；= 一句"现在没有 X" + 一句"下一步怎么做" +（可点时）1–3 个可点 chip。三处统一：运行历史 / 命令面板无匹配 / 评测卡不出现（不占位） | 新面板 |
| **加载** | 不用 spinner 图标；用现有 `QProgressBar` + 文字百分比；`progress(percent, stage)` 的 stage 必须进 Console 回执与状态栏 | `MainWindow` / Console |
| **错误** | `MetricsPanel::showError` 补一行 `[重试]`（次级按钮，触发 `activeController()->execute()` 用上次参数）+ 保留原因原文；失败同时写 run 历史（`status=error`）。文案顺序：先"发生了什么"，再"怎么办" | `MetricsPanel` / `AlgorithmPageController` |
| **快捷键可发现性** | ① 命令面板底部提示条；② Ribbon 指令框 tooltip 补 `Ctrl+K`；③ 视口右键菜单保持；④ 不做快捷键帮助弹窗（P2） | `RibbonSetup` / `CommandPalette` |
| **焦点可见** | 新按钮/列表/树 `setFocusPolicy(Qt::StrongFocus)`；QSS `:focus { border: 1px solid <accent>; }`（口径 = `elevation.focusRing`）；`runTable:focus` 不叠整块蓝底 | `ThemeManager` |
| **触摸目标** | 列表行 ≥28px（桌面鼠标）；主操作按钮守 `layout.touchTarget` 44px 下限（窄屏时） | 全部 |
| **reduced-motion** | 本轮新增仅 1 处动画：对话框/Dock 显示 150ms 淡入（`motion.fast`），经 `ThemeTokens::motion()` 取，reduced 自动 0ms | 复用现有入口 |
| **禁用项** | 毛玻璃、渐变、圆角 >12px、emoji、`Lorem/Welcome` 类占位、空话、**新增彩色左边框**（现有 `sectionTitle` 竖线保留，不再扩用）、虚构数字、"失败"当结论词 | 纪律 |

---

## 7. 优先级与依赖

| 序 | 项 | 优先级 | 依赖 | 改动面 |
|---|---|---|---|---|
| 1 | 指标面板四层重排 + 溢出修复 + 结论词三态 | **P0** | 无 | MetricsPanel + QSS + MainWindow 接线 |
| 2 | 运行历史 Dock（表 + 筛选 + 排序） | **P0** | 无（+ RunHistoryStore） | 2 新文件 + 2 处 hook |
| 3 | 运行对比对话框（指标 Δ + 结果一致徽标 + 提示行） | **P0** | 2 | 1 新文件 |
| 4 | 文件页签第 5 Panel「记录」（两个 large action，零新页签） | **P0** | 2、3 | RibbonSetup |
| 5 | 命令面板（Ctrl+K，`list-tree`，Tab 转 Agent） | **P1** | 4 + `actionEntries` | 1 新文件 + RibbonSetup + MainWindow |
| 6 | Agent Dock（Plan/Act + 步进列表 + 4 按钮 + 审计行） | **P1** | 5 + `pcdv_cli` 契约 / 预设与报告落盘口径 | 1 新文件 + MainWindow |
| 7 | 快捷指令 Console 回执（步骤 1/4…） | **P1** | 无 | MainWindow |
| 8 | 「评测明细」卡片 + 完整矩阵对话框 | **P1** | 评测对象字段（PM/架构定稿） | 2 新文件 + MetricsPanel |
| 9 | 实例级六分类 + 实例列表 | **P1（数据依赖）** | run manifest v1 + 逐实例 JSONL | CompareDialog |
| 10 | 对比 CSV 导出 / 历史列显隐 / 快捷键帮助 | **P2** | 3 | — |

**不做**：`m_rightStack` 第三页、Console 页签化（架构已定：Console 保持原样）、视口内嵌对比滑块、主题切换（Dark-only）、运行中实时接管 Viewer、新增图标文件、新增 Ribbon 页签。

---

## 8. 验收清单汇总（`--uitest` 19 项不新增，全部走 `--probe`）

```
新增稳定 objectName：
  Dock/对话框  runHistoryDock / agentDock / compareDialog / paletteFrame / evalMatrixDialog
  历史         runHistoryPanel / runTable / runEmptyHint / runFilterAlgo / runFilterBackend
               / runOnlyCurrentInput / runClearButton / runCompareButton
  对比         compareIdentityCard / compareIdentityText / consistencyBadge / compareWarn
               / deltaBetter / deltaWorse / deltaFlat / compareSummary
               / compareInstanceBlock / compareInstanceEmptyHint
  指标         metricHero / metricKey / metricThreshold / metricMeta / metricBadgeUnknown
               / metricCompareButton / sectionToggleAll / sectionToggleNotes / notesSection
  评测明细     evalDetailCard / evalMatrix / evalPrCurve / evalFullMatrixButton
  命令面板     paletteInput / paletteList / paletteHint / paletteModeChip / paletteEmptyHint
               / paletteRowTitle / paletteRowMeta
  Agent        agentStepTable / agentStepJson / agentStatusTag / agentRunButton
               / agentApproveButton / agentRejectButton / agentAbortButton / agentAudit
  （禁用：floatTool / segmented —— 这两个名字被 --uitest 枚举）

新增 --probe step id（模块 → 截图）：
  history.*   append / verdict_words / error / list / compare / compare_warn / consistency_badge / empty
              → history_01_list.png, history_02_compare.png
  metrics.*   no_clip / hierarchy / threshold_split / precision / collapse / verdict_words / compare_entry
              → denoise_* / measure_* / defect_* 重拍
  eval.*      card_present / no_fake_zero / matrix_diag / pr_curve / more_than_4
  palette.*   open / entries / filter / exec / tab_agent / path → shell_01_command_palette.png
  agent.*     hidden_default / plan_trace / approve / reject / buttons_text / byte_no_window
              → shell_03_agent_plan.png, shell_04_agent_done.png
  command.*   receipt / miss

既有断言不得回退：--uitest 19 项、既有 56 条 probe step、design.tokens、design.icon_style(official=42/extended=4)、
                28 张既有截图路径（新增图另起名，不覆盖 shell_01_command.png / shell_02_console.png）。
```

---

## 9. 纪律自查

- **图标**：只用既有文件（`history` / `chart-no-axes-combined` / `list-tree` / `play` / `circle-check` / `circle-x` / `octagon-x`）；折叠指示用**文字**（展开/收起）；**零新增 SVG**、无 Qt 内置箭头、**零 emoji**。
- **颜色**：不新增色值；新增 QSS 只引用既有 token 名；本文件不写 hex，只写语义（改善/退化/中性、警示）。Token 只新增布局值（6 个），且四处镜像同改后重跑 `design.tokens`。
- **形态**：无渐变、无毛玻璃、无大圆角、无编号 section 标记、无空洞 Hero；圆角仅 `radius.sm` / `radius.md` / `radius.pill`。
- **文案**：结论词固定 `合格 / 不合格 / 已出结果`（unknown 必带原因；`measure.dimensions` 未配公差写「未配置名义尺寸与公差，仅出测量值」；`measure.primitive-seg` 不出现合格/不合格徽标）；一致徽标写 `结果一致（严格）/结果一致（抽样）/不同`（**不用「等价」**）；Agent 只用 生成方案 / 待审批 / 执行 / 观测结果 / 恢复检查点；无 "Welcome / 立即体验 / 无缝 / 赋能"。
- **占位数字**：无。六分类、评测明细无数据时给空态或整卡不出现，不显示 0 占位。
- **既有资产不回退**：`--uitest` 19 项、既有 probe step（**含序号**）与 28 张截图路径全部保留（新增图另起名，不覆盖 `shell_01_command.png` / `shell_02_console.png`）；`consoleDock` 的 objectName / 折叠高度 / `Ctrl+`` 行为**零改动**；`runHistoryDock` 与 `agentDock` 子树内**不得出现 `floatTool` 或 `segmented` 的 objectName**（`UiSelfCheck` 按这两个名字枚举控件，混入会打坏 19 项计数）。
