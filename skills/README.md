# 领域技能（skills）

本目录存放 CloudSentry 的**领域技能说明**（借鉴 Cline / Rerun 的 skills 分层）：把「怎样把一类验证任务做对」写成可复用的 Markdown 流程，供人照做，也供 Agent 在规划前读取当作上下文。

| 目录 | 技能 | 解决什么问题 | 主要工具 |
|---|---|---|---|
| `defect-eval/` | 缺陷评测 | 跑一次缺陷检测、读懂 verdict（pass / fail / unknown）、对比两次运行 | `submit_run`、`job`、`get_run`、`compare_runs`、`build_reports` |
| `param-sweep/` | 参数扫描 | 按 manifest 参数 schema 小范围扫描，判断结果是否真正变化 | `get_algorithm`、`submit_run`、`compare_runs` |
| `failure-review/` | 失败实例回流 | 从 `eval.json` 与实例导出定位漏检 / 误检，沉淀回归样例 | `read_report`、`list_runs`、`get_run`、`eval_metrics.py` |

## 约定

- 每个技能一个目录，入口为 `SKILL.md`；frontmatter 字段：`name` / `description` / `version` / `risk` / `tools`。
- 技能**不含可执行代码**，只给流程、命令与验收口径；真正的执行面仍是 `out/bin/pcdv_cli.exe`，治理面是 `tools/mcp/pcdv_mcp.py`（审计、只读、单飞行锁），编排面是 `tools/agent/pcdv_agent.py`（Plan/Act、审批、检查点）。
- 所有写操作（`submit_run` / `build_reports` / `job cancel`）必须先经审批；批量任务按组逐次审批，不提供「一键飞完」。
- 样本（`samples/`）、算法与模型只读；工单（`out/runs/`）只追加不手改；报告页由 `python tools/reportgen/eval_metrics.py && python tools/reportgen/build_reports.py` 生成。
- 每个技能末尾都有「验收」与「禁止事项」，与 `docs/PRD-v1.3-runs-mcp-agent.md` §8F / §8G / §11 对应。

## 与 Agent 的关系

`tools/agent/pcdv_agent.py` 的规划器是**确定性**的（关键词 → 模板 → 只读查询 → 写步骤审批 → 检查点），不调用大模型；技能文档是给「带模型的客户端」或人看的操作手册：

```bash
# 先看计划（零写入，MCP 以 --read-only 启动）
python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测" --plan-only --json

# 再执行（写步骤先展示变更，人工 y/N 或 --yes）
python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测"

# 回滚到写操作之前的快照（文件 + run 指针；日志只追加）
python tools/agent/pcdv_agent.py --restore cp-01 --json
```

更多见 `docs/agent.md`、`docs/mcp.md`。
