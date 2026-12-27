# -*- coding: utf-8 -*-
"""agent.py — 工具调用循环：读工作区 → 调工具 → 写操作审批 → 回填结果 → 最终回答。

参考 MossFlow「AI 是能操作流程的 Agent」：
  - 读得懂（get_workspace / list_runs / explain_run 等结构化读取，不靠截图猜）；
  - 改得动、跑得起来（run_algorithm / ui_* / snapshot / skill / report，写操作先审批）；
  - 无密钥时离线确定性路由（offline），界面不报错、仍可查数据与切换视图。
"""
from __future__ import annotations

import json
import os
import re
import time

from . import aiconfig, llm, sessions
from .runs import ToolError
from .tools import REGISTRY, ToolContext, execute, impact_text, summary_of_result, tool_defs

MAX_TOOL_CHARS = 6000

SYSTEM_PROMPT = """你是「鉴云 CloudSentry」桌面软件内置的 AI 助手，面向工业点云算法验证（去噪 / 配准 / 缺陷检测 / 测量与逆向建模）。
你的能力来自工具调用，不是猜：
1. 涉及「当前 / 现在 / 这个 / 选中」的问题，先调用 get_workspace 或 workspace_text；涉及历史运行与判定，用 list_runs / explain_run / compare_runs；不要编造 run_id、指标或参数。
2. 需要运行新推理时：先用 get_algorithm 确认参数 schema，再调用 run_algorithm（写操作，系统会自动弹审批，你不需要也无法代替用户确认），成功后用 explain_run 解读结果。
3. 版本管理：snapshot_params / list_snapshots / diff_snapshots / restore_snapshot / undo_snapshot；修改前先存快照。
4. 技能与报告：新建技能先 skill_help，修改技能先 read_skill 并把 sha256 作为 expected_sha256；被引用时先向用户说明影响面再用 confirmed_impact=true 重试。需要沉淀结论时用 create_report（可附 out/ai/shots 下的截图）。
5. 界面动作：ui_action 只允许白名单（view.* / layout.* / tab.* / depth.pseudoColor / defect.highlight 等）；不确定按键时先用 get_workspace 看当前状态。
6. 工具返回 ok=false 时，向用户解释 error_code 与原因，并给出可执行的下一步；不要静默重试危险操作。
7. 回答用简体中文，简洁、给具体数值与 ID（如 run_id、verdict、coverage、root_rms）；不要用 emoji；不要声称做过尚未执行的操作。
"""


def _emit(ctx: ToolContext, kind: str, **kw):
    try:
        ctx.emit(kind, **kw)
    except Exception:
        pass


def _clip(text: str, limit: int = MAX_TOOL_CHARS) -> str:
    if len(text) <= limit:
        return text
    return text[:limit] + f"\n…（已截断，共 {len(text)} 字符；可用更精确的参数或 read_report 分页读取）"


def _call_tool(name: str, args: dict, ctx: ToolContext, call_id: str) -> tuple[dict, bool]:
    """执行单个工具（含审批）；返回 (result, approved)。"""
    spec = REGISTRY.get(name)
    _emit(ctx, "tool_call", call_id=call_id, tool=name, args=args,
          risk=(spec or {}).get("risk", "read"), needs_approval=bool((spec or {}).get("needs_approval")))
    if spec is None:
        return {"ok": False, "error_code": "TOOL_NOT_FOUND",
                "error": f"未知工具：{name}", "available": sorted(REGISTRY)}, True
    if spec.get("needs_approval"):
        impact = impact_text(name, args, ctx)
        allowed = bool(ctx.approve(name, args, impact)) if ctx.approve else False
        _emit(ctx, "approval_resolved", call_id=call_id, tool=name, approved=allowed)
        if not allowed:
            return {"ok": False, "error_code": "USER_REJECTED",
                    "error": "用户未批准该写操作（已取消，未产生任何写入）"}, False
    t0 = time.time()
    try:
        result = execute(name, args, ctx)
    except ToolError as exc:
        result = exc.payload
    except Exception as exc:  # 工具内部异常不外抛，回填给模型
        result = {"ok": False, "error_code": "TOOL_INTERNAL_ERROR", "error": str(exc)}
    if not isinstance(result, dict):
        result = {"ok": True, "value": result}
    _audit(ctx, name, args, result)
    _emit(ctx, "tool_result", call_id=call_id, tool=name, ok=result.get("ok", True) is not False,
          summary=summary_of_result(name, result), duration_ms=int((time.time() - t0) * 1000))
    return result, True


def _audit(ctx: ToolContext, name: str, args: dict, result: dict) -> None:
    """工具审计：只记工具名/参数键/结果码/耗时，不记密钥、点云内容与绝对路径。"""
    try:
        from .aiconfig import ai_dir
        p = ai_dir(ctx.root) / "audit.jsonl"
        safe_args = {}
        for k, v in (args or {}).items():
            if k in ("api_key", "key"):
                safe_args[k] = "***"
            elif isinstance(v, (str, int, float, bool)) or v is None:
                safe_args[k] = (str(v)[:120] if isinstance(v, str) else v)
            else:
                safe_args[k] = f"<{type(v).__name__}:{len(str(v))}>"
        entry = {"ts": time.strftime("%Y-%m-%dT%H:%M:%S"), "actor": "pcdv-ai",
                 "session_id": ctx.session_id, "tool": name,
                 "spec": REGISTRY.get(name, {}).get("risk", "read"),
                 "args": safe_args, "ok": result.get("ok", True) is not False,
                 "error_code": result.get("error_code")}
        with p.open("a", encoding="utf-8") as fh:
            fh.write(json.dumps(entry, ensure_ascii=False) + "\n")
    except OSError:
        pass


def run_turn(root, session: dict, text: str, ctx: ToolContext, images: list | None = None,
             max_steps: int = 8) -> dict:
    """处理一轮用户消息：追加会话 → 工具循环 → 最终回答；返回结构化结果。"""
    cfg = aiconfig.load_config(root)
    mode = "mock" if os.environ.get("PCDV_AI_MOCK_FILE") else ("llm" if cfg.get("api_key") else "offline")
    if mode == "offline":
        return run_offline(root, session, text, ctx, images)

    sessions.append_transcript(session, "user", text)
    content = llm.build_user_content(text, images, bool(cfg.get("vision")))
    sessions.append_message(session, {"role": "user", "content": content})
    tools = llm.tools_payload(tool_defs())
    tool_count = 0
    steps = 0
    _emit(ctx, "state", state="thinking", mode=mode)
    for steps in range(1, max_steps + 1):
        messages = [{"role": "system", "content": SYSTEM_PROMPT}] + session["messages"]
        try:
            msg = llm.chat(cfg, messages, tools)
        except llm.LlmError as exc:
            sessions.append_transcript(session, "error", f"{exc.code}：{exc.message}")
            sessions.save_session(session, root)
            _emit(ctx, "error", error_code=exc.code, message=exc.message)
            _emit(ctx, "state", state="idle", mode=mode)
            return {"ok": False, "mode": mode, "error_code": exc.code, "message": exc.message,
                    "session_id": session.get("session_id"), "steps": steps - 1, "tool_calls": tool_count}
        calls = llm.parse_tool_calls(msg)
        if not calls:
            final = (msg.get("content") or "").strip() or "（模型未返回文本）"
            sessions.append_message(session, {"role": "assistant", "content": final})
            sessions.append_transcript(session, "assistant", final, model=cfg.get("model"))
            sessions.save_session(session, root)
            _emit(ctx, "assistant_message", text=final)
            _emit(ctx, "state", state="idle", mode=mode)
            return {"ok": True, "mode": mode, "message": final, "session_id": session.get("session_id"),
                    "steps": steps, "tool_calls": tool_count, "model": cfg.get("model")}
        # 保留 assistant 的 tool_calls（去掉 mock 内部字段）
        assistant_msg = {"role": "assistant", "content": msg.get("content") or "",
                         "tool_calls": msg.get("tool_calls") or []}
        sessions.append_message(session, assistant_msg)
        for tc in calls:
            tool_count += 1
            result, _approved = _call_tool(tc["name"], tc["arguments"], ctx, tc["id"])
            clipped = _clip(json.dumps(result, ensure_ascii=False))
            sessions.append_message(session, {"role": "tool", "tool_call_id": tc["id"], "content": clipped})
            sessions.append_transcript(session, "tool", summary_of_result(tc["name"], result),
                                       tool=tc["name"], ok=result.get("ok", True) is not False)
        sessions.save_session(session, root)
    msg = f"工具调用超过最大步数（{max_steps}），已停止本轮。请把任务拆小或补充说明。"
    sessions.append_transcript(session, "error", "MAX_STEPS")
    sessions.save_session(session, root)
    _emit(ctx, "error", error_code="MAX_STEPS", message=msg)
    _emit(ctx, "state", state="idle", mode=mode)
    return {"ok": False, "mode": mode, "error_code": "MAX_STEPS", "message": msg,
            "session_id": session.get("session_id"), "steps": steps, "tool_calls": tool_count}


# ---------------------------------------------------------------------------
# 离线确定性路由（无密钥 / 无网络时）
# ---------------------------------------------------------------------------
def _has(t: str, words) -> bool:
    return any(w in t for w in words)


def _route_offline(text: str) -> list[tuple[str, dict]]:
    t = text.lower()
    # 页签
    for w, tab in (("文件", "file"), ("去噪", "denoise"), ("配准", "register"),
                   ("缺陷", "defect"), ("测量", "measure")):
        if _has(t, (f"切到{w}", f"{w}页", f"打开{w}", f"tab.{tab}")):
            return [("ui_action", {"key": f"tab.{tab}"})]
    # 视图预设
    for w, key in (("俯视", "view.top"), ("仰视", "view.bottom"), ("前视", "view.front"),
                   ("后视", "view.back"), ("左视", "view.left"), ("右视", "view.right"),
                   ("等轴", "view.iso"), ("贴合", "view.fit"), ("网格", "view.grid"),
                   ("坐标轴", "view.axes"), ("伪彩", "depth.pseudoColor"),
                   ("缺陷高亮", "defect.highlight")):
        if w in t:
            return [("ui_action", {"key": key})]
    if _has(t, ("四视口", "quad")):
        return [("ui_action", {"key": "layout.quad"})]
    if _has(t, ("双视口", "分屏", "split")):
        return [("ui_action", {"key": "layout.split"})]
    if _has(t, ("单视口", "single")):
        return [("ui_action", {"key": "layout.single"})]
    # 数据查询
    if _has(t, ("对比", "比较", "compare", "diff")):
        return [("list_runs", {"limit": 2}), ("__compare_latest__", {})]
    if _has(t, ("解释", "分析", "判定", "为什么", "怎么回事", "explain")):
        return [("explain_run", {})]
    if _has(t, ("最近运行", "运行记录", "历史", "列表", "runs", "status")):
        return [("list_runs", {"limit": 5})]
    if _has(t, ("算法", "algorithms")):
        return [("list_algorithms", {})]
    if _has(t, ("工作区", "当前状态", "现在", "上下文", "workspace")):
        return [("workspace_text", {})]
    if _has(t, ("撤销快照", "undo")):
        ws = _workspace_algo()
        if ws:
            return [("undo_snapshot", {"algo_id": ws})]
        return [("__hint__", {"text": "需要当前算法才能撤销参数快照。"})]
    if _has(t, ("快照", "snapshot")):
        ws = _workspace_algo()
        if ws and _has(t, ("存", "保存", "创建", "拍")):
            return [("snapshot_params", {"algo_id": ws, "note": "离线指令"})]
        return [("list_snapshots", {})]
    if _has(t, ("技能", "skill")):
        return [("list_skills", {})]
    if _has(t, ("配置", "模型", "密钥", "config")):
        return [("ai_config", {})]
    if _has(t, ("运行", "推理", "执行", "跑")):
        return [("__hint__", {"text": "离线模式不解析算法目标：请配置模型密钥后直接用自然语言下指令，或先切到对应页签点击「执行」，也可以用 pcdv_cli run。"})]
    return [("__hint__", {"text": "离线指令可识别：俯视/等轴/四视口/双视口/单视口/切到测量页/最近运行/解释最近运行/对比最近两次/算法清单/工作区状态/查看或保存快照/技能清单。更自由的指令请配置模型密钥。"})]


def _workspace_algo() -> str:
    from .workspace import load_context
    ws = load_context() or {}
    return str((ws.get("algorithm") or {}).get("algo_id") or "")


def _offline_text(tool: str, res: dict) -> str:
    if not isinstance(res, dict):
        return str(res)
    if res.get("ok") is False:
        return f"未完成：{res.get('error_code', 'ERROR')} — {res.get('error', '')}"
    if tool in ("workspace_text", "get_workspace"):
        return res.get("text") or "工作区上下文不可用。"
    if tool == "explain_run":
        return res.get("summary_zh") or "（无摘要）"
    if tool == "list_runs":
        rows = res.get("runs") or []
        if not rows:
            return "尚无运行记录。"
        lines = [f"最近 {len(rows)} 条运行（共 {res.get('total_in_index', '?')} 条）："]
        for r in rows:
            lines.append(f"- {r.get('run_id')} · {r.get('algo_id')} · {r.get('status')} · 判定 {r.get('verdict_word')}"
                         f" · {r.get('duration_ms')} ms")
        return "\n".join(lines)
    if tool == "compare_runs":
        return f"{res.get('run_id_a')} 与 {res.get('run_id_b')}：{res.get('equivalence_word', res.get('equivalence'))}"
    if tool == "list_algorithms":
        algos = res.get("algorithms") or []
        return "算法（%d 个）：%s" % (res.get("total", len(algos)),
                                    "、".join(a.get("id", "?") for a in algos[:24]))
    if tool == "list_snapshots":
        algos = res.get("algorithms") or []
        if not algos:
            return "尚无参数快照。"
        return "参数快照：" + "；".join(f"{a['algo_id']} 共 {a['count']} 版，active={a.get('active')}"
                                    for a in algos)
    if tool == "snapshot_params":
        return f"已保存参数快照 {res.get('snapshot_id')}（{res.get('algo_id')}，共 {res.get('count')} 版）"
    if tool == "list_skills":
        skills = res.get("skills") or []
        return "技能（%d 个）：%s" % (res.get("count", 0),
                                    "、".join(f"{s.get('name')}（{s.get('description', '')[:24]}）" for s in skills))
    if tool == "ai_config":
        c = res.get("config") or {}
        return (f"AI 模式：{res.get('mode')}；模型 {c.get('model')}；Base URL {c.get('base_url')}；"
                f"密钥 {c.get('key_masked')}（来源 {c.get('key_source')}）")
    if tool == "ui_action":
        return f"已执行界面动作：{res.get('key') or res.get('summary') or '完成'}"
    return summary_of_result(tool, res)


def run_offline(root, session: dict, text: str, ctx: ToolContext, images=None) -> dict:
    mode = "offline"
    sessions.append_transcript(session, "user", text)
    sessions.append_message(session, {"role": "user", "content": text})
    plan = _route_offline(text)
    lines = []
    tool_count = 0
    prev_result: dict | None = None
    for i, (name, args) in enumerate(plan):
        call_id = f"off_{i + 1}"
        if name == "__hint__":
            lines.append(args.get("text", ""))
            continue
        if name == "__compare_latest__":
            rows = (prev_result or {}).get("runs") or []
            if len(rows) >= 2:
                name, args = "compare_runs", {"run_id_a": rows[1]["run_id"], "run_id_b": rows[0]["run_id"]}
            else:
                lines.append("不足两条运行记录，无法对比。")
                continue
        tool_count += 1
        res, _ = _call_tool(name, args, ctx, call_id)
        prev_result = res
        sessions.append_message(session, {"role": "assistant", "content": f"（离线执行工具 {name}）"})
        sessions.append_message(session, {"role": "tool", "tool_call_id": call_id,
                                          "content": _clip(json.dumps(res, ensure_ascii=False))})
        line = _offline_text(name, res)
        sessions.append_transcript(session, "tool", summary_of_result(name, res),
                                   tool=name, ok=res.get("ok", True) is not False)
        lines.append(line)
    final = "\n".join(x for x in lines if x) or "（未匹配到可执行的离线指令）"
    sessions.append_message(session, {"role": "assistant", "content": final})
    sessions.append_transcript(session, "assistant", final, mode="offline")
    sessions.save_session(session, root)
    _emit(ctx, "assistant_message", text=final)
    _emit(ctx, "state", state="idle", mode=mode)
    return {"ok": True, "mode": mode, "message": final, "session_id": session.get("session_id"),
            "steps": 1, "tool_calls": tool_count, "model": ""}
