# CloudSentry PRD 增量 v1.3 — Run 工单化 / 算法契约 / 逐实例评测 / MCP 与 Agent

> 版本：v1.3（增量，基于 `docs/PRD.md` v1.2 不重写全文）
> 作者：许清楚（PM）| 日期：2026-12-23
> 上游输入：`docs/research/desktop-ai-tooling-benchmark.md` §3.2 / §3.3 / §3.4（与架构两轮定稿）、team-lead 迭代切分裁决、架构回执（`pcdv.run/1`、`pcdv.instances/1`、`pcdv_cli.exe` 唯一命令行契约面）
> 范围：只定义「v1.2 之后新增的五轮能力」。既有能力（点云/深度图导入、八叉树 LOD、标量场 LUT、3D 框选、GT 通道、56 步探针、46 单测、19 项 UI 自检、9 页报告）作为不变基线，本增量不改其语义。
> 约束提醒：本增量中不新增 SVG 图标（探针 `design.icon_style` 断言 official=42 / extended=4），新 UI 只用 `history` / `chart-no-axes-combined` / `list-tree` / `play` / `circle-check` / `circle-x` / `octagon-x` 七个图标名；不新增 `--uitest` 断言，新 UI 断言全部由 `--probe` 承担；Token 四份镜像逐字节一致，PRD 不预设新色值。

---

## 1. 问题陈述

**谁在什么场景下遇到了什么痛点？**

1. **算法工程师**（主用户）跑完一次推理，只能看到"这一次"的指标面板和一份报告。想回答"上周那组参数和今天这组哪个好"，只能翻历史报告 + 手抄数字。→ 没有 run 概念，就没有历史，也就没有对比。
2. **计量/检测工程师**（次用户）看到"合格/不合格"和一堆聚合指标（P/R/F1、AUROC），但看不到"哪几个缺陷判错了"。想定位问题只能回到点云里逐个找。→ 只有聚合层，没有实例层。
3. **AI 助手 / 自动化脚本 / CI** 想驱动 CloudSentry，现在只能靠自然语言短指令（"俯视/去噪推理/测量推理/缺陷高亮/导出指标/回流训练样本/中止"）在 UI 线程里敲，没有约定接口、没有权限边界、没有审计。→ 现在**没有 MCP 桥接、没有 Agent 工具调用闭环、没有运行历史**，这是最大空洞。
4. **团队负责人**要的是"能拿给客户/主管的复现证据"：两份报告数字不一样时，无法证明"是模型变了，还是参数变了，还是数据变了"。

**现在怎么解决的？** 用指标面板截图 + 手动复制进 Excel + 口头说明。**为什么不行？** 不可复现（同样的算法不同的参数快照无从对照）、不可追溯（谁在什么数据上跑了什么）、不可验证（只有总分，没有实例级判定依据）、不可自动调用（人和脚本都得点界面）。

---

## 2. 目标用户

- **主要**：算法工程师（26-40 岁，熟悉 PyTorch / 点云处理，不懂也不愿自建评测脚本；对"可复现"敏感）。
- **次要**：计量/检测工程师（不懂模型，只要 OK/NG 与缺陷位置 + 能看的报告）；AOI 主软件集成方（要 DLL + 精度背书 + 可自动化的接口）。
- 技术水平：会用命令行与 Python 生态的人存在（算法工程师），也可能完全不碰命令行（计量工程师）→ 所有 CLI/MCP 能力必须有对应的界面等价路径。

---

## 3. 竞品结论（摘要，详见研究文档 §2）

| 竞品 | 核心做法 | 可借鉴 | 不足（我们不重蹈） |
|---|---|---|---|
| CloudCompare | 命令行"状态机"操作序列；插件参数存盘；标量场可派生 | 动作可重放、参数可导出、对比要有共享尺度锚 | 无 run / 无评测 / 无 Agent |
| Rerun | recording 与 blueprint 解耦；run=segment 表格化；双 MCP server（数据 / Viewer）；skills 与 tools 分层 | 历史表格形态、双 server 分工、`--read-only`、skills 分层 | 不定义 P/R/F1、无实例匹配语义 |
| FiftyOne | 评测结果写回字段并靠视图筛选；模型对比六分类；operator 动态清单 + 风险分级 + 审计；关键词裁剪工具 | `instances` 落盘 + 过滤视图、六分类差异、工具治理 | 无点云、无桌面端、无工业 DLL 运行时 |
| CVAT | 自动标注函数统一契约；增量处理与早进度；撤销后保留标注来源 | 任务级契约（→ 我们的 manifest）、provenance、事件可观测 | 标注平台，不是算法验证台 |
| MCP 生态（规范 + Cline） | tools 需用户批准；roots/elicitation 控范围；Plan/Act 双模式；checkpoint 让自动批准可行；headless JSON | 审批分级、Plan 只读、检查点、CI JSON 模式 | sampling 已弃用（2026-07-28），不采用 |

---

## 4. 我们的差异化

**只有我们把这一条闭环做进一个桌面端工业验证台**：`跑一次算法（可重放）→ 逐实例判对错（可解释）→ 出可复现报告（谁在什么数据上跑了什么、为什么合格/不合格）→ 暴露给 Agent 与 CI（有权限边界与审计）`。

一句话对外表述：**别人给你"看起来不错"，我们给你"为什么不合格，以及下次怎么改"。**

---

## 5. 功能清单（RICE 排序）

RICE = (Reach × Impact × Confidence) / Effort。Reach 1-10（受影响用户面），Impact 0.25/0.5/1/2/3，Confidence 50% / 80% / 100%，Effort 1-10（人月）。

| 编号 | 功能 | Reach | Impact | Conf | Effort | Score | 轮次 | MVP |
|---|---|---|---|---|---|---|---|---|
| F1 | Run 工单化：`run.json` + `instances.jsonl` 契约、`RunStore`、批处理/重放入口 `pcdv_cli run` | 10 | 3 | 80% | 5 | **4.8** | 迭代 1 | 是 |
| F2 | 算法 manifest：18 算法的 acceptance 规则 / risk / io / 可用后端 / presets，gtest 断言覆盖 `validAlgoIds()` | 9 | 2 | 80% | 3 | **4.8** | 迭代 1 | 是 |
| F3 | 运行历史视图（一行一 run，可排序/筛选/列显隐/表格与卡片切换） | 8 | 2 | 80% | 4 | **3.2** | 迭代 2 | 是 |
| F4 | 逐实例评测层：实例过滤视图（仅 FP/FN、按 IoU 升序）+ 六分类对比 + 复核队列 + 报告失败样例页 | 8 | 3 | 80% | 6 | **3.2** | 迭代 3 | 否（迭代 3） |
| F5 | MCP data server（列 run / 查指标 / 取实例 / 导出报告 / 提交作业，`--read-only`） | 5 | 2 | 80% | 4 | **2.0** | 迭代 4 | 否 |
| F6 | Agent 面板（Plan/Act + 审批 + 检查点）+ skills 目录 + `--json` CI 模式 | 5 | 3 | 50% | 6 | **1.25** | 迭代 5 | 否 |
| F7 | measure 家族阈值补齐（`inlier_ratio` 等），让 measure 也进 verdict | 3 | 0.5 | 80% | 1 | **1.2** | 迭代 3 前 | 否 |
| F8 | MCP ui server（无头 UI 验证与产物服务：spawn `pcdv.exe` + `--result-json`） | 4 | 1 | 80% | 3 | **1.07** | 迭代 4 | 否 |
| F9 | 误差空间分布（残差直方图 + 热点图层，CloudCompare 标量场思路） | 6 | 1 | 50% | 3 | **1.0** | 迭代 3 之后 | 否 |

排序说明：F6 依赖 F5/F8 的能力面；F7 虽分数高于 F8，但可在迭代 3 前并行补齐，不单独占一轮；F9 排后。

---

## 6. MVP 范围

**MVP = F1 + F2 + F3（迭代 1 与迭代 2）**：让"跑过的每一次"都有工单、能被查、能并排比。其余（F4-F9）进 Backlog 按 §5 顺序推进，不进 MVP 验收。

MVP 明确的**不做**：不做六分类（迭代 3）、不做 MCP（迭代 4）、不做 Agent 面板（迭代 5）、不做运行中窗口的实时接管（P1，已列 out-of-scope）。

---

## 7. 数据契约与验收规则

> 本节与架构定稿逐字同源（研究文档 §3.2 / §3.3 / §3.4），实现与测试直接引用，不再另行解释。

### 7.1 `out/runs/<run_id>/run.json`（`schema: "pcdv.run/1"`）

必含字段：`run_id`（每次运行新发）、`session_id`（= CSV `run_id` 列的值；UI=`ui-<UTC>-<uuid6>`，其余 `batch|probe|mcp-<UTC>`）、`created_at`、`source ∈ {ui, probe, batch, mcp}`、`algo_id`、`backend`、`status ∈ {succeeded, failed, aborted}`、`error: string | null`（失败/中止原因，成功为 `null`）、`duration_ms`、`params {preset, expanded}`（`expanded` 为归一化后的最终参数快照）、`inputs[]`（`role ∈ {primary, secondary, depth}`、`name`、`points`、`hash`、`hash_mode ∈ {full, sampled}`）、`metrics`（DLL `metrics_json` 原样）、`verdict: object | null`（`status != "succeeded"` 时一律 `null`，不得编造）、`artifacts {instances, result_cloud, screenshots, report}`。

配套 `out/runs/index.jsonl` 每行带 `run_id` + `session_id`（报告页不扫全部 run.json）。

### 7.2 `instances.jsonl`（`schema: "pcdv.instances/1"`）

每条：`{schema, instance_id, pred_id|null, iou, match: "tp"|"fp"|"fn", label, source: "gt"|"pred"|"human"}`。
- **迭代 1 只交付写入/读回 API 与合成用例**，`artifacts.instances` 一律 `null`；迭代 3 才填真实数据并做六分类归并，**不改格式、不改主键**。
- 读路径做值域校验：run 级 `verdict.result ∈ {pass, fail, unknown}`、实例级 `match ∈ {tp, fp, fn}`，非法值报明确错误，不静默吞。

### 7.3 判定规则（`evalVerdict`）

- 判定消费 `MetricsContainer::pass(key)`（True 通过 / False 越界 / Unknown 不定），**不只认 threshold**（`measure.dimensions` 是 DLL 直接给 pass 布尔、无阈值数值）。
- 结果优先级：**任一 required 键越界 → `fail`**（即使另有键 indeterminate 也不隐成 unknown）；否则全部 required 通过 → `pass`；否则 `unknown`。
- `unknown_reason` 取首个命中，顺序固定：`no_acceptance` → `no_gt` → `missing_metric` → `no_threshold` → `non_finite`。
- `run.json.verdict = {result, rule{family, required[], thresholds{key: number|null}, pass_flag_keys[], overridden_keys[], source: metrics_json|pass_flag|override, unknown_policy}, actual{}, unknown_reason, missing_required[], indeterminate_keys[]}`。**未参与判定的 required 键记 `null` 不省略**；三个数组默认空数组，只在有内容时若非空。
  - `source` 多来源优先级：`override > pass_flag > metrics_json`（取最高者），被覆盖的键逐个列在 `overridden_keys`；每个键的实际阈值仍在 `rule.thresholds`，信息不丢。tooltip 由 `thresholds` + `overridden_keys` 直接拼出（例：「来源：预设覆盖（rmse）+ 默认（precision）」），不回算。
  - `missing_required`：unknown / fail 时列出缺失的 required 键（把「缺 `aabb_y_dev`」映射到「缺 `nominal_y`」的可读提示，避免用户以为"配了公差还是 unknown"是 bug）。
  - `indeterminate_keys`：非 unknown 但存在未参与判定的键时列出（例：`precision` 越界 + `f1` 缺失 → 结果仍是 `fail`，`unknown_reason` 为空，`indeterminate_keys=["f1"]`）。
  - 报告 / 历史 / 对比 / Agent 只读该快照，不回算、不各写一套。
- measure.dimensions 只配部分轴（如仅 `nominal_x`）→ 缺 `aabb_y_dev`/`aabb_z_dev` → `unknown` + `missing_metric` + `missing_required` 列出缺项；面板文案为「未配置名义尺寸与公差，仅出测量值」并指明缺哪几轴。
- MVP 各家族 required（阈值来源为 `model.json` 的 `metrics_def` 与 DLL 回传的 `metrics_json`，manifest 不复制数字）：

| 家族 | required | 阈值 | 备注 |
|---|---|---|---|
| defect（8 个算法） | `precision` `recall` `f1` | 0.80 / 0.85 / 0.80 | `recall_c*`、`instance_recall`、`iou`、`auc` 为报告位；无 GT → `no_gt` |
| denoise（5 个） | `chamfer` | 50 mm | 仅绑定 GT 时产出；`outlier_precision/recall/f1` **本 MVP 不进 verdict**（仅面板标红），避免 GT 形态差异导致口径漂移 |
| register（3 个） | `rmse` | 5.0 mm | 唯一不需 GT 的家族；阈值与尺度相关，量级不一致工件必须 preset 覆盖 |
| measure.dimensions | `aabb_x_dev` `aabb_y_dev` `aabb_z_dev` | 无阈值，`pass_flag` + preset 的 `tol_plus/tol_minus` | 未配 `nominal_*` → `missing_metric` |
| measure.primitive-seg | 无 | — | 恒 `no_acceptance`，**仅报告不参与验收**（补阈值排迭代 3 前） |

- preset 覆盖：阈值覆盖写 `preset.acceptance_overrides`，**不塞进 `params.expanded`**（避免污染 DLL 入参与 CSV 参数列）；覆盖后 `rule.thresholds` 生效、`rule.source="override"`。
- 徽标 tooltip **必须**显示：家族 + 参与判定的键与阈值 + 来源（default / override）。理由：register 的 5.0 mm 是尺度相关默认值，用户看到"不合格"必须能一眼看出这是默认阈值判的，否则会当算法缺陷报障。

### 7.4 可复现性与三态一致

- `inputs[].hash`：`common/Hash` 内置 SHA-256；`≤ 2,000,000` 点全量（`full`），超过按固定步长抽样 + 计点 + 包围盒（`sampled`，规则固定、跨次确定）；哈希在工作线程计算，不进 UI 帧。
- 等价判定**不比较 `run_id`**：`canonicalDigest` = `algo_id + backend + params.expanded + inputs[].hash + metrics` 剔除所有以 `_ms` 结尾的键与 `timestamp` / `device` / `device_text` / `run_id` / `session_id` 后哈希（manifest 约定：新增耗时指标一律以 `_ms` 结尾）。
- 结论三态：`strict`（全部 `full` 且 digest 等）/ `sampled`（含任一 `sampled` 且 digest 等）/ `different`。界面文案用 **「结果一致（严格）」「结果一致（抽样）」**，不用"等价"（工业语境易读成质量相当）；机器字段仍是 `equivalence: strict|sampled|different`。
- `--full-hash` 逃生门：`manifest.hash.full_point_limit` 可配 + `pcdv_cli run --full-hash` + MCP `submit_run{full_hash:true}`；**MVP 不做界面开关**，只在「结果一致（抽样）」的 tooltip 里给出命令名。

---

## 8. 验收标准（Given / When / Then）

**A. run 工单化（F1，迭代 1）**
- Given 用户在界面完成一次推理，When 运行结束，Then `out/runs/` 下新增一个目录，`run.json` 含 7.1 全部必填字段；同一次 UI 会话内导出的 CSV 各行，其 `run_id` 列 = 该会话所有 `run.json` 的 `session_id`（CSV 是会话级，不是逐 run 导出）。
- Given 一次运行 `status != "succeeded"`，When 写 `run.json`，Then `verdict` 为 `null`、`error` 为非空字符串，且不得出现编造的 verdict 值。
- Given 一次运行因参数越界失败，When 失败返回，Then `run.json.status="failed"` 且目录仍存在（失败也要留痕），`index.jsonl` 追加一行。
- Given 同一算法、同一参数预设、同一输入连跑两次，When 比较两次 `run.json`，Then `canonicalDigest` 相等而 `run_id` 不等（等价判定不依赖 run_id）。
- Given 两次运行仅 `elapsed_ms` 不同、其余指标相同，When 计算 digest，Then digest 必须相等；Given 仅 `f1` 不同，Then digest 必须不等。
- Given 输入点云超过 `full_point_limit`，When 计算 hash，Then `hash_mode="sampled"`，且同一输入再次运行得到相同 hash；Given 开启 `--full-hash`，Then `hash_mode="full"` 且耗时上升可观测。
- Given 一份历史 CSV 的 `run_id` 为空（旧版空列），When 报告按 session 关联，Then 该行归入「未归属批次」，不报错不丢行。

**B. 算法 manifest（F2，迭代 1）**
- Given 构建工程，When 跑 gtest，Then 有一条断言 manifest 的算法条目集合恰好等于 `validAlgoIds()` 的 18 条（多一条少一条都红）。
- Given 为某算法写 `acceptance.required` 包含一个**不在该家族键白名单**内的键（defect ⊆ `{precision, recall, f1, recall_c<N>, instance_recall, ...}`、denoise ⊆ `{chamfer, outlier_*}`、register ⊆ `{rmse, overlap, rre, rte, quality_score, inlier_rmse}`、measure ⊆ `{aabb_*_dev, ...}`，`recall_c<N>` 等按模式匹配），When 构建期校验 manifest，Then 校验失败并点名越界键（防止把报告位塞进 required）。
- Given 参数越界，When 通过表单/CLI 提交，Then 返回确定错误码（非泛化错误），且错误信息指出参数键与允许范围。

**C. 判定（F1/F2）**
- Given `measure.dimensions` 配置了 `nominal_*` 与 `tol_*`，When 运行，Then `verdict.result ∈ {pass, fail}` 且 `rule.source="pass_flag"`、`rule.pass_flag_keys` 含三个 `aabb_*_dev`、`rule.thresholds` 三键均为 `null`；Given 未配 `nominal_*`，Then `unknown` 且 `unknown_reason="missing_metric"`、`missing_required` 列出三个键。
- Given 只配了 `nominal_x`，When 运行，Then `unknown` + `missing_metric` + `missing_required=["aabb_y_dev","aabb_z_dev"]`，界面提示缺 `nominal_y` / `nominal_z`（而不是笼统"指标缺失"）。
- Given defect 算法无 GT 通道，When 运行，Then `unknown` 且 `unknown_reason="no_gt"`（**不是** `missing_metric`），三条 required 的 `thresholds` 全为 `null`。
- Given denoise 有 GT 但 GT 无离群标签，When 运行，Then verdict 仍按 `chamfer` 正常给出 pass/fail（不被 `outlier_*` 缺失拖成 unknown）。
- Given required 中一个键越界、另一个键缺失或 indeterminate，When 判定，Then `result="fail"`、`unknown_reason` 为空、`indeterminate_keys` 列出未参与判定的键。
- Given 内存夹具注入 `precision = NaN`（不经 metrics_json 往返——rapidjson 默认 Writer 写不出 NaN，DLL 侧另有"不得产出非有限指标"约束），When 调 `evalVerdict`，Then `unknown` 且 `unknown_reason="non_finite"`。
- Given `metrics_json` 无法解析（截断或非法 JSON），When 落盘 `run.json`，Then `status="failed"`、`error="metrics_json_invalid"`，且该 run 仍出现在历史页（不静默丢）。
- Given 某 required 键无阈值且 pass 为 null，When 判定，Then `unknown` 且 `unknown_reason="no_threshold"`，且 `rule.thresholds[key]=null`（键存在、值为 null）。
- Given preset 覆盖了 `rmse` 阈值，When 运行，Then `rule.thresholds["rmse"]` 为覆盖值、`rule.source="override"`、`rule.overridden_keys=["rmse"]`，且 `params.expanded` 中不出现该阈值键；Given 同次运行只覆盖了一个键而其他键走默认，Then `source` 仍为 `"override"`（`override > pass_flag > metrics_json`）。
- Given register 无 GT 只有 `rmse=1.2 mm`，When 按默认 5.0 mm 判定，Then `pass`；同数据 preset 覆盖 `rmse=0.5`，Then `fail` + `source="override"` + `overridden_keys=["rmse"]`。
- Given 一个算法在 manifest 中无 `acceptance`（如 measure.primitive-seg），When 运行，Then `unknown` 且 `unknown_reason="no_acceptance"`（优先级高于其他原因）。

**D. 运行历史与对比（F3，迭代 2）**
- Given 存在 ≥2 条 run，When 打开历史页，Then 表格每行一条 run、列含算法/后端/参数预设/耗时/verdict 徽标，可排序列、可隐藏列、可按算法与后端筛选、可切表格与卡片视图。
- Given 选中两条 run，When 点"对比"，Then 显示 `equivalence` 三态之一（严格/抽样/不同）；抽样时徽标文案为「结果一致（抽样）」且 tooltip 含 `pcdv_cli run --full-hash` 命令名。
- Given 无任何 run，When 打开历史页，Then 空状态给出下一步指引（怎么跑出第一条 run），不显示空表格骨架。
- Given 选中两条 `equivalence=different` 的 run，When 进入对比，Then 至少指出哪一项顶层字段不同（参数 / 输入 hash / 指标），不得只显示"不同"。

**E. 逐实例评测（F4，迭代 3）**
- Given 一次带 GT 的 defect 运行，When 打开实例视图，Then 可按 `match`（仅 FP / 仅 FN / 仅 TP）与 IoU 升序过滤，每条带 `label` 与 `source`。
- Given 两条 run 都有 `instances.jsonl`，When 对比，Then 输出六分类计数（hithit / hitmiss / misshit / missmiss / hithit+ / hithit-）且计数与两次 run 的 `match` 汇总可交叉校验。
- Given 用户把某实例标为人工确认，When 再打开报告，Then 该实例 `source="human"` 且出现在复核记录里；撤销后来源不被改写为 gt。

**F. MCP（F5/F8，迭代 4）**
- Given MCP 客户端在 `--read-only` 下调用写工具，When 请求到达，Then 被拒并写入审计 JSONL（含时间、调用者、工具名、参数摘要）。
- Given 一次长任务提交，When `submit_run` 返回，Then 立即返回 `job_id`（不同步等推理完成），随后可 `poll` 到 succeeded/failed 并可 `cancel`。
- Given 工具清单生成，When 以关键词检索目标能力，Then 该 server 返回 ≤10 个工具（两 server 合计 ≤15：data 10 + ui 5）且清单开销 < 1,000 tokens。
- Given 已有任务在跑，When 再次 `submit_run`，Then 立即返回 `-32011 BUSY`（单飞行锁、不排队、不新建 run 目录）；前一个任务结束后可正常提交。
- Given `--uitest` 的 stdout 文案被改动，When 通过 ui server 取结果，Then 工具返回结果不变（契约挂在 `--result-json` 文件上）。
- Given 已有一次调用完成，When 再次调用写工具，Then 重新校验 `--read-only` 与路径白名单（不沿用上一次调用的缓存结果）；`PCDV_MCP_CALLER` 仅用于审计归属，不做鉴权（无账号体系）。

**G. Agent 面板（F6，迭代 5）**
- Given 面板为 Plan 模式，When 请求"帮我跑一次缺陷检测"，Then 只返回计划与只读查询结果，不产生任何写入（`out/runs/` 无新增、预设文件未变）。
- Given 面板为 Act 模式，When agent 要写入（写预设 / 回流样本 / 导出报告），Then 先展示「将变更的参数、样本、文件清单」并等待 Approve/Reject；Reject 后状态与操作前一致。
- Given 用户点检查点 Restore，When 恢复，Then 算法参数、视图布局、当前 run 指针回到该步之前的状态，且日志保留可读。
- Given CI 以 `--json` 运行，When 完成，Then 返回退出码 + 机器可读摘要（含 run_id、verdict、报告路径），不依赖 stdout 人工文案。

---

## 9. 边界条件

- **空状态**：无 run（历史页）、无 instances（实例视图）、无 preset（预设下拉）、无 MCP 客户端连接（面板未配置）四种都必须有明确指引，不显示空表/空白面板。
- **错误状态**：run 失败也要落 `run.json`（`status="failed"`）；`instances.jsonl` 读回非法值域报明确错误；hash 计算失败（文件不可读）记 `inputs[].hash=null` 且 `status="failed"`，不得伪装成功。
- **加载状态**：历史页扫描 `index.jsonl` 与哈希计算放工作线程，UI 不冻结；长任务必须有"已处理点数/总点数 + 预计剩余 + 可中止"（不是转圈）。
- **边界值**：点云恰好 2,000,000 点属 `full`，2,000,001 点属 `sampled`；`points=0` 或空 `instances.jsonl` 均合法；required 键列表为空视同 `no_acceptance`。
- **并发**：同一时刻两次运行各自独立目录；`index.jsonl` 追加需原子（不产生半行，用 `out/runs/.lock` 单写者保护）；任务提交为**单飞行锁**：已有任务在跑时再次提交返回 `-32011 BUSY`，**不排队**（避免引入调度状态与超时语义），UI 侧给"当前有任务在跑，可中止后重试"的可读提示。
- **离线/无 GT**：无 GT 时 defect/denoise 一律 `unknown(no_gt)`，界面显示"未绑定 GT，无法判定"而不是"不合格"；断网不影响任何本地能力（MCP 走本机 stdio）。
- **权限拒绝**：只读 MCP 模式拒绝写工具；MCP 客户端不在允许目录（roots 范围）外读文件；Agent 未获批的写入动作不得部分生效（要么整条执行要么不动）。

---

## 10. 非功能需求

| 类别 | 要求 | 优先级 |
|---|---|---|
| 性能 | 首屏/历史页可见 < 1s（100 条 run 内）；`run.json` 写入 < 50ms；hash 计算不阻塞 UI 帧；推理 API p95 不因新增落盘显著劣化（目标 ≤ 5%） | P0 |
| 可用性 | 写 `run.json` / `instances.jsonl` 失败不得回滚已成功的推理结果（产物可部分缺失但状态明确）；崩溃后已完成的 run 目录仍可被历史页列出 | P0 |
| 安全 | MCP 走 stdio 本机进程；`--read-only` 默认开启写保护；审计 JSONL 追加写；不记录点云内容与绝对路径到审计（只记 entity 名与 hash） | P0 |
| 兼容性 | Windows 10/11 x64；`pcdv.exe`（WIN32 GUI）与 `pcdv_cli.exe`（console）分体；MCP server 用 Python 纯标准库实现，不引入新依赖 | P0 |
| 可维护性 | 契约变更需升 schema 版本号（`pcdv.run/1` → `pcdv.run/2`）；新增耗时指标一律以 `_ms` 结尾（被 digest 剔除依赖此约定） | P0 |
| 数据完整性 | DLL 不得产出非有限指标（rapidjson 默认 Writer 遇 NaN/Inf 会直接失败 → `metrics_json` 截断/非法）；`metrics_json` 解析失败时落 `status="failed"` + `error="metrics_json_invalid"`，该 run 仍进历史页不静默丢 | P0 |
| 可访问性 | 新 UI 控件键盘可达；徽标状态不单靠颜色（文字「结果一致（抽样）」+ 图标） | P2 |
| 国际化 | 本增量不做多语言；schema/字段名与界面文案解耦（界面改文案不动 schema） | P2 |
| 数据埋点 | 见 §11（本地 JSONL，默认不上报） | P1 |

---

## 11. 数据埋点方案（本地事件日志）

桌面 + 工业内网，不上报远端；所有事件写本地 `out/telemetry/events.jsonl`（可选开启导出），用于验证本增量的产品假设：run 是否被反复回看、对比是否被真正使用、审批是否成为瓶颈。

| 事件类别 | 必埋事件 | 说明 |
|---|---|---|
| 产生 | `run_created`, `run_failed` | 验证 run 字段是否真的够用（哪些字段常为 null） |
| 回看 | `history_opened`, `run_detail_opened` | 假设：历史页会被反复打开（若无人打开，说明历史页入口或字段不对） |
| 对比 | `compare_started`, `compare_result_shown` | 记录 `equivalence` 三态分布（若 `sampled` 占绝大多数，说明 full-hash 门槛要调） |
| 实例 | `instance_filtered`, `review_marked` | `match` 过滤分布、复核量 |
| 判定 | `verdict_unknown` | 按 `unknown_reason` 分组计数（能直接发现阈值覆盖缺口） |
| MCP | `mcp_tool_called`, `mcp_tool_denied` | 工具名 + 耗时 + 拒绝原因（只读模式命中率） |
| Agent | `agent_session_started`, `approval_shown`, `approval_approved`, `approval_rejected`, `checkpoint_restored` | 验证审批负担（拒绝率过高 = 工具集或默认策略要收） |
| 异常 | `error_occurred` | 分类：schema 校验失败 / hash 失败 / 写盘失败 |

**落盘节奏（对齐架构范围确认）**：迭代 1 一并落载体 `common/Telemetry` 与 4 个事件 `run_created` / `run_failed` / `verdict_unknown` / `error_occurred`（`verdict_unknown` 直接由 `evalVerdict` 返回值带 `unknown_reason` 埋，不额外计算）；其余事件随所属轮次追加（`history_opened`/`compare_*` 迭代 2、`instance_*`/`review_marked` 迭代 3、`mcp_*` 迭代 4、`agent_*`/`approval_*`/`checkpoint_restored` 迭代 5），不占迭代 1 工期。载体的写盘纪律与 `RunStore` 一致：单写者 + 逐行 flush。

规范：事件命名 `{对象}_{动作}`；属性固定带 `user_id`、`ts`、`version`、`session_id`；**不记录**点云内容、文件绝对路径、指标原始数组（只记摘要与计数）。

---

## 12. Backlog / Out of Scope

**Backlog（按依赖排序，不进 MVP）**
- F4 逐实例评测 / 六分类 / 复核队列 / 报告失败样例页（迭代 3）
- F7 measure 家族阈值补齐（迭代 3 前，阈值数字由 PM 出）
- F5 + F8 MCP data / ui server（迭代 4）
- F6 Agent 面板 + skills + CI JSON（迭代 5）
- F9 误差空间分布（残差直方图 + 热点图层）
- 条件 required（"GT 带离群标签时把 `outlier_recall` 并入 required"）：manifest 表达不了，等 run 语义稳定后做，标注「依赖 GT 标签形态」
- `unknown_policy` 扩展为 preset 级开关（"unknown 视为 fail"）

**Out of Scope（本增量不做）**
- 运行中窗口实时接管（原 Rerun `viewer-mcp` 对标）：需 QLocalServer 命名管道 + 与用户鼠标并发 + 快照/审批，**P1**（ADR-025），本增量只做无头 UI 验证与产物服务。
- 云端托管 / 多人协作 / 权限体系（RBAC）：当前是单机桌面工具，无账号体系；MCP 侧只保留 `--read-only` + 路径白名单（每次调用重校验）+ 审计归属（`PCDV_MCP_CALLER` 仅记录不鉴权）。
- DLL 侧非有限指标兜底（`makeMetricsJson` 显式 `kWriteNanAndInfNullFlag` 把 NaN 落成 `null`，或 DLL 内 clamp 并出告警）：本轮不改，因会让"值为 null"与"缺字段"语义混淆；以 §10「DLL 不得产出非有限指标」约束 + `error="metrics_json_invalid"` 兜底，进 Backlog 待评估。
- 跨机器分布式评测、训练任务调度（沿用 v1.2 的 out-of-scope）。

---

## 13. 与既有约束的冲突检查

- 图标：历史页用 `history`；对比与趋势用 `chart-no-axes-combined`；实例列表用 `list-tree`；执行/重放用 `play`；通过用 `circle-check`；越界/FP 用 `circle-x`；漏检/中止用 `octagon-x`。**未超出既有 46 个图标之外**。
- Token：本增量不新增色值，徽标与状态只用既有语义 Token（四份镜像不动）。
- `--uitest`：19 项断言不新增；本增量全部新断言由 `--probe` 承担。
- CSV `run_id`：语义不动（会话级）；新 run 的 `run_id` 只出现在 `run.json` / `index.jsonl` / 报告，不写入 CSV 新列（除非另行评审）。
