---
name: param-sweep
description: 按 manifest 参数 schema 做小范围参数扫描，用 digest 三态与指标差异判断参数是否真的起作用
version: 1.0
risk: small-batch-writes-with-approval
tools: [get_algorithm, list_runs, submit_run, job, get_run, compare_runs, build_reports]
---

# 参数扫描（param-sweep）

## 适用场景

- 想确认某个参数（如 `defect.surface-residual` 的 `defect_depth`、`min_cluster_points`，`denoise.sor` 的 `knn`、`std_mul`）对结果的实际影响。
- 调参后要判断是「结果变了」还是「只是耗时变了」；避免把噪声当收益。
- 为 `docs/research` 或毕设实验记录一组可复现的对照运行。

## 口径速查

- 参数来源只有一个：`models/algorithms.manifest.json` → `params`（`key/type/default/min/max/label/unit`），用 CLI `param-schema <algo>` 或 MCP `get_algorithm` 读；**不要猜参数名**，越界会被 `PARAM_INVALID`（CLI 退出码 5）拒绝。
- 扫描前固定：`backend`、样本、是否 `--full-hash`。一次只改一组参数，组数建议 ≤ 5，组间人工审批。
- 两次运行对比看 `canonicalDigest` 三态：`strict` / `sampled` / `different`。注意 digest **不含** `duration_ms`、`device`、`run_id`、`session_id` 等易变字段，但**包含** `params_expanded`、`inputs[].hash`、`metrics`。
- 参数值没变 → `params_changed=false`；参数变了但 `metrics` 全等且 `params_expanded` 不变 → 可能参数未生效，回查 schema 与后端实现。
- 默认输入哈希是抽样（`hash_mode=sampled`）；样本小（< 50 万点）时加 `--full-hash` 换取 `strict` 口径。

## 前置检查（只读）

```bash
# 读参数 schema（CLI 最直接；也可 MCP get_algorithm）
out/bin/pcdv_cli.exe param-schema defect.surface-residual
# 记下要扫的 key、default、min/max，先确认默认值能跑通一次
python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测" --plan-only --json
```

基线：`python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测" --yes --json`，记下 `result.run_id`、`verdict`、`unknown_reason`、`metrics`。

## 执行步骤

1. **列扫描表**（写在会话里，不进代码）：key、基线值、候选值、期望影响、是否在 min/max 内。
2. **逐组执行**（每组一次写审批；Agent 会为 `submit_run` 建检查点）：
   ```bash
   python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测" \
     --params '{"defect_depth": 0.20}' --full-hash --yes --json
   ```
   每组记录：`result.run_id`、`result.verdict`、`result.unknown_reason`、`steps[submit_run].cp_id`。
3. **对比**（只读，任选其一）：
   ```bash
   # 最近两次运行
   python tools/agent/pcdv_agent.py --goal "对比最近两次运行" --json
   # 指定两条（MCP）：compare_runs {"run_id_a":"...","run_id_b":"..."}
   ```
   看 `equivalence`、`diff.params_changed`、`diff.metrics_changed`、`diff.inputs`、`diff.verdict_changed`，以及 `a/b` 两侧 `digest.strict`。`different` 时用 `summary` 里的「参数差异 N 项、指标差异 M 项、输入哈希差异 K 项」定位；一致时摘要会写明「参数、指标与输入哈希均一致（输入 N 个，哈希模式 …）」。
4. **判读**：
   - `strict` 且 `params_changed=false`：同配置复现成功（确定性）。
   - `different` 且仅 `params_changed` + `metrics_changed`：参数生效，按指标选优。
   - `different` 但 `metrics_changed` 为空：参数只影响中间量 / 耗时，不改变最终指标。
   - `sampled`：确认是否漏了 `--full-hash`；汇报时必须写「抽样一致」，不能写成严格一致。
5. **落报告**（写，需审批）：`python tools/agent/pcdv_agent.py --goal "重建报告" --yes --json`，在 `reports/runs.html` 的「确定性核对」分组里看同算法多组运行的 digest。

## 验收

- 每组一条 `out/runs/r-*/run.json`，`source=mcp`，`params.expanded` 能对上扫描表的最终值（默认值 + 覆盖值）。
- 基线 + 每组均有 `run_id`，对比摘要可复述：哪组与基线 `different`、差异在参数还是指标、指标变化方向。
- `--full-hash` 组 `inputs[].hash_mode=full`；未加时为 `sampled`，文案不得混用。
- 任何一组失败（`PARAM_INVALID` / 算法失败）都要保留记录，不删除、不重试到「看起来对」为止。
- 报告重建成功，`reports/runs.html` 出现对应 run 行。

## 禁止事项

- 不要写脚本绕过审批一次性提交几十组；不要并发提交（MCP 单飞行锁会 `-32011 BUSY`）。
- 不要改 `models/algorithms.manifest.json` 的 schema / 阈值或样本内容来让扫描「通过」。
- 不要只挑 `f1` 最高的那组汇报而不说明其余组的差异；不要把 `unknown` 组混入结论。
- 不要用 `--params` 改未声明的 key（会被拒），也不要改评测口径（`eval_metrics.py` 的阈值）来美化结果。

## 相关文件

- `models/algorithms.manifest.json`（参数与验收 schema）
- `cli/main.cpp`（`param-schema` / `--params` / `--overrides` 解析）
- `pipeline/RunStore.cpp`（`canonicalDigest` 剔除键与三态）
- `skills/defect-eval/SKILL.md`（判定与报告口径）
