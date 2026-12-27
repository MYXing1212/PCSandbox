# AI 融合能力（v1.5）：参考 MossFlow 的助手、工具与治理

> 本轮（v1.5）以 <https://www.pointscloud.com.cn/>（目思科技 MossFlow v4.2.7）公开文档为参考，
> 把「AI 只是输入框/聊天窗」升级为**能读工作区、能调工具、写操作先审批、可回退、可沉淀报告与技能**的内置 Agent。
> 参考页：`/products/mossflow`、`/modules`、`/docs/overview`、`/docs/features`、`/docs/ai-features`、
> `/docs/flow-panel`、`/docs/gl-viewport`、`/docs/module-development`、`/docs/ai-assisted`、`/docs/moss-sam`、`/docs`（其他）。
> 本站内容为 SPA 内嵌 Markdown，本仓库抓取副本保存在 `out/ref/docs/`（不入库），下文的引用均来自这些页面。

---

## 1. 参考了什么（MossFlow → CloudSentry 对标）

| MossFlow 能力（站点资料） | 本仓库落地（v1.5） |
| --- | --- |
| AI 是能**操作流程**的 Agent：读拓扑/参数、改节点、跑流程（`read_flow` / `set_property` / `run_flow`） | 28 个工具：`get_workspace` / `workspace_text` 读实时工作区（`out/ai/context.json`），`run_algorithm` 真跑推理，`ui_action` / `ui_select_entity` / `ui_set_params` / `ui_capture_view` 操作界面 |
| 30 个工具函数、按读/写分组，写操作需确认（`confirmed_flow_impact`） | 28 个工具，`risk ∈ {read, ui, write}`；7 个需审批写工具（`run_algorithm` / `ui_set_params` / `restore_snapshot` / `undo_snapshot` / `build_reports` / `create_skill` / `update_skill`）在弹出审批条后才执行 |
| 每次写操作前自动留存版本，可撤销 / 对比 / 回滚（`snapshot_flow` / `list_history` / `flow_diff` / `undo` / `restore_version`） | `snapshot_params` / `list_snapshots` / `diff_snapshots` / `restore_snapshot` / `undo_snapshot`（`out/ai/snapshots/<algo>.json`，恢复后写回桌面端参数表单） |
| AI 缺功能时**当场写出模块并注册**（`module_creation_help` → `create_module`）；改既有模块走 SHA-256 + 影响面确认 + 原子回滚 | `skill_help` → `create_skill`；`read_skill` 返回 SHA-256；`update_skill` 必须回传 `expected_sha256`，被引用时先返回影响文件清单、需 `confirmed_impact=true`，写入原子化、失败回滚 |
| 模型接入：OpenAI 兼容、DeepSeek 默认 `deepseek-flash`、密钥只显示掩码（`sk-7****fb9d`）、环境变量优先、连接验证真实发请求、临时错误重试一次 | `tools/ai/aiconfig.py` + `llm.py`：同一套约定；默认 `https://api.deepseek.com/v1` + `deepseek-flash`；`PCDV_AI_API_KEY` 优先；`mask_key()`；`test_connection()` 真发最短请求；503/429/超时重试一次 |
| 多会话持久化、新建/切换/删除、重启后仍在；AI 可作浮动对话窗 | `out/ai/sessions/ai-*.json` 保存 `messages` + `transcript`；面板会话下拉/新建/删除；AI 助手 Dock（右栏 320px，可浮动/停靠，Ctrl+J） |
| 「读得懂」：结构化读取而非截图猜；大数组只给 dtype/shape 摘要（`roi_summary`） | 工作区上下文只给实体名/点数/算法/参数/摘要（不塞点云），`workspace_text` 渲染成紧凑文本给 LLM |
| 视觉理解（`read_module_image`） | `ui_capture_view` 抓当前窗口（含 3D 视口）→ `out/ai/shots/view_*.png`；配置 `vision=true` 时以 `image_url` data URL 随消息发送，未开启则文本说明降级 |
| 三语测试报告（`create_report`：内嵌实测图、语言切换、`read_report` 读回） | `create_report` → `reports/ai_report_<时间戳>.html`：自包含、Base64 内嵌最多 6 张截图、zh/en/ko（缺译文的语言按钮禁用并注明）、亮/暗主题切换；`read_report` 去标签纯文本 + query + `max_chars` |
| 随桌面包提供 MCP server 给外部 Agent，操作**当前实时工作区** | `tools/mcp/pcdv_ai_mcp.py`（10 工具，只读/可写、`--read-only` 拒绝写工具 `-32012`、审计 `out/ai/mcp_audit.jsonl`），读同一份 `out/ai/context.json` |
| 统一日志 + session ID、错误可见；桌面端与 Web 端共用一个后端 | 桥进程每条消息带 `session_id`；`out/ai/audit.jsonl` 记录每次工具调用（工具/参数键/结果码/耗时，不含密钥与点云）；界面错误以独立气泡显示 `error_code` |
| GLViewport 预览：伪彩/范围/像素提示 2D↔3D、渲染方式切换、视图设置属于「看的方式」不改数据 | 本仓库对应既有 v1.3 五轮渲染能力（RGB 增益、LOD、点大小、四视口）；本轮 `ui_action` 白名单复用同一组 Ribbon 动作（`view.*` / `layout.*` / `depth.*` / `defect.*`） |
| 模块属性元数据自动生成控件、属性带 description | 本仓库已是 schema 驱动（`AlgorithmParamForm` + `param-schema`）；本轮把 `currentParams()/applyParams()` 暴露给 AI，`get_algorithm` 直接返回参数 schema 给模型 |

> 说明：MossFlow 是通用图像/流程平台（节点画布 + 59 模块），CloudSentry 是点云算法验证平台（页签式工作台 + 20 算法 + run 工单），
> 因此对标落在「AI 交互层与治理」，不照搬节点画布；MossFlow 的「流程」在本仓库映射为「工作区 + 运行 + 参数快照 + 报告」。

---

## 2. 架构总览

```
┌──────────────────────────── 桌面端（C++/Qt 6）────────────────────────────┐
│ AiAssistantPanel（右栏 Dock · 320px · Ctrl+J）                            │
│   状态条 / 会话下拉 / 配置面板 / 对话记录 / 审批条 / 输入框               │
│        │  stdin/stdout JSON lines（QProcess）                             │
│        ▼                                                                  │
│ tools/ai/pcdv_ai.py --bridge  ◀── MainWindow：workspaceContext() 推送      │
│        │                       ├── handleAiUiTool()：ui_action / 选实体 /  │
│        │                       │    抓图 / ui_set_params                  │
│        │                       └── out/ai/context.json（实时快照，外部可读）│
└────────┼──────────────────────────────────────────────────────────────────┘
         ▼
tools/ai/（纯标准库 Python）
  aiconfig.py  配置（env 优先 / 掩码 / 重置 / 测试连接）
  llm.py       OpenAI 兼容客户端（tools / tool_calls / vision / 重试一次 / mock）
  agent.py     工具循环（max 8 步）+ 事件流 + 离线确定性路由
  tools.py     28 工具注册表（read / ui / write + 审批策略 + impact 文案）
  workspace.py 工作区快照读取与紧凑文本
  runs.py      explain_run（复用 tools/mcp/pcdv_mcp.py 的只读实现与 digest 口径）
  snapshots.py 参数快照与版本（snapshot/list/diff/restore/undo）
  skills.py    技能脚手架与 SHA-256 完整性守卫
  report.py    AI 测试报告（自包含 HTML，主题/语言切换，内嵌截图）
  sessions.py  会话存储（out/ai/sessions/）
  bridge.py    桌面桥协议（含审批与界面请求的阻塞等待）
  selftest.py  74 项自检
tools/mcp/pcdv_ai_mcp.py   外部 Agent MCP server（10 工具，AI_MCP_SELFTEST 25 项）
```

数据落盘（均在 `out/ai/`，不入库）：

| 路径 | 内容 |
| --- | --- |
| `out/ai/config.json` | 模型接入配置（base_url / model / api_key / vision；`api_key` 仅本机，权限 600） |
| `out/ai/sessions/ai-*.json` | 会话：`messages`（OpenAI 兼容）+ `transcript`（界面显示） |
| `out/ai/context.json` | 桌面端实时工作区快照（见 §3） |
| `out/ai/snapshots/<algo>.json` | 参数快照历史与 `active` 指针、`past` 撤销栈 |
| `out/ai/shots/` | 视口截图（视觉理解 / 报告素材） |
| `out/ai/audit.jsonl` | 助手工具调用审计（成功与失败都记） |
| `out/ai/mcp_audit.jsonl` | AI MCP server 调用审计（带 caller） |
| `reports/ai_report_*.html` | AI 测试报告（自包含） |

---

## 3. 工作区上下文（读得懂）

`pcdv.exe --ai-context[=<file>]` 可直接导出（缺省 `out/ai/context.json`），主窗口在页签切换、实体增删/选中、
渲染设置变化、后端切换时会刷新同一份文件；助手每次发消息前也会把最新快照带进桥。

```json
{
  "schema": "pcdv.ai.workspace/1",
  "updated_at": "2026-12-27T18:12:00",
  "tab": {"index": 4, "id": "measure", "title": "点云测量"},
  "backend": {"id": "ort", "label": "ONNX Runtime", "status": "ready", "device": "CPU"},
  "entities": [{"id": "…", "name": "flange_pipe.xyz", "kind": "pointcloud", "group": "scene", "points": 37180}],
  "selected_entity": "…",
  "views": {"shading": "强度", "color_map": "viridis", "point_size": 2, "rgb_gain": 1.0,
            "lod_budget_millions": 8, "layout": "single"},
  "algorithm": {"page": "measure", "algo_id": "measure.feature-extract", "params": {"max_planes": 4, "use_dl": true},
                "input_entity": "…", "secondary_entity": ""},
  "features": {"entity_id": "…", "count": 11, "summary": "特征 11（平面 3 · …）"},
  "last_run": {"run_id": "r-…", "algo_id": "…", "status": "succeeded", "verdict": "unknown"},
  "recent_log": ["…最近 5 行日志…"]
}
```

`workspace_text` 的紧凑文本示例（给模型省上下文）：

```
页面：点云测量（measure，索引 4）
推理后端：ONNX Runtime｜状态 ready
实体 2 个：flange_pipe.xyz[pointcloud]（37180 点，已选中） …
当前算法：measure.feature-extract｜参数：max_planes=4，use_dl=是｜输入实体 …
视图：布局 single，着色 强度，色带 viridis，点大小 2，RGB 增益 1，LOD 8M
```

---

## 4. 28 个工具

| # | 工具 | 风险 | 需审批 | 作用 |
| --- | --- | --- | --- | --- |
| 1 | `get_workspace` | read | 否 | 工作区快照 + 文本 |
| 2 | `workspace_text` | read | 否 | 紧凑文本摘要 |
| 3 | `list_algorithms` | read | 否 | 20 个算法（query/family/risk 过滤） |
| 4 | `get_algorithm` | read | 否 | manifest + 参数 schema + 验收规则 |
| 5 | `list_runs` | read | 否 | 运行列表（最新在前，可按算法/状态/判定/来源过滤） |
| 6 | `get_run` | read | 否 | 单条 run.json + digest + 产物存在性 |
| 7 | `compare_runs` | read | 否 | 两条运行三态（strict / sampled / different）+ 差异 |
| 8 | `explain_run` | read | 否 | **一句话解释**：判定/关键指标/digest/与上一条同算法基线差异（省略 run_id 取最新） |
| 9 | `list_reports` | read | 否 | 报告页清单与摘要 |
| 10 | `read_report` | read | 否 | 读报告正文（query / max_chars） |
| 11 | `list_snapshots` | read | 否 | 参数快照历史 |
| 12 | `diff_snapshots` | read | 否 | 两版参数差异（省略则对比 active 与上一版） |
| 13 | `list_skills` | read | 否 | 领域技能清单 |
| 14 | `read_skill` | read | 否 | 技能全文 + SHA-256 + 引用它的文件 |
| 15 | `skill_help` | read | 否 | 技能模板与约束（新建/修改前先取） |
| 16 | `ai_config` | read | 否 | 当前模式/模型/密钥掩码（不返回完整密钥） |
| 17 | `ui_action` | ui | 否 | 白名单界面动作：`view.*` / `layout.*` / `tab.*` / `depth.pseudoColor` / `defect.highlight` 等 |
| 18 | `ui_select_entity` | ui | 否 | 按 id 或名称选中实体（联动属性面板与算法输入） |
| 19 | `ui_capture_view` | ui | 否 | 抓当前窗口（含 3D 视口）→ `out/ai/shots/view_*.png` |
| 20 | `snapshot_params` | write | 否 | 存参数快照（params 省略取工作区当前算法参数） |
| 21 | `restore_snapshot` | write | **是** | 恢复指定快照并写回界面参数表单 |
| 22 | `undo_snapshot` | write | **是** | 撤销最近一次恢复/切换（`past` 栈） |
| 23 | `ui_set_params` | write | **是** | 把参数写回当前页表单（算法不一致返回 `ALGO_MISMATCH`） |
| 24 | `run_algorithm` | write | **是** | `pcdv_cli run` 真跑推理（`source=batch`，`session=ai-*`，新增 run 工单） |
| 25 | `build_reports` | write | **是** | 重算评测并重建 `reports/*.html`（覆盖既有页） |
| 26 | `create_report` | write | 否 | 生成 AI 测试报告（仅新增文件） |
| 27 | `create_skill` | write | **是** | 新建 `skills/<name>/SKILL.md` |
| 28 | `update_skill` | write | **是** | 改技能（SHA-256 守卫 + 影响面确认 + 原子写） |

- 写操作的 `impact` 文案在执行前展示（如 `run_algorithm` 会列出算法/样本/参数与将新增的 `out/runs/<run_id>/`）。
- 工具失败统一以 `{"ok": false, "error_code": "...", "error": "..."}` 回填给模型，由模型向用户解释。
- 每次工具调用写 `out/ai/audit.jsonl`（`tool/spec/args/ok/error_code/duration_ms`，`api_key` 永远脱敏为 `***`）。

---

## 5. 模型接入与离线回退

| 项 | 规则 |
| --- | --- |
| 默认端点 / 模型 | `https://api.deepseek.com/v1` / `deepseek-flash`（OpenAI 兼容 Chat Completions） |
| 配置优先级 | 环境变量 `PCDV_AI_API_KEY` / `PCDV_AI_BASE_URL` / `PCDV_AI_MODEL` / `PCDV_AI_VISION` > `out/ai/config.json` > 默认值 |
| 密钥显示 | 界面与日志只出现掩码（`sk-7****fb9d`，过短为 `****`）；`--config` 输出同样只给掩码 |
| 保存 / 重置 | 界面「保存」只写变更字段（密钥留空不改）；「重置密钥」清掉文件里的密钥（env 仍生效） |
| 测试连接 | 真实发一条 `max_tokens=8` 的请求；成功返回 `model/latency_ms`，失败返回 `AUTH_FAILED` / `HTTP_xxx` / `CONNECT_FAILED` / `TIMEOUT`（不回显密钥） |
| 重试 | 临时错误（408/409/429/5xx、超时、断连）最多重试**当次请求一次**；已完成的工具调用不重放 |
| 视觉 | `vision=true` 时附件以 `image_url` data URL 发送（单次最多 2 张）；关闭时降级为文本提示，不报错 |
| 离线回退 | 没有密钥时 `mode=offline`：确定性关键词路由（俯视/四视口/单视口/切页签/最近运行/解释/对比/算法清单/工作区/快照/技能/配置），不联网；桥不可用时退回本地 `CommandIntent` |
| 测试 mock | `PCDV_AI_MOCK_FILE=<json>`：脚本化响应（支持 `{"__transient__": true}` 模拟重试），供 `--uitest`/`--docshots`/自检使用 |

---

## 6. 版本管理（参数快照）

- `snapshot_params(algo_id, params?, note?)`：追加 `s-0001`、`s-0002`…，每条含 `sha256(params)`；`active` 指向最新。
- `diff_snapshots(algo_id, a?, b?)`：默认对比 `active` 与上一版，输出 `added/removed/changed` 与中文 `summary`。
- `restore_snapshot(algo_id, snapshot_id?)`：把 `active` 移到目标版本并把旧 active 压入 `past` 撤销栈；若连接桌面端则请求 `ui_set_params` 写回表单。
- `undo_snapshot(algo_id)`：弹出 `past` 栈顶（没有则退回列表上一版）；最早版本返回 `NO_PREVIOUS_SNAPSHOT`。

## 7. 技能脚手架与完整性守卫

- `skill_help`：模板（frontmatter `name/description/version/risk/tools` + 四章节：适用场景/流程/验收/禁止事项）与约束（名字 `^[a-z0-9][a-z0-9-]{1,30}$`、≤16000 字节、不含可执行代码）。
- `read_skill(name)`：返回全文、`sha256`、`references`（扫描 `README.md`、`skills/README.md`、`docs/*.md`、`tools/agent/*.py`、`tools/ai/*.py`）。
- `create_skill(...)`：校验后原子写入；已存在 → `SKILL_EXISTS`。
- `update_skill(name, expected_sha256, content|append, confirmed_impact?)`：
  1. `expected_sha256` 不等于当前文件 → `SKILL_HASH_MISMATCH`（提示先 `read_skill` 重读）；
  2. 被其它文件引用且未 `confirmed_impact=true` → `SKILL_IMPACT_UNCONFIRMED`，返回 `references` 清单；
  3. 追加模式只校验 frontmatter/大小；整体替换仍要求四章节；
  4. 写 `.md.bak` → 原子替换 → 读回校验，失败自动回滚；审计记 `sha256_before/after/references`。

## 8. AI 测试报告

- `create_report(title, summary, title_en?, summary_en?, title_ko?, summary_ko?, body?, body_en?, run_ids?, images?)`
  → `reports/ai_report_<YYYYMMDD_HHMMSS>.html`（同名自动加后缀）。
- 结构：标题/摘要（按语言块）→ 运行数据表 → 关键指标表 + digest + 基线对比 → 工作区快照 → 内嵌截图（figure/figcaption）→ 判定与结论 → 生成信息。
- 语言按钮只为实际提供了译文的语言启用（未提供者 `disabled` 并注明「未提供该语言译文」），不会用中文冒充英文。
- 截图路径必须在仓库内、PNG/JPG、≤2.5MB、最多 6 张，以 Base64 内嵌；主题切换为 CSS 变量 + 内联 JS，无外链资源。
- `read_report(page?, query?, max_chars?)` 返回去标签纯文本（默认最新页）。

## 9. 外部 Agent：AI MCP server（`tools/mcp/pcdv_ai_mcp.py`）

与 `pcdv_mcp.py`（推理执行面）互补，本 server 暴露 AI 上下文与产物（10 工具，`annotations.readOnlyHint`）：

| 工具 | 读/写 | 说明 |
| --- | --- | --- |
| `get_workspace` | read | 读 `out/ai/context.json`（`text_only` 只回紧凑文本） |
| `explain_run` | read | 解释运行（同助手口径） |
| `list_snapshots` / `diff_snapshots` | read | 参数快照与差异 |
| `read_report` | read | 读 AI 报告纯文本 |
| `list_skills` / `read_skill` | read | 技能清单与全文 + sha256 + 引用 |
| `create_report` | write | 生成 AI 报告 |
| `create_skill` / `update_skill` | write | 技能创建/修改（sha256 守卫、影响面确认） |

- 启动：`python tools/mcp/pcdv_ai_mcp.py [--root <仓库根>] [--read-only] [--caller <名字>]`。
- `--read-only` 下写工具一律 JSON-RPC `-32012`（不落盘）；审计写 `out/ai/mcp_audit.jsonl`。
- 客户端配置示例（`mcpServers`）：

```json
{
  "mcpServers": {
    "pcdv-ai": {
      "command": "python",
      "args": ["E:/Hexagon/ni_ai/tools/mcp/pcdv_ai_mcp.py", "--read-only"],
      "env": { "PCDV_MCP_CALLER": "vscode" }
    }
  }
}
```

## 10. 界面（UI/UX）

- 入口：文件页签「智能助手」面板新增 **AI 助手** 大按钮（`ai.assistant`，checkable，图标 `wand-sparkles`），快捷键 **Ctrl+J**；Ribbon 面板数保持 5 个不新增页签、图标零新增。
- 布局：`aiAssistantDock`（右栏、属性面板右侧横向分栏、同宽 320px 取自 `property-panel-width` Token、默认隐藏，可拖出浮动）。
- 面板自上而下：状态条（模式·模型·密钥掩码 + 「配置」）→ 会话条（下拉 / 新建 / 删除）→ 配置面板（默认折叠：Base URL / 模型 / 密钥 Password / 视觉复选 / 保存 / 测试连接 / 重置密钥 / 状态）→ 对话记录（用户/AI/工具/错误四类气泡，Token 取色）→ 审批条（默认隐藏：`写操作需批准：<tool>` + 影响面 + 批准/拒绝）→ 输入区（`QPlainTextEdit` 58px + 发送按钮）。
- 行为：写操作在审批条出现前不执行；拒绝即回填 `USER_REJECTED`，后续回答继续；对话进行中禁止切换/删除会话、禁止并发发送（桥侧同样有单飞行锁）；每条消息前附带最新工作区上下文。
- 无头断言（`--uitest` 新增 6 项，空场景 23→29 项，带点云 24→30 项）：
  1. `AI 助手 Dock 结构`（Dock/面板/动作/14 个控件、默认隐藏）
  2. `AI 助手 开关联动`（Ribbon checked ↔ Dock 可见）
  3. `AI 助手 内核桥与工具对话（mock 响应）`（ready、工具调用、回答）
  4. `AI 助手 界面工具执行 ui_action→view.grid 生效`（桥→主窗口→Ribbon 动作真触发）
  5. `AI 助手 写操作审批 拒绝后不落盘且对话继续`（审批条文本、拒绝、无 `skills/uitest-forbidden`）
  6. `AI 助手 界面工具 ui_capture_view 抓取整窗截图`（桥→主窗口 grab → `out/ai/shots/uitest_*.png`，断言后清理）
- 截图（`--docshots` 新增 2 张，共 22 张）：`17_ai_assistant.png`（读工作区解释最近运行）、`18_ai_approval.png`（`run_algorithm` 写操作审批条）。

## 11. 十轮迭代记录

| 迭代 | 目标 | 落地 | 验证 |
| --- | --- | --- | --- |
| 1 | AI 内核基础 | `aiconfig.py`（env 优先/掩码/重置/真实测试连接）、`sessions.py`（多会话持久化）、`llm.py`（OpenAI 兼容 + 重试一次 + mock + 视觉消息） | selftest `config` 10 项、`llm` 5 项、`sessions` 4 项 |
| 2 | 工作区上下文（读得懂） | `MainWindow::workspaceContext()/writeAiContext()/refreshAiContextFile()`、`--ai-context[=<file>]`、`workspace.py`（快照 + 紧凑文本 + 时效） | selftest `workspace` 2 项、`--ai-context` 导出检查、uitest 上下文可用 |
| 3 | 工具注册表 | `tools.py` 28 工具（read/ui/write + `needs_approval` + impact）、`runs.py` 复用 MCP 只读实现与 digest 口径、`explain_run` | selftest `tools` 12 项、`pcdv_ai.py --list-tools` |
| 4 | Agent 工具循环与审批 | `agent.py`（8 步循环、事件流、`USER_REJECTED` 回填、审计、离线确定性路由）、`bridge.py`（JSON lines 协议、审批/界面请求、单飞行锁）、`pcdv_ai.py` CLI | selftest `agent` 9 项、`bridge` 8 项（含审批落盘、拒绝不落盘、ui_request 往返） |
| 5 | 桌面 AI 助手 UI | `AiAssistantPanel`（Dock/会话/配置/记录/审批/输入）、`MainWindow` 接线与 `ui_*` 工具执行（选实体/抓图/写参数）、Ribbon「AI 助手」、Ctrl+J | uitest AI 断言（现 6 项，29/30 PASS）、docshots `17_ai_assistant.png` |
| 6 | 版本管理与运行解释 | `snapshots.py`（snapshot/list/diff/restore/undo + `past` 撤销栈）、`AlgorithmParamForm::applyValues` / `AlgorithmPageController::currentParams/applyParams`、`restore/undo` 写回界面 | selftest `snapshots` 6 项、`explain_run` 摘要与基线断言 |
| 7 | 视觉理解 | `ui_capture_view`（抓整窗含 GL 视口 → `out/ai/shots`）、`llm.build_user_content`（data URL / 关闭时文本降级 / 读取失败占位） | selftest `llm` 视觉 2 项；uitest 新增 `ui_capture_view 抓取整窗截图`（29/30 PASS） |
| 8 | 技能脚手架与完整性守卫 | `skills.py`（skill_help/list/read/create/update：sha256 守卫、影响面确认、原子写与回滚、审计） | selftest `skills` 11 项 |
| 9 | AI 报告与外部 MCP | `report.py`（zh/en/ko 可用性控制、亮/暗主题、Base64 截图、read_report）、`tools/mcp/pcdv_ai_mcp.py`（10 工具 + 只读 + 审计） | selftest `report` 7 项、`AI_MCP_SELFTEST` 25 项 |
| 10 | 文档与全量回归 | `docs/ai-features.md`（本文）、`README.md` / `docs/UIUX.md` / `docs/mcp.md` 同步、全量门禁复跑 | gtest 73、uitest 29/30、MCP 48、Agent 73、AI 74、AI-MCP 25、docshots 22/22 |

## 12. 用法与复现

```bash
# 1) 直接在命令行对话（无需桌面端；先设 PCDV_AI_API_KEY，或留空走离线指令）
python tools/ai/pcdv_ai.py -m "解释最近一次运行"
python tools/ai/pcdv_ai.py -m "对比最近两次运行" --json
python tools/ai/pcdv_ai.py --list-tools
python tools/ai/pcdv_ai.py --config
python tools/ai/pcdv_ai.py --sessions

# 2) 桌面端
out/bin/pcdv.exe                      # 文件页签「AI 助手」或 Ctrl+J
out/bin/pcdv.exe --ai-context         # 导出 out/ai/context.json 后退出（外部 MCP/CLI 读取）
out/bin/pcdv.exe --uitest             # 29 PASS（空场景，含 6 项 AI 断言）
out/bin/pcdv.exe --uitest --open=samples/cube_rgb.asc   # 30 PASS
out/bin/pcdv.exe --docshots=out/docshots_iter6          # 22/22（含 17/18 AI 截图）

# 3) 自检
python tools/ai/selftest.py            # SELFTEST 74 PASS 0 FAIL
python tools/mcp/ai_selftest.py        # AI_MCP_SELFTEST 25 PASS 0 FAIL
python tools/mcp/selftest.py           # SELFTEST 48 PASS 0 FAIL
python tools/agent/selftest.py         # SELFTEST 73 PASS 0 FAIL
out/bin/pcdv_tests.exe --gtest_brief=1 # 73 tests passed
```

## 13. 已知限制与后续

- **未接真实外部模型做回归**：默认测试走 `PCDV_AI_MOCK_FILE` 与本地 mock HTTP 服务；真实 DeepSeek/OpenAI 兼容端点的质量与延迟需自备密钥实测（配置面板「测试连接」可一键验证）。
- **Python 运行时**：桌面桥由 `python tools/ai/pcdv_ai.py --bridge` 启动（可用 `PCDV_PYTHON` 指定解释器）；未安装 Python 时自动回退本地 `CommandIntent`（仅支持既有短指令），不影响主界面。
- **`ui_action` 白名单**：只允许视图/布局/页签/深度伪彩/缺陷高亮等非破坏动作；文件导入、执行推理等必须走 `run_algorithm` 审批或用户手动点击。
- **`run_algorithm` 是同步调用**：长时间推理会占用本轮工具等待（默认 180 s 超时）；取消请在界面或 `pcdv_cli` 侧操作。
- **快照只覆盖参数**：不保存工作区/实体/视图状态（与「工单只追加」一致，避免回滚已执行的推理）。
- **报告截图**：内嵌尺寸不做压缩（≤2.5MB/张、≤6 张）；`ui_capture_view` 抓的是整窗（含侧栏），需要纯视口图时请裁剪。
- **外部 MCP 看不到未落盘的界面状态**：`get_workspace` 读的是桌面端写出的 `out/ai/context.json`；应用未运行时文件可能过期（响应里有 `updated_at` 提示）。
- **无向量检索/长期记忆**：会话只保留最近 200 条消息；跨会话上下文靠工作区快照与运行记录（`workspace_text` / `list_runs` / `explain_run`）。

## 14. 文件索引

| 路径 | 说明 |
| --- | --- |
| `tools/ai/__init__.py` | 版本常量与数据目录约定 |
| `tools/ai/aiconfig.py` | 配置（env/文件/掩码/重置/测试连接） |
| `tools/ai/llm.py` | Chat Completions 客户端（tools / vision / 重试 / mock） |
| `tools/ai/agent.py` | 工具循环、审批回调、离线路由 |
| `tools/ai/tools.py` | 28 工具注册表、`ToolContext`、影响面文案 |
| `tools/ai/workspace.py` | 工作区快照读取与 `workspace_text` |
| `tools/ai/runs.py` | 复用 MCP 只读工具 + `explain_run` |
| `tools/ai/snapshots.py` | 参数快照/版本管理 |
| `tools/ai/skills.py` | 技能脚手架与 SHA-256 守卫 |
| `tools/ai/report.py` | AI 报告生成与读取 |
| `tools/ai/sessions.py` | 会话存储 |
| `tools/ai/bridge.py` | 桌面桥协议 |
| `tools/ai/pcdv_ai.py` | CLI 入口（bridge / 单轮 / 工具 / 配置 / 会话） |
| `tools/ai/selftest.py` | 74 项自检 |
| `tools/mcp/pcdv_ai_mcp.py` | AI MCP server（10 工具） |
| `tools/mcp/ai_selftest.py` | 25 项端到端自检 |
| `app/AiAssistantPanel.h/.cpp` | 桌面 AI 助手面板与桥客户端 |
| `app/MainWindow.h/.cpp` | 工作区上下文、AI Dock、`handleAiUiTool`、Ctrl+J |
| `app/AlgorithmParamForm.*` / `app/AlgorithmPageController.*` | `applyValues` / `currentParams` / `applyParams` |
| `app/RibbonSetup.cpp` | 文件页签「AI 助手」动作（`ai.assistant`） |
| `app/UiSelfCheck.cpp` | 6 项 AI 断言 |
| `app/DocShots.cpp` | `17_ai_assistant.png` / `18_ai_approval.png` |
