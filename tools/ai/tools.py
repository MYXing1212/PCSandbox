# -*- coding: utf-8 -*-
"""tools.py — AI 工具注册表：28 个工具，风险分级 + 写操作审批 + 统一 schema。

参照 MossFlow AI 的 30 个工具函数（读流程 / 改流程 / 跑流程 / 版本 / 自建 / 报告），
映射到 CloudSentry 的「工作区 + 运行 + 算法 + 技能」：
  读（read）  get_workspace, workspace_text, list_algorithms, get_algorithm, list_runs, get_run,
              compare_runs, explain_run, list_reports, read_report, list_snapshots, diff_snapshots,
              list_skills, read_skill, skill_help, ai_config
  界面（ui）  ui_action, ui_select_entity, ui_capture_view
  写（write） run_algorithm*, ui_set_params*, snapshot_params, restore_snapshot*, undo_snapshot*,
              build_reports*, create_report, create_skill*, update_skill*
  （* 号表示需要审批：写操作先展示影响面，用户批准后才执行）
"""
from __future__ import annotations

import json
import os
import re
import subprocess
import time
from pathlib import Path

from . import AI_VERSION, aiconfig, report as report_mod, runs, skills as skills_mod, snapshots as snap_mod
from .runs import ToolError
from .workspace import load_context, workspace_text

_UI_ACTION_KEYS = {
    "view.top", "view.bottom", "view.front", "view.back", "view.left", "view.right",
    "view.iso", "view.fit", "view.grid", "view.axes",
    "layout.quad", "layout.split", "layout.single", "layout.link",
    "depth.pseudoColor", "defect.highlight", "defect.classes", "defect.count",
    "overlay.register", "data.noise.denoise", "file.importCloud", "file.recent",
}
_TAB_KEYS = {"tab.file", "tab.denoise", "tab.register", "tab.defect", "tab.measure"}


class ToolContext:
    """一次会话/一轮对话的上下文：根目录、UI 桥回调、审批回调、事件输出。"""

    def __init__(self, root=None, ui_call=None, approve=None, emit=None, session_id: str = "",
                 allow_write: bool = True):
        self.root = aiconfig.repo_root(root)
        self.ui_call = ui_call          # callable(tool: str, args: dict) -> dict（桌面端桥）
        self.approve = approve          # callable(name, args, impact_text) -> bool
        self.emit = emit or (lambda kind, **kw: None)
        self.session_id = session_id
        self.allow_write = allow_write

    def require_ui(self) -> None:
        if self.ui_call is None:
            raise ToolError({"ok": False, "error_code": "UI_UNAVAILABLE",
                             "error": "当前无桌面端连接：界面类工具只能在应用内「AI 助手」里使用"})


def _obj(props: dict | None = None, required: list | None = None) -> dict:
    return {"type": "object", "properties": props or {}, "required": required or []}


# ---------------------------------------------------------------------------
# 工具实现（全部返回可 JSON 序列化的 dict；失败抛 ToolError）
# ---------------------------------------------------------------------------
def _get_workspace(args: dict, ctx: ToolContext) -> dict:
    ws = load_context(ctx.root)
    if ws is None:
        return {"ok": True, "available": False,
                "error": "工作区上下文尚未生成（桌面端打开 AI 助手或运行 pcdv.exe --ai-context 后可用）"}
    return {"ok": True, "available": True, "workspace": ws, "text": workspace_text(ws)}


def _workspace_text(args: dict, ctx: ToolContext) -> dict:
    ws = load_context(ctx.root)
    return {"ok": True, "available": ws is not None, "text": workspace_text(ws)}


def _list_algorithms(args: dict, ctx: ToolContext) -> dict:
    res = runs.list_algorithms(args, ctx.root)
    if args.get("limit") and isinstance(res.get("algorithms"), list):
        res["algorithms"] = res["algorithms"][: int(args["limit"])]
    return res


def _get_algorithm(args: dict, ctx: ToolContext) -> dict:
    return runs.get_algorithm(args, ctx.root)


def _list_runs(args: dict, ctx: ToolContext) -> dict:
    return runs.list_runs(args, ctx.root)


def _get_run(args: dict, ctx: ToolContext) -> dict:
    return runs.get_run(args, ctx.root)


def _compare_runs(args: dict, ctx: ToolContext) -> dict:
    return runs.compare_runs(args, ctx.root)


def _explain_run(args: dict, ctx: ToolContext) -> dict:
    return runs.explain_run(args, ctx.root)


def _list_reports(args: dict, ctx: ToolContext) -> dict:
    return runs.list_reports(args, ctx.root)


def _read_report(args: dict, ctx: ToolContext) -> dict:
    return runs.read_report(args, ctx.root)


def _list_snapshots(args: dict, ctx: ToolContext) -> dict:
    return snap_mod.list_snapshots(ctx.root, args.get("algo_id"))


def _diff_snapshots(args: dict, ctx: ToolContext) -> dict:
    return snap_mod.diff_snapshots(ctx.root, args.get("algo_id", ""), args.get("a"), args.get("b"))


def _snapshot_params(args: dict, ctx: ToolContext) -> dict:
    res = snap_mod.snapshot_params(ctx.root, args.get("algo_id", ""), args.get("params"),
                                   args.get("note", ""), source="ai")
    return res


def _restore_snapshot(args: dict, ctx: ToolContext) -> dict:
    res = snap_mod.restore_snapshot(ctx.root, args.get("algo_id", ""), args.get("snapshot_id"))
    applied = None
    if ctx.ui_call is not None:
        try:
            applied = ctx.ui_call("ui_set_params", {"algo_id": res["algo_id"], "params": res["params"]})
        except Exception as exc:  # UI 失败不影响快照已切换的事实
            applied = {"ok": False, "error": str(exc)}
    res["ui_applied"] = applied
    return res


def _undo_snapshot(args: dict, ctx: ToolContext) -> dict:
    res = snap_mod.undo_snapshot(ctx.root, args.get("algo_id", ""))
    if ctx.ui_call is not None:
        try:
            res["ui_applied"] = ctx.ui_call("ui_set_params",
                                            {"algo_id": res["algo_id"], "params": res["params"]})
        except Exception as exc:
            res["ui_applied"] = {"ok": False, "error": str(exc)}
    return res


def _list_skills(args: dict, ctx: ToolContext) -> dict:
    return skills_mod.list_skills(ctx.root)


def _read_skill(args: dict, ctx: ToolContext) -> dict:
    return skills_mod.read_skill(ctx.root, args.get("name", ""))


def _skill_help(args: dict, ctx: ToolContext) -> dict:
    return skills_mod.skill_help()


def _create_skill(args: dict, ctx: ToolContext) -> dict:
    return skills_mod.create_skill(ctx.root, args.get("name", ""), args.get("description", ""),
                                   args.get("body", ""), args.get("risk") or "read-then-write-with-approval",
                                   args.get("tools"), args.get("version") or "1.0")


def _update_skill(args: dict, ctx: ToolContext) -> dict:
    return skills_mod.update_skill(ctx.root, args.get("name", ""), args.get("expected_sha256", ""),
                                   args.get("content"), args.get("append"),
                                   bool(args.get("confirmed_impact", False)))


def _ai_config(args: dict, ctx: ToolContext) -> dict:
    return {"ok": True, "config": aiconfig.public_config(aiconfig.load_config(ctx.root)),
            "mode": "mock" if os.environ.get("PCDV_AI_MOCK_FILE") else
                    ("llm" if aiconfig.load_config(ctx.root).get("api_key") else "offline")}


def _ui_action(args: dict, ctx: ToolContext) -> dict:
    ctx.require_ui()
    key = str(args.get("key") or "").strip()
    if key not in _UI_ACTION_KEYS and key not in _TAB_KEYS:
        raise ToolError({"ok": False, "error_code": "UI_ACTION_DENIED",
                         "error": f"不允许的界面动作：{key!r}",
                         "allowed": sorted(_UI_ACTION_KEYS | _TAB_KEYS)})
    return ctx.ui_call("ui_action", {"key": key})


def _ui_select_entity(args: dict, ctx: ToolContext) -> dict:
    ctx.require_ui()
    target = str(args.get("entity") or "").strip()
    if not target:
        raise ToolError({"ok": False, "error_code": "PARAM_MISSING", "error": "需要 entity（实体 id 或名称）"})
    return ctx.ui_call("ui_select_entity", {"entity": target})


def _ui_capture_view(args: dict, ctx: ToolContext) -> dict:
    ctx.require_ui()
    res = ctx.ui_call("ui_capture_view", {"label": args.get("label") or "view"})
    return res


def _ui_set_params(args: dict, ctx: ToolContext) -> dict:
    ctx.require_ui()
    algo_id = str(args.get("algo_id") or "").strip()
    params = args.get("params")
    if not algo_id or not isinstance(params, dict):
        raise ToolError({"ok": False, "error_code": "PARAM_MISSING", "error": "需要 algo_id 与 params 对象"})
    return ctx.ui_call("ui_set_params", {"algo_id": algo_id, "params": params})


def _cli_path(root: Path) -> Path:
    exe = "pcdv_cli.exe" if os.name == "nt" else "pcdv_cli"
    return root / "out" / "bin" / exe


def _run_algorithm(args: dict, ctx: ToolContext) -> dict:
    algo_id = str(args.get("algo_id") or "").strip()
    input_path = str(args.get("input") or "").strip()
    if not algo_id or not input_path:
        raise ToolError({"ok": False, "error_code": "PARAM_MISSING", "error": "需要 algo_id 与 input"})
    m = runs.mcp()
    st = runs.state(ctx.root)
    try:
        st.algorithm(algo_id)
    except Exception as exc:
        payload = getattr(exc, "payload", None)
        raise ToolError(payload if isinstance(payload, dict) else
                        {"ok": False, "error_code": "ALGO_NOT_FOUND", "error": str(exc)})
    try:
        p = st.resolve_read_path(input_path, "input")
    except Exception as exc:
        payload = getattr(exc, "payload", None)
        raise ToolError(payload if isinstance(payload, dict) else
                        {"ok": False, "error_code": "PATH_DENIED", "error": str(exc)})
    cli = _cli_path(ctx.root)
    if not cli.exists():
        raise ToolError({"ok": False, "error_code": "CLI_MISSING",
                         "error": "未找到 out/bin/pcdv_cli.exe：先运行 sh scripts/build.sh"})
    cmd = [str(cli), "run", "--algo", algo_id, "--input", str(p), "--source", "batch", "--json"]
    if args.get("secondary"):
        try:
            sec = st.resolve_read_path(str(args["secondary"]), "secondary")
        except Exception as exc:
            payload = getattr(exc, "payload", None)
            raise ToolError(payload if isinstance(payload, dict) else
                            {"ok": False, "error_code": "PATH_DENIED", "error": str(exc)})
        cmd += ["--secondary", str(sec)]
    if isinstance(args.get("params"), dict) and args["params"]:
        cmd += ["--params", json.dumps(args["params"], ensure_ascii=False)]
    if args.get("backend"):
        cmd += ["--backend", str(args["backend"])]
    sess = "ai-" + (ctx.session_id or "cli").replace("ai-", "")[:24]
    cmd += ["--session", sess]
    timeout = int(args.get("timeout_s") or 180)
    t0 = time.time()
    try:
        proc = subprocess.run(cmd, cwd=str(ctx.root), env=m.cli_env(ctx.root),
                              capture_output=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        raise ToolError({"ok": False, "error_code": "RUN_TIMEOUT",
                         "error": f"推理超时（{timeout}s）：{algo_id}"})
    except OSError as exc:
        raise ToolError({"ok": False, "error_code": "CLI_SPAWN_FAILED", "error": f"无法启动 pcdv_cli：{exc}"})
    out = proc.stdout.decode("utf-8", errors="replace").strip()
    obj = None
    for line in reversed(out.splitlines()):
        line = line.strip()
        if line.startswith("{"):
            try:
                obj = json.loads(line)
                break
            except ValueError:
                continue
    if not isinstance(obj, dict):
        err = proc.stderr.decode("utf-8", errors="replace").strip()[:300]
        raise ToolError({"ok": False, "error_code": "CLI_BAD_OUTPUT",
                         "error": f"pcdv_cli 无合法 JSON 输出（exit={proc.returncode}）：{err}"})
    verdict = obj.get("verdict") if isinstance(obj.get("verdict"), dict) else {}
    res = {
        "ok": bool(obj.get("ok")),
        "exit_code": proc.returncode,
        "run_id": obj.get("run_id"),
        "algo_id": obj.get("algo_id"),
        "backend": obj.get("backend"),
        "elapsed_ms": obj.get("elapsed_ms") or int((time.time() - t0) * 1000),
        "output_points": obj.get("output_points"),
        "verdict": verdict.get("result", "unknown"),
        "unknown_reason": verdict.get("unknown_reason"),
        "stored": obj.get("stored"),
        "session_id": obj.get("session_id"),
    }
    if not res["ok"]:
        res["error_code"] = obj.get("error_code") or "RUN_FAILED"
        res["error"] = obj.get("error") or "推理失败"
    else:
        res["hint"] = "用 explain_run(run_id=…) 读取指标、判定与基线对比"
    return res


def _build_reports(args: dict, ctx: ToolContext) -> dict:
    return runs.build_reports({}, ctx.root)


def _create_report(args: dict, ctx: ToolContext) -> dict:
    return report_mod.create_report(
        ctx.root, args.get("title", ""), args.get("summary", ""),
        title_en=args.get("title_en", ""), summary_en=args.get("summary_en", ""),
        title_ko=args.get("title_ko", ""), summary_ko=args.get("summary_ko", ""),
        body=args.get("body", ""), body_en=args.get("body_en", ""),
        run_ids=args.get("run_ids"), images=args.get("images"))


# ---------------------------------------------------------------------------
# 注册表
# ---------------------------------------------------------------------------
_P = {"type": "string"}

SPECS: list[dict] = [
    # ---- 读 ----
    {"name": "get_workspace", "risk": "read", "needs_approval": False, "handler": _get_workspace,
     "description": "读取桌面端实时工作区：当前页签、已加载实体、当前算法与参数、视图设置、特征抽取摘要、最近日志。回答任何关于「当前/现在」的问题前先调用。",
     "parameters": _obj()},
    {"name": "workspace_text", "risk": "read", "needs_approval": False, "handler": _workspace_text,
     "description": "工作区的紧凑文本摘要（一行页签/实体/算法/视图/特征/日志），比 get_workspace 更省上下文。",
     "parameters": _obj()},
    {"name": "list_algorithms", "risk": "read", "needs_approval": False, "handler": _list_algorithms,
     "description": "列出 20 个算法（可按 query 关键词、family 家族、risk 过滤），含参数个数、验收要求与模型/后端信息。",
     "parameters": _obj({"query": _P, "family": _P, "risk": _P,
                         "limit": {"type": "integer", "description": "最多返回条数"}})},
    {"name": "get_algorithm", "risk": "read", "needs_approval": False, "handler": _get_algorithm,
     "description": "读取单个算法的 manifest 条目、参数 schema（key/type/default/min/max/unit/desc）与验收规则。运行前先用它确认参数。",
     "parameters": _obj({"algo_id": _P}, ["algo_id"])},
    {"name": "list_runs", "risk": "read", "needs_approval": False, "handler": _list_runs,
     "description": "列出运行记录（最新在前，可过滤 algo_id/status/verdict/source），返回主指标摘要。",
     "parameters": _obj({"limit": {"type": "integer"}, "algo_id": _P, "status": _P,
                         "verdict": _P, "source": _P})},
    {"name": "get_run", "risk": "read", "needs_approval": False, "handler": _get_run,
     "description": "读取单条 run.json 全文、canonicalDigest（三态依据）、产物存在性与指标键。",
     "parameters": _obj({"run_id": _P, "include_metrics": {"type": "boolean"}}, ["run_id"])},
    {"name": "compare_runs", "risk": "read", "needs_approval": False, "handler": _compare_runs,
     "description": "对比两条运行：digest 三态（strict 严格一致 / sampled 抽样一致 / different 不同）+ 参数、输入与指标差异。",
     "parameters": _obj({"run_id_a": _P, "run_id_b": _P}, ["run_id_a", "run_id_b"])},
    {"name": "explain_run", "risk": "read", "needs_approval": False, "handler": _explain_run,
     "description": "解释一条运行（省略 run_id 取最新）：结论/判定/关键指标/digest/与同算法上一条的基线差异，附中文摘要 summary_zh。",
     "parameters": _obj({"run_id": _P})},
    {"name": "list_reports", "risk": "read", "needs_approval": False, "handler": _list_reports,
     "description": "列出 reports/*.html 报告页与统计摘要（eval.json / probe_result.json 等）。",
     "parameters": _obj()},
    {"name": "read_report", "risk": "read", "needs_approval": False, "handler": _read_report,
     "description": "读取报告页正文（去标签纯文本），可按 query 检索片段与 max_chars 截断。",
     "parameters": _obj({"page": _P, "query": _P, "max_chars": {"type": "integer"}})},
    {"name": "list_snapshots", "risk": "read", "needs_approval": False, "handler": _list_snapshots,
     "description": "列出参数快照历史（可按 algo_id 过滤）：版本号、时间、备注、sha256、当前 active 指针。",
     "parameters": _obj({"algo_id": _P})},
    {"name": "diff_snapshots", "risk": "read", "needs_approval": False, "handler": _diff_snapshots,
     "description": "对比同一算法两个参数快照（省略则对比 active 与上一版），返回增加/删除/变更的参数。",
     "parameters": _obj({"algo_id": _P, "a": _P, "b": _P}, ["algo_id"])},
    {"name": "list_skills", "risk": "read", "needs_approval": False, "handler": _list_skills,
     "description": "列出 skills/ 下的领域技能（名称、简介、风险、sha256 前缀、更新时间）。",
     "parameters": _obj()},
    {"name": "read_skill", "risk": "read", "needs_approval": False, "handler": _read_skill,
     "description": "读取技能全文与当前 SHA-256（修改前必须先调用并保留 expected_sha256），同时返回引用它的文件。",
     "parameters": _obj({"name": _P}, ["name"])},
    {"name": "skill_help", "risk": "read", "needs_approval": False, "handler": _skill_help,
     "description": "取当前版本的技能模板、约束与自检清单（新建技能前先调用）。",
     "parameters": _obj()},
    {"name": "ai_config", "risk": "read", "needs_approval": False, "handler": _ai_config,
     "description": "查看 AI 接入状态：模式（llm/offline/mock）、模型名、密钥掩码与来源（不返回完整密钥）。",
     "parameters": _obj()},
    # ---- 界面（非破坏，免审批） ----
    {"name": "ui_action", "risk": "ui", "needs_approval": False, "handler": _ui_action,
     "description": "执行白名单界面动作：view.top/bottom/front/back/left/right/iso/fit/grid/axes、layout.quad/split/single/link、tab.file/denoise/register/defect/measure、depth.pseudoColor、defect.highlight 等。",
     "parameters": _obj({"key": {"type": "string", "description": "动作键，如 view.iso / layout.quad / tab.measure"}},
                        ["key"])},
    {"name": "ui_select_entity", "risk": "ui", "needs_approval": False, "handler": _ui_select_entity,
     "description": "在数据树中选中实体（按 id 或名称），联动属性面板与当前算法输入。",
     "parameters": _obj({"entity": _P}, ["entity"])},
    {"name": "ui_capture_view", "risk": "ui", "needs_approval": False, "handler": _ui_capture_view,
     "description": "抓取当前窗口（含 3D 视口）到 out/ai/shots/view_*.png，供视觉模型解读或作为报告截图。",
     "parameters": _obj({"label": _P})},
    # ---- 写（部分需审批） ----
    {"name": "snapshot_params", "risk": "write", "needs_approval": False, "handler": _snapshot_params,
     "description": "把当前参数存为快照（新版本号，追加历史）。params 省略时取工作区当前算法参数。",
     "parameters": _obj({"algo_id": _P, "params": {"type": "object"}, "note": _P}, ["algo_id"])},
    {"name": "restore_snapshot", "risk": "write", "needs_approval": True, "handler": _restore_snapshot,
     "description": "恢复到指定参数快照（省略取 active），并把参数写回桌面端当前参数表单。",
     "parameters": _obj({"algo_id": _P, "snapshot_id": _P}, ["algo_id"])},
    {"name": "undo_snapshot", "risk": "write", "needs_approval": True, "handler": _undo_snapshot,
     "description": "撤销到 active 的上一个参数快照并写回界面（最早版本时返回 NO_PREVIOUS_SNAPSHOT）。",
     "parameters": _obj({"algo_id": _P}, ["algo_id"])},
    {"name": "ui_set_params", "risk": "write", "needs_approval": True, "handler": _ui_set_params,
     "description": "把参数写回桌面端当前页的算法参数表单（仅当界面上当前算法与 algo_id 一致时生效）。",
     "parameters": _obj({"algo_id": _P, "params": {"type": "object"}}, ["algo_id", "params"])},
    {"name": "run_algorithm", "risk": "write", "needs_approval": True, "handler": _run_algorithm,
     "description": "提交一次真实推理（pcdv_cli run，source=batch、session=ai-*）：新增 out/runs/<run_id>/。返回 run_id 与判定，细节用 explain_run 读。",
     "parameters": _obj({"algo_id": _P, "input": _P, "secondary": _P,
                         "params": {"type": "object"}, "backend": _P,
                         "timeout_s": {"type": "integer"}}, ["algo_id", "input"])},
    {"name": "build_reports", "risk": "write", "needs_approval": True, "handler": _build_reports,
     "description": "重算评测并重建 reports/*.html（会覆盖既有报告页，先经审批）。",
     "parameters": _obj()},
    {"name": "create_report", "risk": "write", "needs_approval": False, "handler": _create_report,
     "description": "生成 AI 测试报告 reports/ai_report_<时间戳>.html：自包含、可切主题与语言（zh 必填，en/ko 可选）、最多内嵌 6 张截图。",
     "parameters": _obj({"title": _P, "summary": _P, "title_en": _P, "summary_en": _P,
                         "title_ko": _P, "summary_ko": _P, "body": _P, "body_en": _P,
                         "run_ids": {"type": "array", "items": {"type": "string"}},
                         "images": {"type": "array", "items": {"type": "string"}}},
                        ["title", "summary"])},
    {"name": "create_skill", "risk": "write", "needs_approval": True, "handler": _create_skill,
     "description": "新建领域技能 skills/<name>/SKILL.md（先 skill_help 取模板）：校验 name/frontmatter/必需章节后原子写入。",
     "parameters": _obj({"name": _P, "description": _P, "body": _P, "risk": _P,
                         "tools": {"type": "array", "items": {"type": "string"}}, "version": _P},
                        ["name", "description"])},
    {"name": "update_skill", "risk": "write", "needs_approval": True, "handler": _update_skill,
     "description": "修改已有技能：必须带 read_skill 得到的 expected_sha256（不匹配拒绝）；被引用时首次返回影响面，需确认后带 confirmed_impact=true 重试；原子写入失败即回滚。",
     "parameters": _obj({"name": _P, "expected_sha256": _P, "content": _P, "append": _P,
                         "confirmed_impact": {"type": "boolean"}}, ["name", "expected_sha256"])},
]

REGISTRY: dict[str, dict] = {s["name"]: s for s in SPECS}


def tool_defs() -> list[dict]:
    """给 LLM 的工具定义（不含 handler）。"""
    return [{k: s[k] for k in ("name", "description", "parameters", "risk", "needs_approval")}
            for s in SPECS]


def execute(name: str, args: dict, ctx: ToolContext) -> dict:
    spec = REGISTRY.get(name)
    if not spec:
        raise ToolError({"ok": False, "error_code": "TOOL_NOT_FOUND",
                         "error": f"未知工具：{name}", "available": sorted(REGISTRY)})
    if not isinstance(args, dict):
        args = {}
    if name == "ui_action" and str(args.get("key", "")).startswith("tab.") and args.get("key") not in _TAB_KEYS:
        raise ToolError({"ok": False, "error_code": "UI_ACTION_DENIED", "error": "未知页签动作"})
    return spec["handler"](args, ctx)


def impact_text(name: str, args: dict, ctx: ToolContext) -> str:
    """写操作审批时向用户展示的影响面（只写仓库相对路径与关键参数，不写绝对路径）。"""
    if name == "run_algorithm":
        return (f"将提交一次真实推理：算法 {args.get('algo_id')}，输入 {Path(str(args.get('input', ''))).name}，"
                f"参数 {json.dumps(args.get('params') or {}, ensure_ascii=False)}；"
                "将新增 out/runs/<run_id>/ 与索引一行（不改动既有运行记录）。")
    if name == "build_reports":
        return "将重算指标并覆盖 reports/*.html 与 reports/eval.json、reports/raw/instances_*.jsonl（既有报告页会被重写）。"
    if name == "create_skill":
        return f"将新建 skills/{args.get('name')}/SKILL.md（只新增，不覆盖已有文件）。"
    if name == "update_skill":
        mode = "整体替换" if args.get("content") is not None else "追加正文"
        return (f"将修改 skills/{args.get('name')}/SKILL.md（{mode}，带 SHA-256 校验与失败回滚）；"
                "被引用的文档/工具的说明可能随之过时。")
    if name == "restore_snapshot":
        return (f"将把 {args.get('algo_id')} 的参数切到快照 {args.get('snapshot_id') or 'active'}，"
                "并写回桌面端参数表单与工作区上下文（不改运行记录与历史快照）。")
    if name == "undo_snapshot":
        return f"将把 {args.get('algo_id')} 的参数回退到上一个快照并写回界面（历史快照不删除）。"
    if name == "ui_set_params":
        return (f"将把 {args.get('algo_id')} 的参数表单改写为 {json.dumps(args.get('params') or {}, ensure_ascii=False)[:200]}"
                "（仅当界面当前算法一致时生效）。")
    return f"将执行写操作 {name}。"


def summary_of_result(name: str, result: dict) -> str:
    """给界面/会话记录用的短摘要（tool_result 气泡）。"""
    if not isinstance(result, dict):
        return str(result)[:120]
    if result.get("ok") is False:
        return f"失败：{result.get('error_code', 'ERROR')} {str(result.get('error', ''))[:100]}"
    if name == "explain_run":
        v = (result.get("verdict") or {}).get("word", "")
        return f"{result.get('run_id')} · {result.get('algo_id')} · {v}"
    if name == "list_runs":
        return f"匹配 {result.get('total_matched', 0)} 条，返回 {result.get('returned', 0)} 条"
    if name == "list_algorithms":
        return f"返回 {result.get('returned', len(result.get('algorithms') or []))} 个算法"
    if name in ("get_workspace", "workspace_text"):
        return "已读取工作区上下文" if result.get("available", True) else "工作区上下文不可用"
    if name in ("snapshot_params", "restore_snapshot", "undo_snapshot"):
        return f"快照 {result.get('snapshot_id')} · {result.get('algo_id')}"
    if name in ("create_report",):
        return f"{result.get('path')} · {result.get('bytes')} 字节 · {result.get('images')} 张图"
    if name in ("create_skill", "update_skill"):
        return f"{result.get('name')} · sha256 {str(result.get('sha256') or result.get('sha256_after'))[:12]}"
    if name == "run_algorithm":
        return f"{result.get('run_id')} · {result.get('verdict')}"
    if name in ("ui_action", "ui_select_entity", "ui_capture_view", "ui_set_params"):
        return str(result.get("summary") or "界面已更新")
    return json.dumps(result, ensure_ascii=False)[:120]
