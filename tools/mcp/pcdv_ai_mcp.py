#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""pcdv_ai_mcp.py — CloudSentry AI MCP server（纯标准库，stdio JSON-RPC 2.0）。

定位：把 AI 子系统里的「读工作区 / 解释运行 / 参数快照 / 技能维护 / AI 报告」
以受治理的 MCP 工具暴露给外部 Agent（VS Code、Cline、Claude Desktop、自写脚本）。
与 tools/mcp/pcdv_mcp.py（推理执行面：10 工具）正交，本 server 专注 AI 产物与上下文。

工具（10 个，tools/list 可见；带 annotations.readOnlyHint）：
  1. get_workspace    read   读桌面端实时工作区快照（out/ai/context.json）+ 紧凑文本
  2. explain_run      read   解释一条运行（省略 run_id 取最新）：判定/指标/基线对比/中文摘要
  3. list_snapshots   read   列参数快照历史（可按 algo_id 过滤）
  4. diff_snapshots   read   对比同一算法两版参数快照
  5. create_report    write  生成 AI 测试报告 reports/ai_report_*.html（自包含、内嵌截图）
  6. read_report      read   读报告正文（去标签纯文本，支持 query / max_chars）
  7. list_skills      read   列领域技能
  8. read_skill       read   读技能全文 + SHA-256 + 引用影响面
  9. create_skill     write  新建技能（校验 frontmatter 与章节后原子写入）
 10. update_skill     write  修改技能（必须带 expected_sha256；被引用需 confirmed_impact）

错误码：-32700 / -32600 / -32601 / -32602 / -32012 READ_ONLY。
审计：out/ai/mcp_audit.jsonl（追加写；只记工具名、参数键、结果码，不记密钥/点云内容）。

用法：
  python tools/mcp/pcdv_ai_mcp.py [--root <仓库根>] [--read-only] [--caller <名字>]
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import time
import traceback
from pathlib import Path

ROOT_DEFAULT = Path(__file__).resolve().parents[2]
if str(ROOT_DEFAULT) not in sys.path:
    sys.path.insert(0, str(ROOT_DEFAULT))

from tools.ai import AI_VERSION, skills as skills_mod  # noqa: E402
from tools.ai.report import create_report, read_report  # noqa: E402
from tools.ai.runs import ToolError, explain_run  # noqa: E402
from tools.ai.snapshots import diff_snapshots, list_snapshots  # noqa: E402
from tools.ai.workspace import load_context, workspace_text  # noqa: E402

SERVER_NAME = "pcdv-ai"
SERVER_TITLE = "CloudSentry AI 服务"
DEFAULT_PROTOCOL = "2025-06-18"
WRITE_TOOLS = {"create_report", "create_skill", "update_skill"}


def _obj(props=None, required=None):
    return {"type": "object", "properties": props or {}, "required": required or []}


_P = {"type": "string"}


def _msg_path(obj: dict, *keys) -> str:
    for k in keys:
        if isinstance(obj.get(k), str):
            return obj[k]
    return ""


def tool_schemas() -> list[dict]:
    s = [
        {"name": "get_workspace", "description": "读取桌面端实时工作区快照（当前页签、实体、算法与参数、视图、特征摘要）与紧凑文本摘要。",
         "inputSchema": _obj({"text_only": {"type": "boolean", "description": "只返回紧凑文本"}})},
        {"name": "explain_run", "description": "解释一条运行（省略 run_id 取最新）：判定/关键指标/digest/基线对比/中文摘要。",
         "inputSchema": _obj({"run_id": _P})},
        {"name": "list_snapshots", "description": "列出参数快照历史（可按 algo_id 过滤）。",
         "inputSchema": _obj({"algo_id": _P})},
        {"name": "diff_snapshots", "description": "对比同一算法两版参数快照（省略 a/b 时对比 active 与上一版）。",
         "inputSchema": _obj({"algo_id": _P, "a": _P, "b": _P}, ["algo_id"])},
        {"name": "create_report", "description": "生成 AI 测试报告 reports/ai_report_<时间戳>.html（自包含；zh/en/ko 可选；最多内嵌 6 张截图）。",
         "inputSchema": _obj({"title": _P, "summary": _P, "title_en": _P, "summary_en": _P,
                              "title_ko": _P, "summary_ko": _P, "body": _P, "body_en": _P,
                              "run_ids": {"type": "array", "items": {"type": "string"}},
                              "images": {"type": "array", "items": {"type": "string"}}},
                             ["title", "summary"])},
        {"name": "read_report", "description": "读取 AI 报告正文（默认最新；可指定 page/query/max_chars）。",
         "inputSchema": _obj({"page": _P, "query": _P, "max_chars": {"type": "integer"}})},
        {"name": "list_skills", "description": "列出 skills/ 下的领域技能。", "inputSchema": _obj()},
        {"name": "read_skill", "description": "读取技能全文、SHA-256 与引用影响面（修改前先读）。",
         "inputSchema": _obj({"name": _P}, ["name"])},
        {"name": "create_skill", "description": "新建领域技能 skills/<name>/SKILL.md（校验 frontmatter 与必需章节）。",
         "inputSchema": _obj({"name": _P, "description": _P, "body": _P, "risk": _P,
                              "tools": {"type": "array", "items": {"type": "string"}}, "version": _P},
                             ["name", "description"])},
        {"name": "update_skill", "description": "修改技能：必须带 expected_sha256；被引用时需 confirmed_impact=true。",
         "inputSchema": _obj({"name": _P, "expected_sha256": _P, "content": _P, "append": _P,
                              "confirmed_impact": {"type": "boolean"}}, ["name", "expected_sha256"])},
    ]
    for t in s:
        t["annotations"] = {"readOnlyHint": t["name"] not in WRITE_TOOLS, "destructiveHint": False,
                            "openWorldHint": False}
    return s


class Server:
    def __init__(self, root: Path, read_only: bool, caller: str, audit_path: Path):
        self.root = root.resolve()
        self.read_only = read_only
        self.caller = caller
        self.audit_path = audit_path
        self.protocol = DEFAULT_PROTOCOL

    # ---- 审计 ----
    def audit(self, tool: str, args: dict, ok: bool, error_code=None, duration_ms: int = 0) -> None:
        safe = {}
        for k, v in (args or {}).items():
            if k in ("api_key", "key"):
                safe[k] = "***"
            elif isinstance(v, str):
                safe[k] = v[:120]
            elif isinstance(v, (int, float, bool)) or v is None:
                safe[k] = v
            else:
                safe[k] = f"<{type(v).__name__}:{len(json.dumps(v, ensure_ascii=False))}>"
        line = {"ts": time.strftime("%Y-%m-%dT%H:%M:%S"), "caller": self.caller, "server": SERVER_NAME,
                "tool": tool, "risk": "write" if tool in WRITE_TOOLS else "read",
                "read_only": self.read_only, "args": safe, "ok": ok,
                "error_code": error_code, "duration_ms": duration_ms}
        try:
            self.audit_path.parent.mkdir(parents=True, exist_ok=True)
            with self.audit_path.open("a", encoding="utf-8") as fh:
                fh.write(json.dumps(line, ensure_ascii=False) + "\n")
        except OSError:
            pass

    # ---- 工具执行 ----
    def call_tool(self, name: str, args: dict) -> dict:
        if name in WRITE_TOOLS and self.read_only:
            raise RpcError(-32012, f"READ_ONLY：{name} 是写工具，--read-only 下拒绝执行", {"tool": name})
        if name == "get_workspace":
            ws = load_context(self.root)
            if ws is None:
                return {"ok": True, "available": False,
                        "error": "工作区上下文尚未生成（桌面端打开 AI 助手或运行 pcdv.exe --ai-context）"}
            if args.get("text_only"):
                return {"ok": True, "available": True, "text": workspace_text(ws)}
            return {"ok": True, "available": True, "workspace": ws, "text": workspace_text(ws)}
        if name == "explain_run":
            return explain_run({"run_id": args.get("run_id")}, self.root)
        if name == "list_snapshots":
            return list_snapshots(self.root, args.get("algo_id"))
        if name == "diff_snapshots":
            return diff_snapshots(self.root, args.get("algo_id", ""), args.get("a"), args.get("b"))
        if name == "create_report":
            return create_report(self.root, args.get("title", ""), args.get("summary", ""),
                                 title_en=args.get("title_en", ""), summary_en=args.get("summary_en", ""),
                                 title_ko=args.get("title_ko", ""), summary_ko=args.get("summary_ko", ""),
                                 body=args.get("body", ""), body_en=args.get("body_en", ""),
                                 run_ids=args.get("run_ids"), images=args.get("images"))
        if name == "read_report":
            return read_report(self.root, args.get("page"), args.get("query"),
                               int(args.get("max_chars") or 4000))
        if name == "list_skills":
            return skills_mod.list_skills(self.root)
        if name == "read_skill":
            return skills_mod.read_skill(self.root, args.get("name", ""))
        if name == "create_skill":
            return skills_mod.create_skill(self.root, args.get("name", ""), args.get("description", ""),
                                           args.get("body", ""),
                                           args.get("risk") or "read-then-write-with-approval",
                                           args.get("tools"), args.get("version") or "1.0")
        if name == "update_skill":
            return skills_mod.update_skill(self.root, args.get("name", ""), args.get("expected_sha256", ""),
                                           args.get("content"), args.get("append"),
                                           bool(args.get("confirmed_impact", False)))
        raise RpcError(-32602, f"未知工具：{name}")

    # ---- JSON-RPC ----
    def handle(self, req: dict):
        method = req.get("method")
        rid = req.get("id")
        params = req.get("params") if isinstance(req.get("params"), dict) else {}
        if method == "initialize":
            self.protocol = str(params.get("protocolVersion") or DEFAULT_PROTOCOL)
            return {"jsonrpc": "2.0", "id": rid, "result": {
                "protocolVersion": self.protocol,
                "capabilities": {"tools": {"listChanged": False}},
                "serverInfo": {"name": SERVER_NAME, "title": SERVER_TITLE, "version": AI_VERSION},
            }}
        if method == "notifications/initialized" or (isinstance(method, str) and method.startswith("notifications/")):
            return None
        if method == "ping":
            return {"jsonrpc": "2.0", "id": rid, "result": {}}
        if method == "tools/list":
            return {"jsonrpc": "2.0", "id": rid, "result": {"tools": tool_schemas()}}
        if method == "resources/list":
            return {"jsonrpc": "2.0", "id": rid, "result": {"resources": []}}
        if method == "prompts/list":
            return {"jsonrpc": "2.0", "id": rid, "result": {"prompts": []}}
        if method == "tools/call":
            name = params.get("name")
            args = params.get("arguments") if isinstance(params.get("arguments"), dict) else {}
            t0 = time.time()
            try:
                res = self.call_tool(str(name), args)
                self.audit(str(name), args, True, None, int((time.time() - t0) * 1000))
                return {"jsonrpc": "2.0", "id": rid, "result": {
                    "content": [{"type": "text", "text": json.dumps(res, ensure_ascii=False)}],
                    "isError": bool(isinstance(res, dict) and res.get("ok") is False),
                }}
            except RpcError as exc:
                self.audit(str(name), args, False, str(exc.code), int((time.time() - t0) * 1000))
                return {"jsonrpc": "2.0", "id": rid, "error": {"code": exc.code, "message": exc.message, "data": exc.data}}
            except ToolError as exc:
                code = (exc.payload or {}).get("error_code")
                self.audit(str(name), args, False, code, int((time.time() - t0) * 1000))
                return {"jsonrpc": "2.0", "id": rid, "result": {
                    "content": [{"type": "text", "text": json.dumps(exc.payload, ensure_ascii=False)}],
                    "isError": True}}
            except Exception as exc:
                self.audit(str(name), args, False, "INTERNAL", int((time.time() - t0) * 1000))
                sys.stderr.write(traceback.format_exc())
                return {"jsonrpc": "2.0", "id": rid, "error": {"code": -32603, "message": f"内部错误：{exc}"}}
        return {"jsonrpc": "2.0", "id": rid, "error": {"code": -32601, "message": f"Method not found: {method}"}}

    def serve(self) -> int:
        for raw in sys.stdin:
            raw = raw.strip()
            if not raw:
                continue
            try:
                req = json.loads(raw)
            except ValueError:
                self._write({"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": "Parse error"}})
                continue
            if not isinstance(req, dict) or "method" not in req:
                self._write({"jsonrpc": "2.0", "id": req.get("id") if isinstance(req, dict) else None,
                             "error": {"code": -32600, "message": "Invalid Request"}})
                continue
            try:
                resp = self.handle(req)
            except Exception as exc:  # 兜底
                sys.stderr.write(traceback.format_exc())
                resp = {"jsonrpc": "2.0", "id": req.get("id"), "error": {"code": -32603, "message": str(exc)}}
            if resp is not None:
                self._write(resp)
        return 0

    def _write(self, obj: dict) -> None:
        sys.stdout.write(json.dumps(obj, ensure_ascii=False, separators=(",", ":")) + "\n")
        sys.stdout.flush()


class RpcError(Exception):
    def __init__(self, code: int, message: str, data=None):
        super().__init__(message)
        self.code = code
        self.message = message
        self.data = data


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="CloudSentry AI MCP server")
    ap.add_argument("--root", default=str(ROOT_DEFAULT))
    ap.add_argument("--read-only", action="store_true")
    ap.add_argument("--caller", default=os.environ.get("PCDV_MCP_CALLER") or "unknown")
    ap.add_argument("--audit", default="")
    args = ap.parse_args(argv)
    root = Path(args.root).resolve()
    audit = Path(args.audit) if args.audit else (root / "out" / "ai" / "mcp_audit.jsonl")
    return Server(root, args.read_only, args.caller, audit).serve()


if __name__ == "__main__":
    raise SystemExit(main())
