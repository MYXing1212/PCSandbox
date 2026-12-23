---
name: defect-eval
description: 跑一次缺陷检测并正确解读判定（pass/fail/unknown）、对比两次运行、把结果落进报告页
version: 1.0
risk: read-then-write-with-approval
tools: [list_algorithms, get_algorithm, submit_run, job, get_run, compare_runs, list_reports, build_reports]
---

# 缺陷评测（defect-eval）

## 适用场景

- 想在某个工业样本上验证一个缺陷检测算法（`defect.surface-residual` / `defect.pointnet2-seg` / `defect.anomaly-3d` / `defect.normal-anomaly` / `defect.instance-seg` / `defect.multimodal-seg`）。
- 需要判断两次运行是否「真的」一致（配置没变、结果没变），而不是靠肉眼看指标。
- 要把结果沉淀到 `reports/eval.html` 与 `reports/runs.html`。

## 口径速查

- 判定 `verdict.result ∈ {pass, fail, unknown}`：`fail` 优先于 `indeterminate`；`verdict` 的 `unknown_reason` 固定顺序为 `no_acceptance → no_gt → missing_metric → no_threshold → non_finite`。
- `defect` 家族验收 `required = [precision, recall, f1]`（来自 `models/algorithms.manifest.json` 的 acceptance 字段），阈值可由 `--overrides` 覆盖。
- **没有 GT 时判定是 `unknown`（`no_gt`），不是 pass**。`defect.surface-residual` 的默认样本 `flange_pipe.xyz` 不带 GT，跑出来就是 `unknown/no_gt`；要出 pass/fail 需提供 GT（manifest `inputs` 含 `gt` 时用 `--secondary <GT 标签文件>`）或显式 `--overrides` 给阈值；两者都没有时规范行为就是 `unknown/no_gt`。
- 一致性核对 `canonicalDigest` 只取 `{algo_id, backend, params_expanded, inputs[].hash, metrics}`，剔除键名以 `_ms` 结尾及 `timestamp/device/device_text/run_id/session_id`；三态：`strict`（全量哈希）/ `sampled`（抽样哈希）/ `different`。`strict` 才能说「结果一致（严格）」。

## 前置检查（只读）

```bash
# 1) 服务可用、算法清单与验收家族
python tools/mcp/pcdv_mcp.py --read-only --caller defect-eval   # tools/list → 10 个工具
# 或直接 CLI：
out/bin/pcdv_cli.exe list-algos --json
out/bin/pcdv_cli.exe param-schema defect.surface-residual
```

看 `plan-only` 计划（零写入，MCP 以 `--read-only` 启动）：

```bash
python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测" --plan-only --json
```

期望 `template=run`，5 步：`list_algorithms → get_algorithm → submit_run(planned) → job(skipped) → get_run(skipped)`，且 `checkpoints=[]`、`out/runs` 无新增目录。

## 执行步骤

1. **确认目标与样本**（只读）：读 `out/runs/index.jsonl` 最近几条，确认样本名、算法、期望阈值；样本一律在仓库 `samples/` 下，路径只写相对路径。
2. **提交推理（写，需审批）**：
   ```bash
   # 交互审批（推荐；提示在 stderr/stdout，输入 y 才执行）
   python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测"

   # 明确知道后果时可自动批准（CI 用）
   python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测" --yes --json

   # 指定算法 / 样本 / 后端 / 参数覆盖
   python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测" \
     --algo defect.surface-residual --input samples/industrial/flange_pipe.xyz \
     --backend ort --params '{"<key>": 0.2}' --yes --json
   ```
   写步骤会先创建检查点（`out/agent/<session>/checkpoints/cp-01`），展示变更清单，再等 y/N。拒绝时退出码 3，不产生 run/job 目录。
3. **等作业结束**：`submit_run` 立即返回 `job_id`，Agent 自动 `job poll` 到终态（`succeeded/failed/cancelled`）。也可单独调 MCP `job`（`{"job_id":"...","action":"poll"}`）。同一时刻只允许一个运行中作业，冲突返回 `-32011 BUSY`，不会排队也不会新建 run 目录。
4. **读工单**：`out/runs/<run_id>/run.json`（`schema: pcdv.run/1`），关注：
   - `source=mcp`、`session_id=mcp-*`、`status=succeeded`、`duration_ms`；
   - `inputs[].hash_mode`（抽样默认 / `--full-hash` 为 `full`）；
   - `metrics.metrics[]` 里 `precision / recall / f1`；
   - `verdict.result` 与 `verdict.unknown_reason`（`unknown` 时）。
5. **看 unknown 原因**：`no_gt` → 补 `--secondary` GT；`no_acceptance` → 该算法家族未配置验收（如 `measure.primitive-seg`）；`missing_metric` → 算法未产出 required 指标（如 `measure.dimensions` 缺 `aabb_*_dev`）；`no_threshold` → 需要 `--overrides`；`non_finite` → 指标 NaN/Inf，先查算法输出。
6. **对比（只读）**：
   ```bash
   python tools/agent/pcdv_agent.py --goal "对比最近两次运行" --json
   ```
   返回 `equivalence ∈ {strict, sampled, different}` 与逐项差异摘要（backend/algo/params/inputs/metrics/verdict）。需要指定两条时用 MCP `compare_runs {"run_id_a":"...","run_id_b":"..."}`。
7. **落报告**（写，需审批）：
   ```bash
   python tools/agent/pcdv_agent.py --goal "重建报告" --yes --json
   ```
   看 `reports/eval.html`（逐点二值 / 多类 / PR / 实例 / 六分类）与 `reports/runs.html`（运行列表与 digest 三态）。

## 验收

- `run.json` 存在，`status=succeeded`，`source=mcp`，`session_id=mcp-*`；`out/runs/index.jsonl` 末尾新增一行，与 `run.json` 的 `run_id/verdict/metrics_flat` 一致。
- 判定自洽：`fail` 优先；`unknown` 必有 `unknown_reason`；`pass/fail` 时 `verdict.actual` 与非空阈值一致。
- 对比：同配置重复运行应得 `strict`（`--full-hash` 全量哈希时）；不同参数得 `different`；`sampled` 仅出现在未用 `--full-hash` 且抽样哈希一致时，文案必须是「结果一致（抽样）」，不得写成「严格」。
- Agent 摘要 `ok=true`、`exit_code=0`，`steps` 中 `submit_run.approval=approved`、`cp_id=cp-01`；审批被拒绝时 `exit_code=3` 且工作区无新增 run/job 目录。
- 报告重建成功（11 页），`reports/eval.html` 可读、无未闭合标签。

## 禁止事项

- 不要把 `unknown`（尤其 `no_gt`）当作通过；不要为了出 `pass` 而伪造 `aabb_*_dev` 指标或删改样本。
- 不要直接手写 / 修改 `out/runs/` 下的工单与索引；一切经 `pcdv_cli` / MCP，保证判定与 digest 可复算。
- 不要修改 `samples/`、算法模型与 `models/algorithms.manifest.json` 来迎合结果；参数变化走 `--params`。
- 不要在 `--json` 的 CI 调用里吞掉退出码（0 成功 / 2 用法 / 3 拒绝 / 4 步骤失败 / 5 检查点错误）。
- 不要把点云内容、文件绝对路径或指标原始数组写进埋点 / 审计（PRD §11）。

## 相关文件

- `docs/mcp.md`（工具清单、作业模型、错误码、审计）
- `docs/agent.md`（Plan/Act、审批、检查点与恢复）
- `tools/agent/pcdv_agent.py`、`tools/agent/selftest.py`
- `pipeline/RunStore.cpp`（`canonicalDigest` / `evalVerdict` 口径来源）、`reports/eval.html`、`reports/runs.html`
