# 确定性 Agent（`tools/agent/pcdv_agent.py`）

> v1.3 迭代 5 · 契约依据 `docs/PRD-v1.3-runs-mcp-agent.md` §8G，设计参考 `docs/research/desktop-ai-tooling-benchmark.md`（Cline 的 Plan/Act + 审批 + 检查点、Rerun 的 skills 分层）。

`pcdv_agent.py` 是一个**确定性**的本地 Agent：不调用大模型，用关键词把目标映射到固定模板（run / compare / status / build_reports / discovery），所有工具调用都经 `tools/mcp/pcdv_mcp.py`（JSON-RPC over stdio），因此天然复用 MCP 的路径白名单、只读拒绝、单飞行锁与审计。它的价值是把「Plan 先看后做、写前展示变更、Checkpoint 可回滚、`--json` 机器可读」这套交互契约固化下来。
```
--goal "…" ──▶ 规划器（模板） ── Plan（--plan-only）：MCP --read-only，写步骤只展示
                                  └ Act：MCP 可写 → 写步骤先 checkpoint → 审批 y/N → 执行
                                         ├─ transcript  out/agent/<session>/transcript.jsonl（只追加）
                                         ├─ state.json  current_run_id 指针
                                         └─ checkpoints/cp-XX.json + cp-XX/files/<rel> 快照
```

## 1. 快速开始

```bash
# Plan：只读零写入（MCP 以 --read-only 启动，写步骤只列计划）
python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测" --plan-only --json

# Act：写步骤先打印变更清单并等 y/N（空输入 / 非 y 一律视为拒绝）
python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测"

# Act + 自动批准（CI 用；等价于对本次所有写步骤回答 y）
python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测" --yes --json

# 只读模板（compare / status / discovery）：无需审批，直接出摘要
python tools/agent/pcdv_agent.py --goal "对比最近两次运行" --json

# 回滚到检查点（文件 + run 指针；日志与工单只追加不回滚）
python tools/agent/pcdv_agent.py --restore cp-01 --json
```

| 参数 | 默认 | 说明 |
|---|---|---|
| `--goal <text>` | 必填（除 `--restore`） | 自然语言目标，按关键词路由，见 §2 |
| `--plan-only` | 关 | Plan 模式：只读，写步骤 `status=planned`、`approval=not_requested` |
| `--yes` | 关 | Act 模式自动批准所有写步骤（`approval_approved.how=auto_yes`） |
| `--json` | 关 | stdout 只输出一份摘要 JSON；审批提示与进度全部走 stderr/文本通道 |
| `--algo / --input / --secondary / --params / --preset / --overrides / --backend / --full-hash` | 见 §2 | 覆盖规划器推断的算法、样本、参数、阈值、后端、哈希策略 |
| `--wait-seconds <n>` | 30 | `job poll` 轮询的最长等待秒数（间隔 0.3s，直到终态或超时） |
| `--restore <cp_id>` | — | 恢复检查点，见 §4 |
| `--session <id>` | — | 配合 `--restore`：同 id 检查点在多会话中重名时精确定位 |

环境变量：`PCDV_USER_ID`（埋点 `user_id`，默认 `local`）、`PCDV_QT_BIN`（交给 MCP 探测 Qt bin，一般不用设）。运行前需有 `out/bin/pcdv_cli.exe`（`sh scripts/build.sh` 生成）。

## 2. 路由与计划模板

路由是纯关键词（大小写不敏感），**顺序即优先级**：

| 优先级 | 关键词 | 模板 | 步骤（`risk`） | 写步骤 |
|---|---|---|---|---|
| 1 | `对比 / 比较 / compare / diff` | `compare` | `list_runs(limit 2)` → `compare_runs`（`$runs.0.run_id` / `$runs.1.run_id`） | 无 |
| 2 | `报告`/`report` 且 `重建/重新/生成/刷新/build/更新` | `build_reports` | `list_reports` → `build_reports` | `build_reports`（cp-01） |
| 3 | `跑 / 执行 / 推理 / 检测 / run / submit / 试一下` | `run` | `list_algorithms` → `get_algorithm` → `submit_run` → `job poll`（`$job.job_id`，until_terminal，最多 `--wait-seconds`）→ `get_run`（`$job.run_id`） | `submit_run`（cp-01） |
| 4 | `历史 / 状态 / 最近 / 列表 / status / list / 查看 / 看看` | `status` | `list_runs(limit 5)` → `list_reports` | 无 |
| 5 | 其它 | `discovery` | `list_algorithms(query=关键词)` → `list_runs(limit 3)` | 无 |

`run` 模板的推断规则（`ALGO_HINTS`）：`去噪→denoise.sor`、`配准→register.geotrans-icp`、`测量/尺寸→measure.dimensions`、`多模态→defect.multimodal-seg`、`法向→defect.normal-anomaly`、`实例→defect.instance-seg`、`异常→defect.anomaly-3d`、`ptv3→…`、`pointnet/分割→defect.pointnet2-seg`，默认 `defect.surface-residual`。样本默认值按家族取 `samples/industrial/` 下的 `flange_pipe.xyz` / `register_bracket_src.xyz(+ref)` / `sheet_bracket.ply`，可用 `--input / --secondary` 覆盖。`--algo`、`--params`、`--overrides`、`--backend` 直接写进 `submit_run` 参数。

步骤间的占位符（`$job.job_id`、`$job.run_id`、`$runs.0.run_id`）在前序步骤返回后解析；`skip_if_missing` 的前置值缺失时该步 `status=skipped`（例：`submit_run` 在 Plan 模式没执行 → `job` / `get_run` 自动跳过）。

## 3. 审批语义（Act 模式）

写步骤（`submit_run` / `build_reports` / `job(action=cancel)`）一律按以下顺序处理：

1. **建检查点**：`new_checkpoint(step)` 先落 `out/agent/<session>/checkpoints/cp-XX.json` 与备份副本（见 §4）；
2. **展示变更**：`approval_shown` 打印到 stderr（`--json` 时）或 stdout，内容按工具生成：
   - `submit_run`：算法 / 后端 / `full_hash` / 参数覆盖、样本（只写 basename）、将新增的文件清单（`out/runs/<run_id>/run.json`、`out/runs/index.jsonl` 追加一行、`out/mcp_jobs/<job_id>/job.json`）；
   - `build_reports`：将重写的 `reports/*.html`、`reports/eval.json`、`reports/raw/instances_*.jsonl`，并说明不改算法/样本/工单；
3. **收集批准**：`--yes` → `how=auto_yes`；否则读 stdin 一行，`y/yes/是/批准/approve` 视为批准（`interactive_yes`），其它非空为 `interactive_no`，**空输入 / 无 TTY 为 `no_input`（默认拒绝）**；
4. **拒绝即停**：该步 `status=rejected`、`ok=false`、`approval=rejected`，不调用工具，后续步骤因缺前置结果跳过，进程退出码 **3**；工作区无任何新增 run / job 文件（检查点本身会留下，便于演练回滚）。

> `--plan-only` 下 MCP server 以 `--read-only` 启动，写步骤根本不会发起 `tools/call`；即使绕过规划层直接调写工具也会被 MCP 以 `-32012 READ_ONLY` 拒绝并留审计。

## 4. 检查点与恢复

**创建时机**：每个写步骤执行前（Act 模式）。ID 在会话内递增：`cp-01`、`cp-02`…

**备份范围**：

| 写步骤 | 备份内容 | 说明 |
|---|---|---|
| `build_reports` | `reports/*.html`（11 页）、`reports/eval.json`、`reports/iterations.json`、`reports/raw/instances_*.jsonl`（6 份），共 19 个文件 | 备份到 `checkpoints/cp-XX/files/<相对路径>`，`before.backup` 记 `相对路径 → sha256` |
| `submit_run` / 取消作业 | 不备份文件（只新增 run/job 目录，不改写既有文件） | 只记指针：`before.current_run_id`、`before.runs_index_lines` |

`cp-XX.json` 结构：
```json
{
  "cp_id": "cp-01",
  "session_id": "agent-20261223T144431Z-563d",
  "created_at": "2026-12-23T14:44:32.047Z",
  "step_id": 2,
  "tool": "build_reports",
  "args": {},
  "before": {"current_run_id": "r-20261223-144430-50e8", "runs_index_lines": 91, "backup": {"reports/eval.json": "<sha256>", "…": "…"}},
  "note": "恢复时回灌备份文件并把 current_run_id 指针拨回；运行记录与 transcript 只追加不回滚"
}
```

**恢复（`--restore cp-01`）**：

1. 在 `out/agent/*/checkpoints/` 下查找 `<cp_id>.json`；同 id 存在于多个会话时**取 `created_at` 最新的**（返回里 `matched_checkpoints` / `other_matches` 说明命中数），也可用 `--session <sid 或后缀>` 精确指定；找不到 → 退出码 5 `CHECKPOINT_NOT_FOUND`。
2. 逐文件从 `checkpoints/cp-XX/files/<rel>` 回灌到仓库，并复算 sha256 与 `before.backup` 比对：备份缺失 → `BACKUP_MISSING`（5）；不一致 → `RESTORE_HASH_MISMATCH`（5）。
3. 把该会话 `state.json` 的 `current_run_id` 拨回 `before.current_run_id`，记 `last_restored`。
4. 在 `transcript.jsonl` 追加一条 `checkpoint_restored`（`cp_id / restored_files / current_run_id / previous_run_id / note`），同时写 `out/telemetry/events.jsonl`。**原有日志不删改**；`out/runs/*` 工单与索引、`out/mcp_jobs/*` 作业记录均不回滚（只追加），因此历史失败仍可追溯。

> 恢复后 `reports/` 回到构建前快照，与 `out/runs/index.jsonl` 相比可能缺少最近的 run 行——需要时重新执行一次 `build_reports`（会先审批）即可。

## 5. 产物与字段

**目录**：`out/agent/<session_id>/`（`session_id = agent-<UTC 紧凑时间>-<hex4>`，如 `agent-20261223T144431Z-563d`）

- `transcript.jsonl`：每行 `{ts, event, version, user_id, session_id, …}`，只追加。事件：`agent_session_started` → `plan_created` → 每步 `step_started` / `tool_called`（只读步骤与写步骤成功调用）/ `step_finished`，写步骤另有 `checkpoint_created`、`approval_shown`、`approval_approved` 或 `approval_rejected`，最后 `session_finished`；恢复时追加 `checkpoint_restored`。
- `state.json`：`session_id / mode / goal / current_run_id / created_at / updated_at / last_checkpoint / last_restored`。`current_run_id` 在 `job` 终态或 `get_run` 返回新 `run_id` 时推进。
- `checkpoints/cp-XX.json` 与 `checkpoints/cp-XX/files/…`。

**`--json` 摘要**（单行 JSON，stdout 唯一输出）：

| 字段 | 说明 |
|---|---|
| `ok` / `exit_code` | 成功判定与进程退出码一致 |
| `mode` | `plan` / `act` |
| `session_id` / `goal` / `template` / `note` | 会话与路由结果 |
| `steps[]` | `{id, tool, risk, title, status(ok/rejected/skipped/planned/error), approval(not_required/not_requested/approved/rejected), ok, detail, cp_id, error_code}` |
| `result.run_id / verdict / verdict_word / unknown_reason` | run 模板的工单与判定（`unknown` 时带原因，如 `no_gt`） |
| `result.equivalence / equivalence_word / compare_summary` | compare 模板的三态与差异摘要 |
| `result.pages` | build_reports 模板生成的页面列表（11 页） |
| `result.current_run_id` | 会话结束时的 run 指针 |
| `checkpoints` | 本会话创建的检查点 id 列表 |
| `transcript` / `state_file` | 相对仓库根的文件路径 |

**退出码**：

| 码 | 含义 |
|---|---|
| 0 | 所有步骤成功（含拒绝之外的正常完成） |
| 2 | 用法错误（缺 `--goal`、`--params/--overrides` 非法 JSON） |
| 3 | 有写步骤被审批拒绝（`approval_rejected`，工作区未产生写入） |
| 4 | 有步骤执行失败（MCP/工具返回错误，或作业终态为 `failed/cancelled/interrupted`；失败作业若已落 failed 工单，摘要仍带 `run_id`，`verdict=null`） |
| 5 | 检查点错误（`CHECKPOINT_NOT_FOUND` / `BACKUP_MISSING` / `RESTORE_HASH_MISMATCH` / `CHECKPOINT_INVALID`） |

## 6. 埋点与隐私（PRD §11）

以下 5 类事件同时写入 `out/telemetry/events.jsonl`（其余事件只进 transcript）：

| 事件 | 关键字段 |
|---|---|
| `agent_session_started` | `mode`、`goal`、`yes` |
| `approval_shown` | `tool`、`step_id`、`risk`、`summary`（变更摘要） |
| `approval_approved` / `approval_rejected` | `tool`、`step_id`、`how ∈ {auto_yes, interactive_yes, interactive_no, no_input}` |
| `checkpoint_restored` | `cp_id`、`restored_files`、`current_run_id`、`previous_run_id`、`note` |

每条事件带 `ts / event / version=1.3.0 / user_id / session_id`。路径只出现仓库相对路径或 basename，不写绝对路径；不记录点云内容与指标原始数组。

## 7. 技能（`skills/`）

| 技能 | 用途 |
|---|---|
| `skills/defect-eval/SKILL.md` | 缺陷评测：判定口径（`unknown_reason` 顺序）、对比三态、报告落盘 |
| `skills/param-sweep/SKILL.md` | 参数扫描：读 `param-schema`、小批量逐组审批、digest 三态判读 |
| `skills/failure-review/SKILL.md` | 失败实例回流：`eval.json` / `reports/raw/instances_*.jsonl` 定位 fp/fn 与六分类归因 |

技能是流程文档（不含可执行代码），Agent 的确定性规划器不解析它们；带模型的客户端可把对应 `SKILL.md` 作为上下文，再按其中命令走 `pcdv_agent.py` / MCP。见 `skills/README.md`。

## 8. 自检

```bash
python tools/agent/selftest.py
```

覆盖 73 项断言（真实启动 MCP server 与 CLI 作业，约 10~15s）：Plan 零写入（快照比对 run/job 目录数、索引行数、报告页 sha256）；Act `--yes` 全链路（`source=mcp` / `session_id=mcp-*` / 检查点 / 指针推进）；stdin `n` 与空输入拒绝（exit 3、无新增 run/job、报告哈希不变、`how` 字段）；交互 `y` 批准（提示不污染 JSON stdout）；参数越界导致作业失败（exit 4、`job` 步骤 `error/PARAM_INVALID`、failed 工单留痕、索引 +1）；compare / status / discovery 只读模板；构建报告的检查点备份 19 个文件且副本可校验；`--restore` 取最新会话、回灌 sha 一致、`--session` 精确指定、指针回拨、日志只追加；错误路径 exit 5 / exit 2；transcript / telemetry 事件与字段、无绝对路径。预期输出 `SELFTEST 73 PASS 0 FAIL`，退出码 0。

## 9. 边界与排障

- **不是对话式助手**：不接大模型，不理解模板之外的目标；匹配不到写模板时退化为只读 `discovery`（`template` 字段会说明）。
- **JSON 输出纯净**：`--json` 时审批提示在 stderr、计划/步骤进度不打印；若自行加 `--verbose` 等脚本外包装，注意不要混入 stdout。
- **`--yes` 的边界**：只批准本会话的写步骤；不会放宽 MCP 的路径白名单；`--read-only` 的 MCP 拒绝仍会以步骤 `status=error`、退出码 4 呈现。
- **检查点重名**：`cp-01` 是会话内编号，跨会话重名；脚本里做恢复请带 `--session`，或直接用摘要里 `session_id` + 该会话 `checkpoints/cp-01.json`。
- **恢复范围**：只回灌检查点备份的文件（构建报告 19 个）；不删除恢复后新增的 run/job 目录，不截断 `out/runs/index.jsonl`（刻意保持审计可追溯）。
- **Qt 运行时**：`pcdv_cli.exe` 依赖 `Qt6Core.dll`，MCP 会从 `scripts/build.sh` 的 `QT="..."` 或 `PCDV_QT_BIN` 找 Qt `bin` 目录注入子进程 PATH；若报 `exit 127`，检查 `out/bin/pcdv_cli.exe` 是否存在、Qt 路径是否变化。
- **作业失败与超时的区别**：`submit_run` 成功只代表作业已提交。作业终态 `failed`（如 CLI `PARAM_INVALID` / `ALGO_FAILED`）时 `job` 步骤为 `error`、退出码 4，`pcdv_cli` 已落一条 `status=failed` 工单（摘要里带 `run_id`，`verdict=null`）。而 `--wait-seconds` 到时仍在 `running` 不算失败：`job` 步骤仍 `ok`、`result.run_id` 为空、`current_run_id` 未推进——稍后用 `python tools/agent/pcdv_agent.py --goal "最近有什么运行记录" --json` 或 MCP `job poll` 继续看，不要重复提交（会触发 `-32011 BUSY`）。

## 10. 与内置 AI 助手 / AI MCP 的关系（v1.5）

- `pcdv_agent.py`（本文档）是**无模型**的确定性 Agent：关键词 → 固定模板，所有调用经 `tools/mcp/pcdv_mcp.py`。
- `tools/ai/pcdv_ai.py` 是**可带模型**的 AI 助手内核（OpenAI 兼容工具调用 + 离线确定性路由 + 审批 + 审计），桌面端经 `--bridge` 使用；没有密钥时同样可跑确定性指令。
- 两者共享：只读实现口径（`tools/ai/runs.py` 直接复用 `pcdv_mcp.py` 的 run 读取与 `canonicalDigest`）、写操作必须审批、审计只记参数键不记密钥/点云。
- 外部 Agent 可用第二个 MCP server `tools/mcp/pcdv_ai_mcp.py`（10 工具：工作区/解释运行/参数快照/技能/报告，见 `docs/mcp.md` §8 与 `docs/ai-features.md`）。
