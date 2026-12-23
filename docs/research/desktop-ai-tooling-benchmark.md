# 竞品与生态参考：从 CloudCompare / Rerun / FiftyOne / CVAT / MCP 生态借什么

> 产出：产品经理「许清楚」| 面向 CloudSentry 后续 5 轮迭代（框架 / UIUX / 评测 / MCP / Agent）
> 说明：本文只写可落地的设计结论，每条都标注落点模块。图标方案统一为 SVG 图标库（选型归架构师），本文不出现 emoji 图标。

## 0. 一句话结论

工业 AOI 点云"算法验证台"这条道上，**没有一个现存产品同时做到：逐实例评测 + 可复现 run + 报告 + 可被 Agent 调用**。
- Rerun 强在记录/可视化/Agent 接入，但没有评测语义（它不定义 P/R/F1、没有实例匹配）。
- FiftyOne 强在评测 API 与模型对比，但无点云、无桌面端、无工业 DLL 运行时。
- CloudCompare 强在点云处理与命令行状态机，但没有评测、没有 run 概念、没有 Agent。
- CVAT 强在标注流程与人机回环，但它是标注平台，不是算法验证台。

CloudSentry 的差异化不是"再做一个点云查看器"，而是：**把「跑一次算法 → 逐实例判对错 → 出可复现报告 → 暴露给 Agent/CI」做成一条闭环**。

---

## 1. 项目清单

| 项目 | 一句话定位 | 与 CloudSentry 的关系 |
|---|---|---|
| CloudCompare | 桌面点云处理工具，插件 + 命令行状态机 + 标量场体系 | 桌面端交互与"可批处理/可重放"的标杆；本项目同为 C++/Qt/桌面 |
| Rerun (rerun-io/rerun) | 多模态数据记录与可视化（Viewer + SDK + MCP + Agent panel） | 最直接对标：run/segment 数据模型、Blueprint 与数据解耦、Viewer MCP 双 server 架构 |
| FiftyOne (voxel51/fiftyone) | 数据集管理与模型评测（Evaluation API、Operators、MCP/Gateway） | 评测埋点范式（TP/FP/FN 写回字段）+ 模型对比六分类 + MCP 工具治理（风险分级/动态工具清单/审计） |
| CVAT | 标注平台，自动标注函数 + AI Agents + 工作流 | 人机回环与 provenance（GT 来源保留）、长任务增量进度、算法接入契约抽象 |
| MCP 生态（规范 + Cline 等客户端） | 工具调用协议与桌面 Agent 交互范式 | 决定 CloudSentry 的 Agent 面板长什么样：Plan/Act 双模式、审批、检查点、只读工具 |

---

## 2. 每个项目可借鉴的设计点

### 2.1 CloudCompare

来源：命令行模式（-SS / -SOR / -SF_ARITHMETIC / -SF_OP / -SET_ACTIVE_SF / -AUTO_SAVE / -NO_TIMESTAMP）、插件页（M3C2 / CANUPO / PCV 用 .prm 参数文件）、SF 与色标体系。

1. **框架设计 — 命令行是"状态机"，不是函数集合**。命令按书写顺序作用于当前加载实体，存在隐式状态（active scalar field、当前 cloud），自带自动保存与时间戳后缀开关（-AUTO_SAVE / -NO_TIMESTAMP）。
   落点：`app/AlgoJobRunner` + `ConsoleWidget`。CloudSentry 现有自然语言短指令（"俯视/去噪推理/测量推理/缺陷高亮/导出指标/回流训练样本/中止"）应当同时落成一份**结构化的操作序列**（每个动作有确定参数、可录制、可重放、可批处理），而不是只留在自然语言层。这是后面 MCP/CI 的地基。
2. **框架设计 — 插件参数存盘**。M3C2、CANUPO 等插件从命令行调用时吃的是一份外部参数文件（.prm / XML），可以先用 GUI 调完再存盘，脚本里直接引用。
   落点：`app/AlgorithmParamForm`。参数预设（preset）应当是可命名、可导出、可被脚本/Agent 引用的文件，而不是 UI 内的一次性输入。
3. **UIUX — 标量场（SF）是被"激活"且可派生的一等对象**。支持 SF 算术（`SF2 = op(SF)`、`SF = SF +/- */ value`）、按 SF 值过滤、以及独立于数据的 Color Scale（存成文件可跨工程复用）。
   落点：标量场 LUT 面板 + `PropertiesPanel`。CloudSentry 现有标量场 LUT 可以再补两层：色标预设（可命名/导出/色盲安全）+ 阈值过滤（如"残差 > 0.3 的点"过滤成一个点集，不只是上色）。
4. **UIUX — 对比必须有共享的尺度锚**。Compass 类插件在 3D 视图放共享的比例尺/旋转中心/裁剪盒，多视图比较才不会因为相机与尺度漂移而"看起来不一样"。
   落点：`ViewportControlsWidget`。GT vs 预测双视口必须有同步相机 + 共享比例尺/包围盒/裁剪盒，否则缺陷对比不可解释。
5. **评测 — 点云比较天然是"逐点标量场"而非单一数字**。C2C 距离 / M3C2 输出的是每个点的误差场，可切片、可统计。
   落点：`MetricsPanel`。缺陷指标（P/R/F1/IoU/AUROC）之外，应补"误差的空间分布"：残差直方图 + 空间热区，并且差异点集直接作为可选中的图层。

### 2.2 Rerun

来源：`rerun.io/docs/reference/viewer`（blueprint/segments/dataset）、`rerun.io/docs/agents/mcp`、`rerun.io/docs/reference/viewer/mcp`（viewer-mcp）、agent skills 仓库、0.34/0.44 变更说明。

1. **框架设计 — Recording 与 Blueprint 解耦，且 blueprint 可存盘/可版本化（.rbl）**；同名 blueprint 分"启发式 / 默认 / 当前"三层；catalog dataset 可注册多个 recording blueprint，并可设默认。
   落点：现有 ReportProbe 的 28 张截图 → 应做到"布局状态可存盘、可复现"。建议 `.pcdvview` 文件：视口布局 + 面板显隐 + LUT 选择 + 相机；截图脚本引用同一份布局，报告可复现。
2. **框架设计 — 每次运行是一个 segment，run 级属性成为表格列**。Dataset 里每个 segment 一行，属性是列，可排序/筛选/显隐，表格与卡片两种视图切换。
   落点：CloudSentry 目前无运行历史。这是「运行历史对比视图」最干净的实现形态：一行一 run，列 = 算法 id / 后端 / 关键参数 / 耗时 / 指标；表格与卡片（缩略图）双视图。
3. **UIUX — 命令面板（Ctrl/Cmd+K）统一入口**，搜命令、搜实体、搜服务器/数据集/表；面板内 Tab 直接切换到 agent 模式。
   落点：`MainWindow` + `ConsoleWidget`。CloudSentry 有 18 个算法 id、4 个后端、若干面板与短指令，命令面板比再加一级菜单更划算，且天然成为 agent 的入口。
4. **MCP — 双 server 的职责切分**：`rerun mcp` 面向数据 catalog（SQL 查询、数据集/录制读写、可 `--catalog-read-only`），`viewer-mcp` 面向一个正在运行的 Viewer（像用户一样操作 UI：调布局、改设置、打字、截图）；**任何修改都先询问用户**；CLI 带 `--headless` 让 agent 在无显示环境渲染与截图。
   落点：这就是 CloudSentry MCP 桥接的模板——`data` server（run / 指标 / 实例 / 报告 / 作业）与 `ui` server（面板状态 / 视口 / 自检 / 截图），加 `--read-only` 开关；`ReportProbe` 已经具备"可编程驱动 + 截图"的底子（56 步探针 / 28 截图）。
5. **Agent — Skills 与 tools 分层**。官方 skills 目录（SKILL.md + 辅助脚本）教 agent"怎么建模数据、怎么排布局、怎么查 catalog"；Viewer 内嵌这份目录，Agent panel 开箱可用。
   落点：CloudSentry 的"技能"应是本项目的领域知识：如何组织一次缺陷评测、如何做参数扫描、如何把失败实例回流训练；与 MCP 工具清单（能做什么）分离，避免系统提示膨胀。

### 2.3 FiftyOne

来源：`docs.voxel51.com/user_guide/evaluation/detections`、`fiftyone.utils.eval.coco`、Model Comparison 插件文档、`voxel51/fiftyone-mcp-server`、Agent Gateway 博客、human-in-the-loop 博客。

1. **评测 — Evaluation API 的范式：评测把字段写回数据，然后一切靠视图筛选**。
   `evaluate_detections(pred_field, gt_field, eval_key)` 对每个样本与每个标签写入 `eval`（TP/FP/FN）、`eval_id`（匹配对象）、`eval_iou`；之后用 `sort_by("eval_fp")`、`filter_labels(F("eval")=="fp")` 来探索；还有 evaluation patches 视图把每次匹配/未匹配抽成 patch 单独看。评测协议可配（COCO-style / Open Images-style、IoU 阈值、classwise、max_preds、custom_metrics 钩子）。
   落点：`MetricsPanel` + `ReportProbe` + `tools/reportgen/build_reports.py`。CloudSentry 已算 instance IoU/AUROC，但成果目前集中在聚合数字与 9 页报告；应把**逐实例匹配结果落盘**（JSONL：instance_id、match_id、iou、tp/fp/fn）并在 UI 上可过滤（只看 FP、按 IoU 升序看图），报告加"失败样例页"。
2. **评测 — 模型对比用"实例级六分类"而不是只比总分**：hithit / hitmiss / misshit / missmiss / hithit+（两次都命中但定位变好）/ hithit-（定位变差），写进样本级与标签级字段供视图过滤；对比运行的元数据记在 `dataset.info`。
   落点：直接定义「运行历史对比视图」的核心数据模型。比总分差值更能说服工艺/算法工程师：哪些缺陷是"召回修好了 / 新漏了 / 定位变差"。
3. **框架设计 — Operator 是可发现插件；长任务用 delegated operation**（后台跑，返回 id，会话不阻塞，可查询进度与结果）；数据集 schema 是一等公民，view 是查询而非副本。
   落点：`app/AlgoJobRunner`。18 个算法 id 实质就是 operator，缺的是"自描述 schema"和"委托语义"：submit 返回 job_id → poll → cancel → 取结果。这是 MCP/Agent 闭环的必要件（不能在工具调用里同步等 30 分钟推理）。
4. **MCP — 工具治理四条实证经验**：
   - 45+ 工具按运行时模式分组（SDK / APP / SESSION），说明"哪些工具需要连着的 App 才能用"；
   - 每个工具带**风险等级**（LOW 可自动执行 / OPERATOR 需按算子严重度判断）供客户端自动批准决策；
   - Remote MCP gateway 中**每次调用按调用者角色与数据集权限重新校验**（不缓存），全部写入数据集 Activity 记录并归属到具体用户；授权走一次性浏览器批准，不复制 API key；
   - 工具清单**不硬编码**，从已安装插件动态枚举（实测 512 operators / 40 命名空间）；工具定义膨胀到 21,777 tokens 时，用一个**纯关键词检索取 top-10** 把响应降到约 700 tokens（降约 97%），关键词检索在 6 条测试查询里把正确算子排在第一位。
   落点：CloudSentry 的 MCP 设计直接采纳四条：工具分组 + 风险分级 + 动态清单（从算法 registry 生成，禁止手写 18 个工具）+ 关键词裁剪；审计日志归属到操作者。
5. **Agent — harness 与模型解耦（"harness should outlive the model"）**，skills 教用法、tools 管能力、plugins 扩能力，三者分层。
   落点：CloudSentry 的 agent loop 应为轻量自研 + 可配置模型 endpoint（本地/内网模型是工业场景刚需），不要绑死单一模型。

### 2.4 CVAT

来源：`cvat.ai/resources/blog/cvat-ai-agents-update`（自动标注函数 / skeletons / attributes）、`cvat-cli` 的 native function 与 run-agent、官方自动标注指南（Nuclio / HF / Roboflow / CLI / AI Agents 四种接入形态）、v2.68-2.69 与 Q2 产品汇总（增量处理、webhook 投递元数据、GT 来源保留）。

1. **框架设计 — 统一"自动标注函数"契约**：一个 Python 对象 + 一份 label spec（label / skeleton_label_spec / keypoint_spec / attributes spec），`detect(context, image) -> [LabeledShape]`；context 携带用户传入的参数（conf_threshold 等）。同一份函数既能被 CLI 跑、又能注册成常驻 agent。
   落点：`algo_sdk` + `docs/modules/algo-sdk`。CloudSentry 的 4 个 DLL 已有统一 C ABI，但缺"任务级契约"：建议出一份**算法 registry manifest**（算法 id、参数 schema 含类型/范围/默认/单位、输入输出类型、指标族、算力需求、风险级别），让 UI 表单、短指令、CLI、MCP 工具、报告全部从这一份 schema 生成。这是本次调研里对架构影响最大的一条（同步给架构师）。
2. **框架设计 — 长任务增量处理与早反馈**：agent 按块下载/处理，不再依赖大块临时缓存，临时盘占用降低、进度更早出现。
   落点：`AlgoJobRunner` + `StatusBarWidget`。点云体量大，进度应是"已处理点数/总点数 + 预计剩余时间 + 可中止"，而不是黑盒转圈。
3. **框架设计 — 事件与投递的可观测性**：webhook 投递带 attempt、duration；状态语义统一（用 succeeded 而不是 completed）；GT 编辑/撤销后仍保留**标注来源**（不会把人工标注错显示成 Ground Truth）。
   落点：作业事件（started/progress/finished/failed/cancelled）以 JSONL 结构化输出，供 UI、日志、报告、CI 共用（`iterations.json` 是雏形）；缺陷实例需带 provenance（GT 原始 / 预测 / 人工确认），撤销与重做不得丢来源。
4. **人机回环 — 预标注 → 人工复核 → reject 回环到再标注**；AI 写入与人手写入走同一份活动日志，归属到同一账号下的具体用户。
   落点：`DefectPageController` + 现有"回流训练样本"能力。复核队列可做成：reject 的实例进入队列并可直接回流训练样本，导出的样本带上"为什么被拒"的可选原因。
5. **评测/接入 — 模型接入的可选性**：同一套自动标注函数既能落成自托管 serverless 函数，也能走第三方模型托管，也能走 CLI 本地批处理。
   落点：CloudSentry 已有 4 个推理后端（ONNX Runtime / LibTorch / TensorRT / Open3D-ML），这条印证方向正确，并提示"后端可插拔"要在 registry manifest 里显式声明（同一算法 id 的可声明后端集合）。

### 2.5 MCP 生态（规范 + Cline 等客户端）

来源：MCP 规范（tools/resources/prompts 原语、sampling 在 2026-07-28 已弃用、tool result 消息约束、toolChoice 模式）、客户端概念（roots / elicitation / sampling）、Cline Plan-Act / 审批 / checkpoints / YOLO / headless JSON 文档。

1. **协议 — CloudSentry 只做 server，不自造协议层**：暴露 tools（+ 可用 resources 挂 run 摘要/报告页、prompts 挂固定流程模板）。**sampling 已于 2026-07-28 弃用，不要采用**。工具结果消息不得与文本/图片混排（保证不同模型 API 兼容）。服务端要设最大迭代次数，最后一轮用 `toolChoice: none` 强制收敛。
   落点：MCP 桥接模块（新增）。对 agent 的死循环要有硬上限——FiftyOne 实测里同一任务不同模型花费差 15 倍，最贵单任务超 7 美元，主要来自反复重试。
2. **协议 — 幂等与范围控制用 roots / elicitation**：roots 把可访问目录限定到样本与工程目录；elicitation 用 JSON schema 结构化收集缺失参数（"IoU 阈值？"）。
   落点：MCP server 的路径白名单与参数确认 UX；避免 agent 拿到全盘读权限。
3. **客户端 — Plan / Act 双模式**：Plan 只分析不写；Act 才执行，且每次写操作前展示明确变更（文件路径 + 增删行高亮）并等待 Approve / Reject。
   落点：`MainWindow` 的 Agent 面板。Plan 模式下只挂只读工具集（列算法、查 run、看指标、读报告）；Act 模式下才挂推理/写预设/回流样本这类工具。
4. **客户端 — 检查点（checkpoint）让"自动批准"变得可行**：每次改动后存快照，可 Compare（diff）与 Restore；正因为回退代价接近零，才敢开 auto-approve；auto-approve 是按类别开关（读文件 / 改文件 / 跑命令），另有全自动的 YOLO 模式并明确标为危险。
   落点：Agent 每次写操作前先存"状态快照"（当前算法参数 + 布局 + run 指针），日志里给出 Compare / Restore；`iterations.json` 与既有 run_id 已具备一半基础。
5. **客户端 — headless / JSON 模式给 CI 用**：同一 agent 可有 `--json` 流式结构化输出，被脚本与流水线消费。
   落点：`scripts/` 的冒烟与报告生成可以由 agent 以 JSON 模式驱动，产出机器可读摘要 + 退出码。

---

## 3. 优先落地建议（5 轮迭代，每轮一个主题 + 可验证产物）

| 轮次 | 主题 | 为什么排这个顺序 | 预期产物（可验证） |
|---|---|---|---|
| 1 | **Run 工单化 + 运行历史对比视图** | 一切下游（报告对比、MCP、Agent、CI）都要求 run 是一等公民；现在无运行历史是最大空洞 | 每次推理/评测产出 run manifest（run_id/算法 id/后端/参数/耗时/指标）+ 逐实例匹配 JSONL；新增运行历史页（一行一 run，可排序列显隐、按算法与后端筛选，表格/卡片切换）；选中两个 run 给差异视图（hithit/hitmiss/misshit/missmiss/hithit+/hithit- 计数 + 实例列表）。验证：跑两组不同去噪参数，分类计数与已有 P/R/F1 交叉一致；单测覆盖六分类归并；`build_reports.py` 多出一页对比 |
| 2 | **算法 Registry Manifest + 任务事件流** | 一处 schema 驱动表单/短指令/CLI/MCP/报告，避免 18 个算法 × 4 后端的组合爆炸式手写 | 一份 manifest（18/18 算法：参数 schema 含类型范围默认单位、输入输出类型、可用后端、指标族、风险级别）；`AlgorithmParamForm` 改为由 schema 生成与校验；`cvsentry run <algo_id> --preset <file>` 批处理入口（CloudCompare 状态机语义：动作序列可重放）；作业事件 JSONL（started/progress/finished/failed + 进度点数/预计剩余）。验证：18 个算法全部通过 schema 自检；参数越界返回确定错误码；同一 manifest 重放两次得到等价 run manifest |
| 3 | **逐实例评测 + 复核队列 + 报告失败样例页** | 客户说服力在"看得见的失败案例"，不在总分 | 实例层视图（仅 FP / 仅 FN / 按 IoU 升序），实例带 provenance（GT 原始 / 预测 / 人工）与复核状态；reject 进复核队列并可直接回流训练样本；报告新增失败样例页（per-class top-N 失败 patch + 指标）；新增"误差空间分布"（残差直方图 + 热点图层，借 CloudCompare 的标量场思路）。验证：一次缺陷评测能筛出 FP 集合并导出 patches 目录 + 样本清单 + 明细 CSV；报告页数 9 → 11；探针新增步骤覆盖 |
| 4 | **MCP 双 server（data / ui）+ 风险分级 + 审计** | 先有可调用面，才有 Agent 面板；对标 rerun 的 catalog vs viewer-mcp | `cvsentry mcp data`（列 run、查指标、取实例、导出报告、提交作业）与 `cvsentry mcp ui`（读写面板状态、切视口、触发自检、截图）；工具从 manifest 动态生成、按风险分级（read / write / destructive）、支持 `--read-only`；工具清单关键词检索裁剪到 ≤10 个；作业委托语义（submit → job_id → poll/cancel）；审计 JSONL（时间/调用者/工具/参数/run_id/结果摘要）写入报告目录。验证：外部 MCP 客户端完成"跑 defect.surface-residual，导出 FP 最多的 5 个实例截图"端到端；工具清单开销 < 1k tokens；只读模式下写工具被拒并留审计 |
| 5 | **Agent 面板（Plan/Act + 检查点）+ 技能目录 + CI JSON 模式** | 最后一跳才补交互层，前面每一步都已可被工具化调用 | `MainWindow` 内置 Agent 面板（入口 = 命令面板 Ctrl+K → Tab 切 agent）；Plan 模式只读工具集，Act 模式写操作逐项审批并展示"将变更的参数/样本/文件清单"；每步可 Compare / Restore（参数快照 + 布局 + run 指针）；`skills/` 目录（如何做一次缺陷评测 / 如何做参数扫描 / 如何回流失败样本）；`--json` headless 模式给 CI 冒烟。验证：一句"对比去噪在 ONNX Runtime 与 TensorRT 的召回与耗时并导出报告"全程仅一次人工审批；Restore 能把参数与视图恢复到操作前；CI 模式返回退出码 + JSON 摘要 |

排序理由：1→2 是数据与契约地基，3 是评测价值兑现，4 是可调用面，5 才是交互层。反着做（先做 Agent 面板）会得到"能聊天但没有可对比的 run、没有可读的 schema、没有审计"的空壳。

---

## 3.1 与架构对齐后的修订（以此为准）

架构侧已回传取舍，本文章节 3 的 5 轮切分调整为 4 轮（合并「run 工单化」与「批处理/流水线」）：

| 迭代 | 主题 | 说明 |
|---|---|---|
| 1 | 批处理/流水线 + run 工单化（合并原迭代 1 与 2 的重放/事件部分） | run 记录落 `out/runs/<run_id>/run.json` + `index.jsonl`，run_id 新发；CSV 的 `run_id` 保持会话级语义不动（避免破坏既有探针断言）。算法 manifest 落 `models/algorithms.manifest.json`，**只放 DLL 不提供的任务级字段**（risk read/write/destructive、cost、io{in,secondary,depth,out}、可用后端集合、report family/primary 指标、presets）；参数 schema 仍以 DLL `pcdv_param_schema()` 为唯一源，gtest 断言 manifest 恰好覆盖 `validAlgoIds()` 18 条，漂移即红 |
| 2 | 运行历史与对比视图（原迭代 1 的 UI 部分） | 一行一 run 表格 + 六分类差异视图 |
| 3 | 逐实例评测 / P-R 曲线 / 混淆矩阵 / 六分类数据层 + 复核队列 + 报告失败样例页 | 六分类归并、provenance、失败样例页 |
| 4 | MCP 双 server（data / ui） | 两个 server 均为 **Python 纯标准库**；C++ 侧只新增 console 子目标 `pcdv_cli.exe` 作为唯一命令行契约面（`pcdv.exe` 为 WIN32 GUI 子系统，stdout 不可靠、不能挂 JSON-RPC）。ui server 的 MVP 定位为「无头 UI 验证与产物服务」：spawn `pcdv.exe --uitest/--shot/--probe/--docshots` 并解析结果。**运行中 Viewer 实时接管（原 Rerun viewer-mcp 对标）本轮不做**，留 P1（需 QLocalServer 命名管道 + 与用户鼠标并发 + 快照/审批，已入 out-of-scope 并记 ADR） |
| 5 | Agent 面板（Plan/Act + 检查点）+ 技能目录 + CI JSON 模式 | 依赖第 4 轮工具面；Agent 面板只消费 `pcdv_cli.exe` / MCP 工具，不直达 UI 内部 |

同时生效的两条 UI 硬约束（写 PRD 与界面文案时必须遵守）：

1. **不新增 SVG 图标**。探针步 `design.icon_style` 断言图标库恰好 official=42 / extended=4（`app/ReportProbe.cpp:1570-1587`）。新 UI 只能用现有图标：`history`、`chart-no-axes-combined`、`list-tree`、`play`、`circle-check`、`circle-x`、`octagon-x`。PRD 中功能图标的描述必须落在这 7 个名字内，不得写"新增某某图标"。
2. **Token 四份镜像逐字节一致**（`design.tokens` 断言）。任何新颜色 token 需四处同改，PRD 不预设色值，仅描述语义（如"差异为正/负的强制色"）交由设计师在既有 Token 体系内取值。
3. `--uitest` 的 19 项断言**不新增**；新 UI 的断言全部由 `--probe`（56 步 + 28 截图）承担。

## 3.2 契约定稿（架构回执，已对齐）

- run 记录：`out/runs/<run_id>/run.json`，`schema: "pcdv.run/1"`；`run_id` 每次运行新发，`session_id` = CSV `run_id` 列的值（UI=`ui-<UTC>-<uuid6>`，其余 `batch|probe|mcp-<UTC>`）；报告侧按 `session_id` join 且必须容忍历史空 `run_id`（归入「未归属批次」，不报错）；`index.jsonl` 每行带 `run_id` + `session_id`。
- 逐实例槽位：`instances.jsonl`，`schema: "pcdv.instances/1"`，字段 `{instance_id, pred_id|null, iou, verdict:"tp|fp|fn", label, source:"gt|pred|human"}`；迭代 1 只交付 `RunStore::writeInstances` + gtest 合成用例，`artifacts.instances` 恒为 null，迭代 3 只填数据与六分类归并，不改格式与主键。
- 可重放性：`params.expanded` 为归一化后的最终参数快照；`inputs[].hash` 用内置 SHA-256（≤2M 点 `full`，超过按固定步长采样 + 计点 + 包围盒 → `sampled`）；**等价判定不比较 `run_id`**，用 `RunStore::canonicalDigest()`（`algo_id + backend + params.expanded + inputs[].hash + metrics`，剔除 `elapsed_ms`/`timestamp`/`device`/`run_id`/`session_id`）。
- 机器可读产物：`--probe` 已落 `reports/raw/probe_result.json`；迭代 4 前为 `--uitest` / `--shot` / `--docshots` 追加 `--result-json=<path>`（stdout 与退出码不变，仅追加 JSON）；MCP/CI 只读 JSON，stdout 转 stderr 作人工日志；`tools/mcp/selftest.py` 加"篡改 stdout 文案后工具结果不变"的负向用例。
- Agent 定位：批处理编排者（预设文件 + 样本目录 + 报告目录 + `pcdv_cli` 回放），产物落 `out/runs/`、`out/agent/<session>/transcript.jsonl`、`reports/`；人工只做两件事——审批写操作、恢复检查点；运行中窗口实时接管维持 P1（ADR-025，out-of-scope）。

## 3.3 判定规则与 schema 定稿（二次回执，无待决项）

- **acceptance 只放规则不放数字**：`models/algorithms.manifest.json` 的 `acceptance = {family, required[], unknown_policy, overrides{}}`；数值阈值唯一来源是 `models/<algo>/<ver>/model.json` 的 `metrics_def` 与 DLL 回吐的 `metrics_json` 每条 Metric 自带 `hasThreshold/threshold/higherIsBetter`（`MetricsContainer::pass()` 据此出三态）。manifest 再放数字即第三处来源，必然漂移。
- **判定**：`fail` = 任一 required 键有阈值且有限值越界；`pass` = 全部 required 键有阈值且全达标；`unknown` = 无 acceptance / required 键缺失 / 无阈值 / NaN-Inf / GT 依赖指标但 `data.has_gt == false`（`unknown_reason` 枚举 `no_gt|missing_metric|no_threshold|non_finite|no_acceptance`）。
- **`run.json.verdict` 为快照而非结论**：`{result, rule{family, required, thresholds, source: metrics_json|override, unknown_policy}, actual{}, unknown_reason}`；报告/历史/对比/Agent 只读快照，不回算。preset 覆盖放 `preset.acceptance_overrides`，**不进 `params.expanded`**（避免污染 DLL 入参与 CSV 参数列），覆盖结果体现在 `verdict.rule.thresholds` + `source="override"`。
- **实例级字段改名 `match`**（`tp|fp|fn`），不用 `eval`（`metrics.eval` 已是迭代 3 聚合评测对象键）。读路径做值域校验：run 级 `verdict.result ∈ {pass,fail,unknown}`、实例级 `match ∈ {tp,fp,fn}`，非法值报明确错误不静默吞。
- **等价判定三态**：`canonicalDigest()` 返回 `{digest, hash_modes[], strict}`；`compare_runs` 结论为 `strict`（全 full 且 digest 等）/ `sampled`（含 sampled 且 digest 等）/ `different`。UI 徽标两种文案，不新增 SVG；Agent 工具与 `reports/runs.html` 同字段。
- **digest 剔除规则写死**：所有以 `_ms` 结尾的指标键 + `timestamp`/`device`/`device_text`/`run_id`/`session_id`；manifest 约定「新增耗时类指标一律以 `_ms` 结尾」。gtest 两条：换 `elapsed_ms` 其余同 → digest 必等；仅 `f1` 不同 → digest 必不等。
- **UI 文案与现有状态机对齐**：`MetricsPanel` 现有 `anyFail → 不合格 / anyPass → 合格 / 都无 → 已出结果` 正好对应 `fail / pass / unknown`，不新增文案、不引入 AI 味词。

## 3.4 阈值覆盖度与判定优先级（定稿，PRD 直接引用）

**事实修正**：判定位编译在 metrics 产出代码里（`DenoiseMetrics.cpp` / `RegistrationMetrics.cpp` / `DefectMetrics.cpp` / `MeasureProvider.cpp`），阈值与推理后端无关，所以覆盖度是 18 行（不是 18x4 矩阵）；换后端只改后端是否就绪。

| 家族 | required（MVP 判定用） | 阈值/判定来源 | 变 unknown 的条件 |
|---|---|---|---|
| defect（8） | `precision` `recall` `f1` | metrics_json threshold（0.80 / 0.85 / 0.80） | 无 GT → `no_gt`；`recall_c*` / `instance_recall` / `iou` / `auc` 为报告位，不进 required（GT 缺类时键不存在，进 required 会整片 unknown） |
| denoise（5） | `chamfer` | threshold 50 mm，仅绑定 GT 时产出 | 无 GT → 无 chamfer → `no_gt`；`outlier_precision/recall/f1`(0.85/0.90/0.85) 仅在 GT 带离群标签时产出，**MVP 不进 verdict**（保留面板超差标红），避免 GT 形态差异导致 verdict 口径漂移；`p2p_mse`/`point_ratio` 为报告位 |
| register（3） | `rmse` | threshold 5.0 mm，恒产出（唯一不需 GT 就有判定位的家族） | 阈值与尺度相关 → PRD 要求量级不一致工件必须用 preset 覆盖并在徽标 tooltip 显示阈值与来源；`overlap`/`rre`/`rte`/`quality_score`/`inlier_rmse` 为报告位 |
| measure.dimensions | `aabb_x_dev` `aabb_y_dev` `aabb_z_dev` | **DLL 直接给 pass 布尔（无 threshold 数值）**，判定用 preset 的 `tol_plus/tol_minus` | 未配 `nominal_*` → 键不产出 → `missing_metric` |
| measure.primitive-seg | 无 | 全部报告位 | 恒 `no_acceptance`（PRD 写「仅报告，不参与验收」；补阈值排迭代 3 前，数值由产品经理出） |

**判定算法（B1/B2 定稿）**
- `evalVerdict` 消费 `MetricsContainer::pass(key)`（True 通过 / False 越界 / Unknown 不定），**不只认 threshold**；`no_threshold` 仅用于「pass 为 null 且无 threshold」。
- 优先级：任一 required 键越界 → `fail`（即使另有键 indeterminate 也不隐成 unknown）；否则全部 required 通过 → `pass`；否则 `unknown`。
- `unknown_reason` 取首个命中，顺序固定：`no_acceptance` → `no_gt` → `missing_metric` → `no_threshold` → `non_finite`（`no_gt` 早于 `missing_metric`：defect 无 GT 时报 `no_gt` 才是人话）。
- `run.json.verdict.rule` 字段：`{family, required[], thresholds{key: number|null}, pass_flag_keys[], overridden_keys[], source: metrics_json|pass_flag|override, unknown_policy}`；`verdict` 另加三个默认空的数组 `missing_required[]`（缺哪些 required 键，可映射到用户可改的输入如 `nominal_y`）、`indeterminate_keys[]`（非 unknown 但未参与判定的键）、`unknown_reason`。`source` 取最高优先级 `override > pass_flag > metrics_json`；未参与判定的键记 `null` 不省略。
- 徽标 tooltip 必含：家族 + 参与判定的键与阈值 + 来源（default / override）——否则 register 的尺度相关默认值会误判且用户看不出。

**`--full-hash`**：`manifest.hash.full_point_limit = 2000000`（可改）+ CLI `pcdv_cli run --full-hash` + MCP `submit_run{full_hash:true}`；**MVP 不加 UI 控件**（防误勾导致大云哈希卡顿），tooltip 明确给出 CLI 命令名；后续有客户诉求再加文件页「记录」面板的 checkable action（复用现有 `hash` 图标）。

**定稿补丁（与架构审读回执对齐，PRD v1.3 已含）**
- `verdict: object | null`（`status != "succeeded"` 时为 `null`，不得编造）+ `error: string | null`（失败原因）。
- `acceptance.required` 的键必须落在**家族键白名单**内（`recall_c<N>` 按模式匹配），越界键构建期报错并点名。
- 任务提交单飞行锁：已有任务在跑时再提交返回 `-32011 BUSY`，**不排队**；`index.jsonl` 用 `out/runs/.lock` 单写者保护。
- 无账号体系：MCP 每次调用重校验 `--read-only` + 路径白名单；`PCDV_MCP_CALLER` 仅作审计归属不做鉴权。
- 工具数上限：每 server ≤10、两 server 合计 ≤15（data 10 + ui 5）。
- 非有限指标（第 2 条补丁）：DLL 不得产出 NaN/Inf（rapidjson 默认 Writer 写不出，会让 `metrics_json` 截断）；`metrics_json` 解析失败 → `status="failed"` + `error="metrics_json_invalid"`，run 仍进历史页；`evalVerdict` 的 NaN 断言用内存夹具，不经 JSON 往返。
- 埋点：迭代 1 只落 `common/Telemetry` 载体 + 4 事件（`run_created`/`run_failed`/`verdict_unknown`/`error_occurred`），其余随轮次追加。

## 4. 反面清单（明确不要做）

- 不要把 18 个算法 id 手写成 18 个 MCP 工具，也不要一次暴露全部工具；从 manifest 生成 + 检索裁剪（FiftyOne 实测 21,777 → 约 700 tokens）。
- 不要在 Plan 模式开放写工具；不要"无审批的自动执行"作为默认（YOLO 类模式只能显式开启且标危险）。
- 不要采用 MCP sampling（已于 2026-07-28 弃用）。
- 不要让 agent 直连视口做无快照的写操作（没有 checkpoint 的 auto-approve 等于赌博）。
- 不要在 PRD/UI 中使用 emoji 作为功能图标；图标统一 SVG 图标库。
- 不要把"对比两个 run"做成只有总分差值的表格；六分类（含 hithit+/hithit- 定位变好/变差）才是可信证据。
- 不要只在聚合层面留指标；逐实例明细必须落盘（否则报告不可复核、Agent 无法定位失败样例）。

---

## 5. 关键来源

- CloudCompare 命令行模式：https://www.cloudcompare.net/doc/wiki/index.php?title=Command_line_mode
- CloudCompare 插件（M3C2/CANUPO 参数文件与命令行）：https://www.cloudcompare.org/doc/wiki/index.php/M3C2_(plugin)
- Rerun MCP server：https://rerun.io/docs/agents/mcp
- Rerun Viewer MCP：https://rerun.io/docs/reference/viewer/mcp
- Rerun Viewer（blueprint / segments / 命令面板）：https://rerun.io/docs/reference/viewer
- Rerun 数据集与表格浏览（segment 表格、卡片视图）：https://rerun.io/docs/howto/visualization/configure-table-blueprints
- Rerun agent skills：https://github.com/rerun-io/rerun/tree/main/skills
- Rerun 扩展与控制（Viewer 编程接口、截图）：https://rerun.io/docs/visualize/extend
- FiftyOne 评测（Evaluation patches、COCO-style）：https://docs.voxel51.com/user_guide/evaluation/detections.html
- FiftyOne COCO 评测配置：https://docs.voxel51.com/api/fiftyone.utils.eval.coco.html
- FiftyOne Model Comparison 插件（六分类差异）：https://docs.voxel51.com/plugins/plugins_ecosystem/model_comparison.html
- FiftyOne MCP Server（工具分组与风险等级）：https://github.com/voxel51/fiftyone-mcp-server
- Voxel51 Agent Gateway（权限重校验、审计归属、动态算子清单）：https://voxel51.com/blog/voxel51-agent-gateway-remote-mcp-server
- Voxel51 人机回环标注（活动日志与归属）：https://voxel51.com/blog/human-in-the-loop-annotation-ai-pre-labeling
- CVAT AI Agents 更新（函数契约、skeleton/attribute spec、cvat-cli）：https://cvat.ai/resources/blog/cvat-ai-agents-update
- CVAT 自动标注指南（Nuclio / HF / Roboflow / CLI / Agents 四种形态）：https://www.cvat.ai/resources/blog-category/guides
- CVAT 产品汇总（增量处理、webhook 元数据、GT 来源保留、权限收紧）：https://www.cvat.ai/resources/changelog/product-roundup-26-q2-3
- MCP 规范（sampling 弃用与工具循环上限）：https://modelcontextprotocol.io/specification/2026-07-28/client/sampling
- MCP 客户端概念（roots / elicitation / sampling）：https://mcp-docs.cn/docs/learn/client-concepts
- Cline Plan/Act 与审批：https://docs.cline.bot/usage/ide
- Cline Checkpoints：https://docs.cline.bot/features/checkpoints
