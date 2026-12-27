# MCP 数据服务（`tools/mcp/pcdv_mcp.py`）

> v1.3 迭代 4 · 契约依据 `docs/PRD-v1.3-runs-mcp-agent.md` §7.4 / §8F / §11，设计参考 `docs/research/desktop-ai-tooling-benchmark.md`（Rerun catalog MCP、FiftyOne MCP 工具治理）。

CloudSentry 通过一个**纯 Python 标准库**的 stdio MCP server（JSON-RPC 2.0，行分隔）把「算法清单 / 运行工单 / 判定与 digest / 报告 / 推理提交」暴露给任意 MCP 客户端（Cline、Claude Desktop、自写的 Agent 或 CI 脚本）。服务端只做协议与治理，算法执行统一转给 `out/bin/pcdv_cli.exe`，保证 UI、CLI、MCP 走同一份 manifest、判定（`evalVerdict`）与落盘（`RunStore`）。

```
MCP 客户端 ──stdio JSON-RPC──▶ pcdv_mcp.py ──┬─ 直接读：models/algorithms.manifest.json
                                             │         out/runs/*、reports/*
                                             ├─ pcdv_cli.exe run/param-schema/runs（唯一执行面）
                                             ├─ 审计 out/audit/mcp-audit.jsonl
                                             └─ 埋点 out/telemetry/events.jsonl
```

## 1. 启动与客户端配置

```bash
# 只读（推荐给「查数据/读报告」的会话，写工具一律 -32012）
python tools/mcp/pcdv_mcp.py --read-only --caller cline

# 可写（可提交推理、可重建报告）
python tools/mcp/pcdv_mcp.py --caller my-agent
```

| 参数 | 默认 | 说明 |
|---|---|---|
| `--root <dir>` | `tools/mcp` 上两级 | 仓库根（决定 manifest / runs / reports / out 位置） |
| `--read-only` | 关 | 写工具（`submit_run` / `build_reports` / `job(action=cancel)`）一律拒绝并留审计 |
| `--caller <name>` | `$PCDV_MCP_CALLER` 或 `unknown` | 审计归属名，**仅记录不做鉴权**（无账号体系） |
| `--allow-root <dir>` | 仅仓库根 | 可重复；输入路径必须落在允许目录内 |
| `--audit <path>` | `out/audit/mcp-audit.jsonl` | 审计追加写路径 |
| `--qt-bin <dir>` | 自动探测 | `pcdv_cli.exe` 依赖 `Qt6Core.dll`；缺省从 `scripts/build.sh` 的 `QT="..."` 取 `bin`，也可用环境变量 `PCDV_QT_BIN` |
| `--no-telemetry` | 关 | 不写 `out/telemetry/events.jsonl` |

环境变量：`PCDV_MCP_CALLER`（审计归属）、`PCDV_USER_ID`（埋点 user_id，默认 `local`）、`PCDV_QT_BIN`、`PCDV_MCP_SESSION`（覆盖会话 ID，默认 `mcp-<UTC>`）、`PCDV_MCP_PATH_PREPEND`（追加到子进程 PATH 前缀）。

MCP 客户端配置示例（Claude Desktop / Cline 的 `mcpServers` 段，路径改成你的仓库位置）：

```json
{
  "mcpServers": {
    "pcdv-data": {
      "command": "python",
      "args": ["E:/Hexagon/ni_ai/tools/mcp/pcdv_mcp.py", "--read-only"],
      "env": {
        "PCDV_MCP_CALLER": "cline",
        "PCDV_USER_ID": "engineer-a"
      }
    }
  }
}
```

> 需要 Agent 提交推理时去掉 `--read-only`（或另配一个可写实例，例如 `pcdv-data-rw`），并让客户端对写工具做人工审批（`tools/call` 的 `annotations.readOnlyHint=false` 可直接驱动客户端的批准提示）。

## 2. 工具清单（10 个，动态生成，不手写 18 个算法工具）

| # | 工具 | 风险 | 只读安全 | 作用与要点 |
|---|---|---|---|---|
| 1 | `list_algorithms` | read | 是 | 列 18 个算法摘要（家族 / 风险 / 后端 / 验收 required）；`query` 关键词匹配 id/名称/描述，`family`/`risk` 过滤 |
| 2 | `get_algorithm` | read | 是 | 单个算法 manifest 条目 + 参数 schema（`pcdv_cli param-schema`：type/default/min/max/unit）+ 验收规则 + hash 策略 |
| 3 | `list_runs` | read | 是 | 读 `out/runs/index.jsonl`（最新在前）；按 `algo_id`/`status`/`verdict`/`source`/`session_id` 过滤；返回摘要与主指标，完整指标用 `get_run` |
| 4 | `get_run` | read | 是 | 读 `run.json` 全文 + `canonicalDigest`（`strict`/`hash_modes`/算法说明）+ 产物存在性 + `metric_keys` |
| 5 | `compare_runs` | read | 是 | 两条 run 的三态一致性（`strict`/`sampled`/`different`，文案「结果一致（严格）/（抽样）/不同」）+ 参数、输入、指标差异明细 |
| 6 | `list_reports` | read | 是 | 列 `reports/*.html`（title/大小/更新时间）与 `eval.json` / `probe_result.json` / `iterations.json` 摘要 |
| 7 | `read_report` | read | 是 | 读报告页正文（去标签纯文本）；`query` 按行检索片段（最多 15 条），`max_chars` 截断（默认 4000） |
| 8 | `submit_run` | write | 否 | 异步提交推理：校验参数后立即返回 `job_id`；运行进程为 `pcdv_cli run --source mcp --session <id> --json` |
| 9 | `job` | write | `poll` 安全 | `action=poll`（默认）返回状态/`run_id`/`verdict`/结果；`action=cancel` 终止运行中任务（**不产生 run 工单**） |
| 10 | `build_reports` | write | 否 | 运行 `eval_metrics.py` + `build_reports.py`，返回页面清单与摘要 |

- **兼容别名**：`run_algorithm` → `submit_run`（不出现在 `tools/list`，避免超过「每 server ≤10、两 server 合计 ≤15」上限）。
- **命名对应 PRD**：PRD §7.4 的 `submit_run{full_hash:true}` 即工具 8；§8F 的 poll / cancel 收敛为工具 9 的 `action`（保持 10 个工具上限）。
- **清单开销**：`tools/list` 全量 4,776 字符（含 JSON Schema 与中文描述，`_meta.chars` 实测）；`params={"query":"report"}` 时只返回 3 个工具（约 1.1k 字符）。相比 FiftyOne 21,777 tokens 的全量算子清单，量级已受控；若需要严格 <1k tokens，可继续压缩 schema 描述或只用 `query` 拉子集。
- **MCP 规范边界**：只实现 tools（+ 空的 `resources/list`、`prompts/list` 占位）；**不采用 sampling**（规范 2026-07-28 已弃用）。工具结果统一为 `content:[{type:"text", text:<JSON>}]`，业务错误用 `isError:true` + 结构化 JSON（`{ok:false,error_code,error}`），协议/策略拒绝用 JSON-RPC error。

### 2.1 常用调用示例（JSON-RPC 行）

```json
{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"cline","version":"1"}}}
{"jsonrpc":"2.0","id":2,"method":"tools/list","params":{"query":"run"}}
{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"list_algorithms","arguments":{"query":"缺陷"}}}
{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"submit_run","arguments":{"algo_id":"defect.surface-residual","input":"samples/industrial/flange_pipe.xyz"}}}
{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"job","arguments":{"job_id":"j-20261223-143901-3567","action":"poll"}}}
{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"compare_runs","arguments":{"run_id_a":"r-20261223-143902-d863","run_id_b":"r-20261223-143902-d863"}}}
```

## 3. 作业模型（异步 + 单飞行锁）

- `submit_run` 校验算法/输入/路径后生成 `job_id = j-<UTC>-<4hex>`，落 `out/mcp_jobs/<job_id>/job.json`，`Popen` 启动 `pcdv_cli.exe run ... --json`，**立即返回** `{"state":"running","job_id":...}`（可选 `wait_ms` 同步等待，供简单脚本用，默认 0）。
- **单飞行锁**：同一时刻只允许一个 `running` 作业。再次 `submit_run` 立即返回 JSON-RPC 错误 `-32011 BUSY`（`data.job_id` 指向当前作业），不排队、不新建 run 目录。服务重启后，遗留的 `running` 作业在启动时被标为 `interrupted`（`error="server_restart"`）解锁。
- 作业状态：`running → succeeded | failed | cancelled | interrupted`；`job(action=poll)` 返回 `terminal`、`run_id`、`verdict`、`verdict_word`、`duration_ms`、`error`、`error_code` 与 `result`（`pcdv_cli` 的 JSON 输出）。
- `job(action=cancel)`：置 `cancel_requested` 并终止子进程 → 状态 `cancelled`（`error="cancelled_by_client"`）；被取消的任务**不产生 run 工单**（`run_id=null`）。
- 成功提交的 run：`source="mcp"`、`session_id="mcp-<UTC>"`（同一个 MCP server 进程共用一个会话 ID）、`params.expanded` 为 `pcdv_cli` 归一化后的参数快照、`verdict` 由 `evalVerdict` 给出（读路径与 UI 完全一致）。
- `full_hash:true` 透传 `pcdv_cli run --full-hash`（忽略 `manifest.hash.full_point_limit` 的抽样门槛，`inputs[].hash_mode="full"`）。
- 退出码映射：`pcdv_cli` 0 → succeeded；5（`PARAM_INVALID`）→ failed + `error_code="PARAM_INVALID"`（仍写入一条 failed run 留痕）；3 → failed；其它/异常 → failed + `CLI_FAILED`。

`job.json` 字段：`job_id, state, created_at, updated_at, session_id, caller, algo_id, input, secondary, params, preset, overrides, backend, full_hash, out_ply, pid, exit_code, run_id, verdict, verdict_word, duration_ms, error, error_code, cancel_requested, result`（`result` 为 `pcdv_cli --json` 原样）。

## 4. 权限、路径白名单与审计

- **每次调用现场重校验**：`--read-only` 在 `tools/call` 入口按「工具 + 实参」判定是否写操作（`submit_run` / `build_reports` / `job(action=cancel)` 为写；`job(action=poll)` 仍可在只读下用），不沿用上一次调用的缓存结果。
- **路径白名单**：`input` / `secondary` 解析后必须位于 `--allow-root`（默认仓库根）内，否则 `-32013 PATH_DENIED`；`out_ply` 只能写到 `out/` 或 `reports/`；`read_report` 的 `page` 必须匹配 `^[a-z0-9][a-z0-9._-]*\.html$` 且在 `reports/` 内。越界尝试同样写审计与埋点。
- **审计** `out/audit/mcp-audit.jsonl`（追加写，每次 `tools/call` 一行，拒绝也写）：

```json
{"ts":"2026-12-23T14:39:02.964Z","caller":"mcp-selftest","session_id":"mcp-20261223T143901Z","read_only":false,"tool":"submit_run","risk":"write","args":{"algo_id":"defect.surface-residual","input":"flange_pipe.xyz"},"entity":"algo:defect.surface-residual","result":"ok","error_code":null,"duration_ms":7}
```

  - `result ∈ {ok, error, denied}`；`error_code` 例如 `BUSY` / `PATH_DENIED` / `READ_ONLY` / `RUN_NOT_FOUND` / `PARAM_INVALID` / `ALGO_NOT_FOUND`。
  - **不记录点云内容与绝对路径**：`input`/`secondary`/`out_ply` 只留文件名，`args` 里其它字符串截断到 160 字符，点云路径不出现仓内相对路径（自检含专门的泄漏扫描用例）。
- **埋点** `out/telemetry/events.jsonl`（base 字段与 `common/Telemetry` 一致：`ts/event/version/user_id/session_id`）：
  - `mcp_tool_called`：`tool, ok, duration_ms, risk, error_code?`
  - `mcp_tool_denied`：`tool, reason (read_only | path_denied), risk`

## 5. 错误码

| 码 | 含义 | 触发 |
|---|---|---|
| `-32700` | Parse error | 非法 JSON 行 |
| `-32600` | Invalid Request | 缺 `method` 等 |
| `-32601` | Method not found | 未知 JSON-RPC 方法 |
| `-32602` | Invalid params | 未知工具名、`arguments` 非对象 |
| `-32011` | **BUSY** | 单飞行锁：已有 `running` 作业，`data={reason:"busy",job_id,algo_id}` |
| `-32012` | **READ_ONLY** | `--read-only` 下调用写工具 / 写动作 |
| `-32013` | **PATH_DENIED** | 输入路径不在 `--allow-root`、写路径不在 `out|reports`、`page` 越界 |
| `-32603` | Internal error | 未预期异常（详情写 stderr，不污染 stdout） |

工具级业务错误（`isError:true`，JSON 载荷）：`ALGO_NOT_FOUND`、`ALGO_PARAM_INVALID`（由 CLI 退出码 5 映射为 `PARAM_INVALID`）、`INPUT_NOT_FOUND`、`SECONDARY_REQUIRED`、`RUN_ID_INVALID`、`RUN_NOT_FOUND`、`JOB_ID_INVALID`、`JOB_NOT_FOUND`、`PAGE_INVALID`、`PAGE_NOT_FOUND`、`MANIFEST_MISSING`、`CLI_MISSING`。

## 6. 自检

```bash
python tools/mcp/selftest.py
# → SELFTEST 48 PASS 0 FAIL
```

自检通过真实 stdio 管道驱动两个 server 实例（可写 + `--read-only`），覆盖：握手与 `tools/list`（10 工具/风险注解/query 过滤）、`list_algorithms`/`get_algorithm`（11 参数 schema）、`list_runs`/`get_run`（digest 与 `pcdv_cli runs --json` 交叉核对）、`compare_runs` 三态、`submit_run` 异步返回 + 并发 `-32011 BUSY` + poll 到 succeeded + `source=mcp`、`full_hash` → `hash_mode=full`、cancel、`--allow-root` 路径拒绝 `-32013`、只读模式写工具 `-32012` 且不产生 run/作业目录、审计（含无绝对路径扫描、BUSY/PATH_DENIED 留痕）、埋点事件、别名 `run_algorithm`、`build_reports`、非法 JSON `-32700`、通知不回包。

## 7. 边界与排障

- **`CLI_MISSING` / 缺 `Qt6Core.dll`**：先 `sh scripts/build.sh` 生成 `out/bin/pcdv_cli.exe`；运行时若 `pcdv_cli` 报缺 Qt 运行时，设置 `PCDV_QT_BIN`（或 `--qt-bin`）指向 Qt 的 `bin` 目录；默认会自动解析 `scripts/build.sh` 里的 `QT="..."`。
- **`-32011 BUSY` 一直不释放**：`out/mcp_jobs/` 下是否有遗留 `running` 的 `job.json`（服务异常退出时子进程可能已死）；重启 server 会将其标为 `interrupted`，或直接删除该作业目录。
- **`-32013 PATH_DENIED`**：`input` 必须是仓库相对路径（如 `samples/industrial/flange_pipe.xyz`）或 `--allow-root` 允许的绝对路径；`out_ply` 只能写到 `out/`、`reports/` 下。
- **只读模式**：写工具被拒不会创建任何 `out/runs/<id>`、`out/mcp_jobs/<id>` 目录（自检断言目录数不变）。
- **未包含（后续轮次）**：F8 MCP **ui server**（无头 UI 验证：`pcdv.exe --uitest/--probe/--shot` + `--result-json`，5 个工具）不在本轮；运行中窗口实时接管按 PRD §12 仍是 P1 out-of-scope。
- **Job 取消语义**：取消是终止子进程，`pcdv_cli` 尚未来得及写 run 工单，因此取消的任务只留 `job.json`（`state=cancelled`），不出现在 `out/runs` 与历史页。

---

## 8. 第二个 MCP server：AI 服务（v1.5，`tools/mcp/pcdv_ai_mcp.py`）

与上面的「数据/执行面」正交，本 server 把 AI 子系统的上下文与产物暴露给外部 Agent（VS Code / Cline / Claude Desktop 等）。
实现见 `docs/ai-features.md` §9；纯标准库、stdio JSON-RPC 2.0、`initialize / tools/list / tools/call / ping / notifications/*`。

```bash
python tools/mcp/pcdv_ai_mcp.py --read-only --caller vscode    # 只读：写工具一律 -32012 并留审计
python tools/mcp/pcdv_ai_mcp.py --caller my-agent              # 可写：create_report / create_skill / update_skill
python tools/mcp/ai_selftest.py                                 # AI_MCP_SELFTEST 25 PASS 0 FAIL
```

| # | 工具 | 读/写 | 说明 |
|---|---|---|---|
| 1 | `get_workspace` | read | 读 `out/ai/context.json`（`pcdv.exe --ai-context` 或桌面端实时写入）；`text_only=true` 只回紧凑文本 |
| 2 | `explain_run` | read | 解释运行（省略 `run_id` 取最新）：判定/关键指标/digest/基线/`summary_zh` |
| 3 | `list_snapshots` | read | 参数快照历史（可按 `algo_id` 过滤） |
| 4 | `diff_snapshots` | read | 两版参数差异（省略 `a/b` 对比 active 与上一版） |
| 5 | `create_report` | write | 生成 `reports/ai_report_<时间戳>.html`（自包含、最多 6 张内嵌截图、可用语言按钮） |
| 6 | `read_report` | read | 读 AI 报告纯文本（`page/query/max_chars`） |
| 7 | `list_skills` | read | `skills/` 下领域技能清单 |
| 8 | `read_skill` | read | 技能全文 + `sha256` + 引用影响文件 |
| 9 | `create_skill` | write | 新建技能（校验 name/frontmatter/四章节，原子写） |
| 10 | `update_skill` | write | 修改技能（`expected_sha256` 不匹配 → `SKILL_HASH_MISMATCH`；被引用需 `confirmed_impact=true`） |

- `tools/list` 每个工具带 `annotations.readOnlyHint`（写工具为 `false`）；工具级失败用 `result.isError=true` + 结构化载荷（`SKILL_HASH_MISMATCH` / `SKILL_IMPACT_UNCONFIRMED` / `RUN_NOT_FOUND` 等）。
- 只读模式拒绝写工具用 JSON-RPC 错误 `-32012 READ_ONLY`（与 `pcdv_mcp.py` 同码）；不落盘（自检断言 reports/skills 无新增）。
- 审计 `out/ai/mcp_audit.jsonl`：`caller / tool / risk / args（截断，密钥脱敏）/ ok / error_code / duration_ms`。
- 桌面端内置助手 = 同一个 `tools/ai` 内核（`pcdv_ai.py --bridge`），因此 CLI、桌面桥、外部 MCP 三处工具行为与错误码一致。
