---
name: failure-review
description: 从 eval.json 与实例导出定位漏检/误检/漏配，区分评测口径问题与算法问题，并沉淀回归样例
version: 1.0
risk: read-only-analysis
tools: [list_runs, get_run, compare_runs, read_report, list_reports]
---

# 失败实例回流（failure-review）

## 适用场景

- `reports/eval.html` 里实例级 `tp/fp/fn` 不理想（例：surface_residual `gt=2 / pred=12 / tp=2 / fp=10 / fn=0`，`mean_iou=0.468`），要定位是过分割、误检还是 GT 覆盖问题。
- 六分类对比出现 `hitmiss` / `misshit` / `missmiss`，需要说清「谁漏了、漏在哪类缺陷」。
- 想为下一轮调参或回归测试准备一组可复现的失败样例（不改动 `samples/` 原始样本）。

## 口径速查（来自 `tools/reportgen/eval_metrics.py`）

- 实例切分：体素边长 `voxel_mm=4.0`，连通分量最少 `min_points=3`；匹配：`instance_iou=0.10`，`hithit_eps=0.02`；正类规则：`label > 0`。
- 类别名：`0=背景, 1=凹坑, 2=划痕, 3=实例3, 4=实例4`。
- 逐点二值：`tp/fp/fn/tn`、`precision/recall/f1`、`auroc`、`pr_auc`、`curve`；多类：`matrix` + `per_class`。
- 实例级：`gt_instances / pred_instances / matched / tp / fp / fn / precision / recall / f1 / mean_iou`（六算法各一组）。
- 六分类（A = `compare.a_key`，默认 `surface_residual`；B = `compare.b_key`，默认 `pointnet2_gt`）：
  - `hithit`：两侧都命中（A IoU 比 B 高 > 0.02 记 `hithit_plus`，B 比 A 高 > 0.02 记 `hithit_minus`）；
  - `hitmiss`：A 命中、B 未命中；`misshit`：A 未命中、B 命中；`missmiss`：两侧都未命中；
  - `total` 必须等于 GT 实例数，`cross_check_ok=true` 才说明切分与对比自洽。
- 单实例记录在 `reports/raw/instances_<key>.jsonl`（`schema: pcdv.instances/1`，字段 `instance_id / pred_id / iou / match / label / source`）。

## 分析步骤（全部只读）

1. **取数**：
   ```bash
   out/bin/pcdv_cli.exe runs --limit 5 --json          # 最近工单
   python -c "import json;e=json.load(open('reports/eval.json',encoding='utf-8'));print(e['schema'],e['thresholds'])"
   ```
   或用 MCP：`list_runs {"algo_id":"defect.surface-residual","limit":5}`、`get_run {"run_id":"..."}`、`read_report {"page":"eval.html","query":"实例级"}`。
2. **先看口径是否自洽**：`compare.cross_check_ok` 必须为 `true`；`instances[].gt_instances` 是否与 GT 标签中的实例数一致；`pred_file` 是否指向本次运行的预测文件（不一致时先重新生成 `eval.json`）。
3. **分类统计**：按 `instances[].fp`（过分割 / 噪声簇）与 `fn`（漏检）排序；fp 远大于 fn 时优先怀疑 `min_cluster_points` / `defect_depth` / 法向阈值；fn 多时查 `capture_radius` / `normal_angle_deg`。
4. **逐实例定位**：读 `reports/raw/instances_<key>.jsonl`，按 `match` 分组：
   - `fp`（`source=pred`）：`instance_id=pred-XX`，无对应 GT；看点数 `points` 是否接近 `min_points`（3~8 点的簇多半是噪声）。
   - `fn`（`source=gt`）：GT 实例没有任何 pred 命中。
   - `tp`：记录 `iou`，低于 0.3 说明形状/范围偏差大，属于「命中但质量差」。
5. **六分类归因**：读 `compare.rows[]`，`category=hitmiss` 的 GT 实例说明 A 独有命中；`missmiss` 说明当前两个算法都没覆盖，应作为重点漏检样例。
6. **形成结论**：写清「算法 / 参数 / 样本 / GT」四类原因各占哪些实例，并给出下一步（通常是 `skills/param-sweep/SKILL.md` 里的一组参数候选，或换后端重跑一次）。
7. **沉淀回归样例**（不修改 `samples/`）：
   - 只记录引用：`run_id`、`algo_id`、示例 `gt_instance` / `pred_id`、`points`、`iou`、`category`；
   - 如需新样本，放 `samples/regression/` 并在提交说明里写明来源与预期（不覆盖原始 `samples/industrial/`）；
   - 重新计算评测并重建报告：`python tools/reportgen/eval_metrics.py && python tools/reportgen/build_reports.py`，或经 Agent 审批后执行 `build_reports`。

## 验收

- 结论能逐条回溯到 `eval.json` 的字段或 `reports/raw/instances_*.jsonl` 的记录（给出 `instance_id`/`run_id`）。
- `cross_check_ok=true`，`categories` 四项之和等于 `total`。
- 若跑过对照重算：重算前后 `eval.json` 的 `binary` / `instances` 变化有对照说明（改了哪个参数、哪个指标变化）。
- 报告页 `reports/eval.html` 与 `reports/runs.html` 反映的是最后一次重算结果（不出现旧数字）。

## 禁止事项

- 不要为了让 `f1` 好看去改 `eval_metrics.py` 的阈值（`voxel_mm=4.0` / `min_points=3` / `instance_iou=0.10` / `hithit_eps=0.02`）或正类规则；口径如需变更，必须单独提案并同步更新 `thresholds` 字段与文档。
- 不要修改 / 删除 `out/runs/` 里的失败工单、`reports/raw/instances_*.jsonl` 或 `reports/eval.json` 里的记录来「清理」失败；历史只追加。
- 不要把 `unknown` 判定（`no_gt` / `missing_metric` 等）当作算法失败；先看 `verdict.unknown_reason`。
- 不要在报告或埋点里写入样本的绝对路径或点云内容（§11）。

## 相关文件

- `tools/reportgen/eval_metrics.py`（口径与导出）、`reports/eval.json`、`reports/raw/instances_*.jsonl`
- `reports/eval.html`、`reports/runs.html`
- `skills/defect-eval/SKILL.md`、`skills/param-sweep/SKILL.md`
- `docs/PRD-v1.3-runs-mcp-agent.md` §8F / §11
