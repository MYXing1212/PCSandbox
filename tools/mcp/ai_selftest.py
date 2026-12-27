#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""ai_selftest.py — pcdv_ai_mcp.py 端到端自检（真实 stdio 管道，不访问外网）。

预期最后一行：`AI_MCP_SELFTEST N PASS 0 FAIL`
"""
from __future__ import annotations

import json
import os
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SERVER = Path(__file__).resolve().parent / "pcdv_ai_mcp.py"
PASS = 0
FAIL = 0


def check(ok, name, detail=""):
    global PASS, FAIL
    if ok:
        PASS += 1
        print(f"[PASS] {name}")
    else:
        FAIL += 1
        print(f"[FAIL] {name}" + (f" :: {detail}" if detail else ""))


class Client:
    def __init__(self, root: Path, read_only: bool, caller: str):
        cmd = [sys.executable, str(SERVER), "--root", str(root), "--caller", caller]
        if read_only:
            cmd.append("--read-only")
        env = os.environ.copy()
        env["PYTHONIOENCODING"] = "utf-8"
        self.proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.PIPE, env=env, cwd=str(ROOT))
        self.q: "queue.Queue[dict]" = queue.Queue()
        threading.Thread(target=self._reader, daemon=True).start()
        self.seq = 0

    def _reader(self):
        for line in self.proc.stdout:
            line = line.strip()
            if not line:
                continue
            try:
                self.q.put(json.loads(line.decode("utf-8")))
            except ValueError:
                self.q.put({"__bad__": line.decode("utf-8", "replace")})

    def raw(self, text: str):
        self.proc.stdin.write((text + "\n").encode("utf-8"))
        self.proc.stdin.flush()

    def send(self, obj: dict):
        self.raw(json.dumps(obj, ensure_ascii=False))

    def rpc(self, method: str, params=None, timeout=20):
        self.seq += 1
        rid = self.seq
        msg = {"jsonrpc": "2.0", "id": rid, "method": method}
        if params is not None:
            msg["params"] = params
        self.send(msg)
        end = time.time() + timeout
        while time.time() < end:
            try:
                m = self.q.get(timeout=max(0.05, end - time.time()))
            except queue.Empty:
                break
            if m.get("id") == rid:
                return m
        return None

    def tool(self, name: str, args=None, timeout=30):
        return self.rpc("tools/call", {"name": name, "arguments": args or {}}, timeout=timeout)

    def close(self):
        try:
            self.proc.stdin.close()
        except Exception:
            pass
        try:
            self.proc.wait(timeout=8)
        except subprocess.TimeoutExpired:
            self.proc.kill()


def tool_json(resp: dict) -> dict:
    try:
        return json.loads(resp["result"]["content"][0]["text"])
    except Exception:
        return {}


def main() -> int:
    tmp = Path(tempfile.mkdtemp(prefix="pcdv_ai_mcp_selftest_"))
    try:
        # 准备最小临时仓库：最近 run + 索引 + 工作区上下文 + skills + reports
        rows = [json.loads(l) for l in (ROOT / "out" / "runs" / "index.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
        latest = rows[-1]
        (tmp / "out" / "runs").mkdir(parents=True)
        (tmp / "out" / "runs" / "index.jsonl").write_text(json.dumps(latest, ensure_ascii=False) + "\n", encoding="utf-8")
        shutil.copytree(ROOT / "out" / "runs" / latest["run_id"], tmp / "out" / "runs" / latest["run_id"])
        (tmp / "out" / "ai").mkdir(parents=True)
        (tmp / "out" / "ai" / "context.json").write_text(json.dumps({
            "schema": "pcdv.ai.workspace/1", "updated_at": "2026-12-27T10:00:00",
            "tab": {"index": 4, "id": "measure", "title": "点云测量"},
            "backend": {"id": "ort", "label": "ONNX Runtime", "status": "ready"},
            "entities": [{"id": "e1", "name": "flange_pipe.xyz", "kind": "pointcloud", "points": 37180}],
            "selected_entity": "e1",
            "algorithm": {"algo_id": "measure.feature-extract", "params": {"max_planes": 4}}},
            ensure_ascii=False), encoding="utf-8")
        shutil.copytree(ROOT / "skills", tmp / "skills")
        (tmp / "reports").mkdir()
        (tmp / "README.md").write_text("see skills/defect-eval\n", encoding="utf-8")

        rw = Client(tmp, read_only=False, caller="ai-selftest")
        ro = Client(tmp, read_only=True, caller="ai-selftest-ro")
        try:
            init = rw.rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                          "clientInfo": {"name": "selftest", "version": "1"}})
            check(init and init.get("result", {}).get("serverInfo", {}).get("name") == "pcdv-ai"
                  and init["result"]["capabilities"].get("tools") is not None,
                  "握手 initialize：serverInfo=pcdv-ai 且声明 tools 能力")
            rw.send({"jsonrpc": "2.0", "method": "notifications/initialized"})
            ping = rw.rpc("ping")
            check(ping and ping.get("id") == rw.seq, "通知不回包，后续请求 id 对齐")

            tl = rw.rpc("tools/list")
            tools = tl.get("result", {}).get("tools", [])
            names = [t["name"] for t in tools]
            writes = [t["name"] for t in tools if not t["annotations"]["readOnlyHint"]]
            check(len(tools) == 10 and set(writes) == {"create_report", "create_skill", "update_skill"}
                  and all("annotations" in t for t in tools),
                  "tools/list：10 个工具，写工具 3 个（annotations.readOnlyHint=false）")
            check("get_workspace" in names and "explain_run" in names and "update_skill" in names,
                  "tools/list：包含工作区/解释/技能工具")

            ws = rw.tool("get_workspace", {})
            wj = tool_json(ws)
            check(ws["result"].get("isError") is False and wj.get("available") is True
                  and "点云测量" in wj.get("text", ""), "get_workspace 返回工作区快照与紧凑文本")
            ws2 = rw.tool("get_workspace", {"text_only": True})
            check("workspace" not in tool_json(ws2) and "点云测量" in tool_json(ws2).get("text", ""),
                  "get_workspace text_only 只回文本")

            ex = tool_json(rw.tool("explain_run", {}))
            check(ex.get("ok") and ex.get("run_id") == latest["run_id"] and ex.get("summary_zh"),
                  "explain_run 省略 run_id 取最新并给摘要")

            snap = tool_json(rw.tool("list_snapshots", {}))
            check(snap.get("ok") and snap.get("algo_count") == 0, "list_snapshots 空历史返回 ok")

            rep = rw.tool("create_report", {"title": "MCP 报告", "summary": "由 pcdv_ai_mcp 生成的验证报告。",
                                            "title_en": "MCP Report", "summary_en": "Generated via pcdv_ai_mcp."})
            rj = tool_json(rep)
            check(rj.get("ok") and (tmp / rj.get("path", "x")).exists()
                  and rj.get("languages") == ["zh", "en"], "create_report 写报告文件并回 path/languages")
            rr = tool_json(rw.tool("read_report", {}))
            check(rr.get("ok") and "MCP 报告" in rr.get("text", ""), "read_report 读回最新 AI 报告")

            sk = tool_json(rw.tool("list_skills", {}))
            check(sk.get("ok") and sk.get("count") == 3, "list_skills 列出 3 个技能")
            rd = tool_json(rw.tool("read_skill", {"name": "defect-eval"}))
            check(rd.get("ok") and len(rd.get("sha256", "")) == 64 and "README.md" in rd.get("references", []),
                  "read_skill 返回 SHA-256 与引用列表")
            cr = tool_json(rw.tool("create_skill", {"name": "mcp-skill", "description": "MCP 自检创建的技能"}))
            check(cr.get("ok") and (tmp / "skills" / "mcp-skill" / "SKILL.md").exists(),
                  "create_skill 原子写入 skills/mcp-skill/SKILL.md")
            bad = rw.tool("update_skill", {"name": "mcp-skill", "expected_sha256": "0" * 64, "append": "\n- x\n"})
            check(bad["result"].get("isError") is True and tool_json(bad).get("error_code") == "SKILL_HASH_MISMATCH",
                  "update_skill 错误哈希 → isError + SKILL_HASH_MISMATCH")
            up = tool_json(rw.tool("update_skill", {"name": "mcp-skill", "expected_sha256": cr["sha256"],
                                                    "append": "\n## 补充\n- 追加一行\n"}))
            check(up.get("ok") and up.get("sha256_after") != cr["sha256"]
                  and "追加一行" in (tmp / "skills" / "mcp-skill" / "SKILL.md").read_text(encoding="utf-8"),
                  "update_skill 正确哈希 → 追加成功并换哈希")
            imp = rw.tool("update_skill", {"name": "defect-eval", "expected_sha256": rd["sha256"], "append": "\n- x\n"})
            check(imp["result"].get("isError") is True and tool_json(imp).get("error_code") == "SKILL_IMPACT_UNCONFIRMED"
                  and "README.md" in tool_json(imp).get("references", []),
                  "update_skill 被引用未确认 → SKILL_IMPACT_UNCONFIRMED 携影响面")

            # 只读实例：写工具 -32012 且不落盘
            before = sorted(p.name for p in (tmp / "reports").iterdir())
            denied = ro.tool("create_report", {"title": "不应生成", "summary": "只读拒绝"})
            check("error" in denied and denied["error"]["code"] == -32012,
                  "只读实例 create_report → JSON-RPC -32012 READ_ONLY")
            denied2 = ro.tool("create_skill", {"name": "denied-skill", "description": "x"})
            check("error" in denied2 and denied2["error"]["code"] == -32012 and not (tmp / "skills" / "denied-skill").exists(),
                  "只读实例 create_skill → -32012 且不创建目录")
            after = sorted(p.name for p in (tmp / "reports").iterdir())
            check(before == after, "只读拒绝不产生报告文件")
            ro_ws = tool_json(ro.tool("get_workspace", {}))
            check(ro_ws.get("available") is True, "只读实例仍可读取工作区")

            # 协议错误
            rw.raw("{not json")
            m = rw.q.get(timeout=5)
            check(m.get("error", {}).get("code") == -32700, "非法 JSON → -32700 Parse error")
            mm = rw.rpc("no/such/method")
            check(mm and mm.get("error", {}).get("code") == -32601, "未知方法 → -32601")
            rl = rw.rpc("resources/list")
            check(rl and rl.get("result", {}).get("resources") == [], "resources/list 占位空列表")

            audit = (tmp / "out" / "ai" / "mcp_audit.jsonl").read_text(encoding="utf-8")
            lines = [json.loads(l) for l in audit.splitlines() if l.strip()]
            check(any(x["tool"] == "create_report" and x["ok"] for x in lines)
                  and any(x["tool"] == "update_skill" and x.get("error_code") == "SKILL_HASH_MISMATCH" for x in lines),
                  "审计 out/ai/mcp_audit.jsonl 记录成功与失败调用")
            check(all(x.get("caller") for x in lines) and not any("api_key" in json.dumps(x) for x in lines),
                  "审计含 caller 且不记录密钥")
        finally:
            rw.close()
            ro.close()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print(f"AI_MCP_SELFTEST {PASS} PASS {FAIL} FAIL")
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
