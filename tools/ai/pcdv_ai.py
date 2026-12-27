#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""pcdv_ai.py — CloudSentry AI 助手命令行入口（桥 / 单轮对话 / 工具清单 / 配置）。

用法：
  python tools/ai/pcdv_ai.py --bridge                 # 桌面端 AiAssistantPanel 使用（JSON lines）
  python tools/ai/pcdv_ai.py -m "解释最近一次运行"     # 单轮：读工作区上下文 + 工具调用 + 回答
  python tools/ai/pcdv_ai.py -m "对比最近两次运行" --json
  python tools/ai/pcdv_ai.py -m "把参数存个快照" --yes  # 写操作自动批准（CI 用）
  python tools/ai/pcdv_ai.py --list-tools
  python tools/ai/pcdv_ai.py --config

环境变量：
  PCDV_AI_API_KEY / PCDV_AI_BASE_URL / PCDV_AI_MODEL / PCDV_AI_VISION   模型接入（env 优先）
  PCDV_AI_MOCK_FILE=<json>   测试用脚本化响应（无真实网络）
  PCDV_ROOT=<dir>            仓库根（默认由脚本位置推断）
"""
from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

if __package__ in (None, ""):
    # 直接运行脚本时 sys.path[0] 是 tools/ai/：那里有个 tools.py 会遮蔽仓库根的 tools 包，
    # 必须先把它从搜索路径里移除，再把仓库根放到最前。
    _here = Path(__file__).resolve().parent
    _root = _here.parents[1]
    sys.path = [str(_root)] + [p for p in sys.path if Path(p or ".").resolve() != _here]
    from tools.ai import aiconfig, agent, sessions  # type: ignore
    from tools.ai.bridge import Bridge  # type: ignore
    from tools.ai.tools import REGISTRY, ToolContext, tool_defs  # type: ignore
else:
    from . import aiconfig, agent, sessions
    from .bridge import Bridge
    from .tools import REGISTRY, ToolContext, tool_defs


def _print_tools(as_json: bool) -> int:
    defs = tool_defs()
    if as_json:
        print(json.dumps({"count": len(defs), "tools": defs}, ensure_ascii=False, indent=1))
        return 0
    groups = {"read": "读（read）", "ui": "界面（ui）", "write": "写（write）"}
    print(f"CloudSentry AI 工具 {len(defs)} 个：")
    for risk in ("read", "ui", "write"):
        rows = [t for t in defs if t["risk"] == risk]
        print(f"\n[{groups[risk]}] {len(rows)} 个")
        for t in rows:
            gate = " *需审批" if t.get("needs_approval") else ""
            print(f"  - {t['name']}{gate}\n      {t['description']}")
    return 0


def _ask_approval(name: str, args: dict, impact: str, yes: bool) -> bool:
    if yes:
        return True
    try:
        tty = sys.stdin.isatty()
    except Exception:
        tty = False
    sys.stderr.write(f"\n[需要审批] {name}\n{impact}\n批准执行？[y/N] ")
    sys.stderr.flush()
    if not tty:
        sys.stderr.write("（非交互终端，默认拒绝；CI 请加 --yes）\n")
        return False
    line = sys.stdin.readline().strip().lower()
    return line in ("y", "yes", "是", "批准", "approve")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="CloudSentry AI 助手")
    ap.add_argument("--bridge", action="store_true", help="启动桌面桥（stdin/stdout JSON lines）")
    ap.add_argument("-m", "--message", default="", help="单轮消息")
    ap.add_argument("--json", action="store_true", help="单轮：stdout 只输出一份摘要 JSON")
    ap.add_argument("--yes", action="store_true", help="单轮：自动批准写操作")
    ap.add_argument("--session", default="", help="继续已有会话 ID（否则新建）")
    ap.add_argument("--context", default="", help="单轮：指定工作区上下文 JSON 文件（默认 out/ai/context.json）")
    ap.add_argument("--image", action="append", default=[], help="单轮：附截图路径（可多次，最多 2 张）")
    ap.add_argument("--list-tools", action="store_true", help="列出全部工具（含风险等级与审批要求）")
    ap.add_argument("--config", action="store_true", help="查看当前 AI 配置（密钥只显示掩码）")
    ap.add_argument("--sessions", action="store_true", help="列出历史会话")
    ap.add_argument("--root", default="", help="仓库根（默认自动推断）")
    args = ap.parse_args(argv)
    root = aiconfig.repo_root(args.root or None)

    if args.bridge:
        return Bridge(root).run()
    if args.list_tools:
        return _print_tools(args.json)
    if args.config:
        cfg = aiconfig.load_config(root)
        pub = aiconfig.public_config(cfg)
        pub["mode"] = "mock" if os.environ.get("PCDV_AI_MOCK_FILE") else ("llm" if cfg.get("api_key") else "offline")
        print(json.dumps(pub, ensure_ascii=False, indent=1))
        return 0
    if args.sessions:
        print(json.dumps(sessions.list_sessions(root), ensure_ascii=False, indent=1))
        return 0
    if not args.message:
        ap.print_help()
        return 2

    # 单轮：载入或新建会话
    session = sessions.load_session(root, args.session) if args.session else None
    if session is None:
        session = sessions.create_session(root, model=aiconfig.load_config(root).get("model", ""))

    events = []

    def emit(kind, **kw):
        events.append({"kind": kind, **kw})
        if not args.json:
            if kind == "tool_call":
                sys.stderr.write(f"  · 工具 {kw.get('tool')} {json.dumps(kw.get('args') or {}, ensure_ascii=False)[:120]}\n")
            elif kind == "tool_result":
                sys.stderr.write(f"    → {'成功' if kw.get('ok') else '失败'}：{kw.get('summary')}\n")

    ctx = ToolContext(root=root, ui_call=None,
                      approve=lambda n, a, imp: _ask_approval(n, a, imp, args.yes),
                      emit=emit, session_id=session.get("session_id", ""))
    images = [str(Path(p)) for p in (args.image or []) if p][:2]

    def ui_call_unavailable(tool, a):
        return {"ok": False, "error_code": "UI_UNAVAILABLE",
                "error": "命令行模式没有桌面端：界面动作（ui_action / ui_select_entity / ui_capture_view）"
                         "请在应用内「AI 助手」使用"}

    ctx.ui_call = ui_call_unavailable
    res = agent.run_turn(root, session, args.message, ctx, images=images)
    if args.json:
        out = {k: res.get(k) for k in ("ok", "mode", "message", "session_id", "steps", "tool_calls", "model", "error_code")}
        out["events"] = events
        print(json.dumps(out, ensure_ascii=False, indent=1))
    else:
        print(res.get("message", ""))
    return 0 if res.get("ok") else (1 if res.get("error_code") in ("USER_REJECTED",) else 3)


if __name__ == "__main__":
    raise SystemExit(main())
