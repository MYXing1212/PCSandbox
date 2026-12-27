# -*- coding: utf-8 -*-
"""bridge.py — 桌面端 AI 助手桥：stdin/stdout 行分隔 JSON 协议。

桌面端（C++ AiAssistantPanel）启动 `python tools/ai/pcdv_ai.py --bridge`，
通过本协议交换：工作区上下文、对话事件、写操作审批、界面动作请求、配置与会话管理。

桌面 → 桥：
  {"type":"hello","context":{…}}          握手（带首份工作区上下文）
  {"type":"context","context":{…}}        更新工作区上下文
  {"type":"chat","id":"u1","text":"…","images":["out/ai/shots/…png"]}
  {"type":"approval","request_id":"ap-1","allow":true|false}
  {"type":"ui_result","request_id":"ui-1","ok":true,"data":{…}}
  {"type":"config_get"|"config_set"|"reset_key"|"test_connection"|"list_sessions"|
            "new_session"|"load_session"|"delete_session"}
桥 → 桌面：
  {"type":"ready","version","mode","config":{…},"sessions":[…],"tools":n,"ui":true}
  {"type":"config","config":{…}} / {"type":"config_test","ok":…}
  {"type":"sessions","sessions":[…]} / {"type":"session_loaded","session":{…}}
  {"type":"event","kind":"state|tool_call|tool_result|need_approval|approval_resolved|
                    assistant_message|error","…"}
  {"type":"ui_request","request_id","tool","args"}
  {"type":"turn_done","id","ok","mode","session_id","steps","tool_calls","message"}
"""
from __future__ import annotations

import json
import sys
import threading
import time
import uuid
from pathlib import Path

from . import AI_VERSION, aiconfig, agent, sessions
from .tools import REGISTRY, ToolContext

APPROVAL_TIMEOUT = 600.0
UI_TIMEOUT = 20.0


class Bridge:
    def __init__(self, root=None):
        self.root = aiconfig.repo_root(root)
        self._out_lock = threading.Lock()
        self._lock = threading.Lock()
        self._session: dict | None = None
        self._context: dict = {}
        self._busy = False
        self._pending_approval: dict[str, tuple[threading.Event, dict]] = {}
        self._pending_ui: dict[str, tuple[threading.Event, dict]] = {}
        self._closed = False

    # ---- 输出 ----
    def send(self, obj: dict) -> None:
        line = json.dumps(obj, ensure_ascii=False, separators=(",", ":"))
        with self._out_lock:
            sys.stdout.write(line + "\n")
            sys.stdout.flush()

    def emit(self, kind: str, **kw) -> None:
        payload = {"type": "event", "kind": kind}
        payload.update(kw)
        self.send(payload)

    # ---- 配置 ----
    def current_mode(self, cfg: dict) -> str:
        import os
        if os.environ.get("PCDV_AI_MOCK_FILE"):
            return "mock"
        return "llm" if cfg.get("api_key") else "offline"

    def send_config(self) -> dict:
        cfg = aiconfig.load_config(self.root)
        pub = aiconfig.public_config(cfg)
        pub["mode"] = self.current_mode(cfg)
        self.send({"type": "config", "config": pub})
        return pub

    def send_sessions(self) -> None:
        self.send({"type": "sessions", "sessions": sessions.list_sessions(self.root)})

    def send_session(self) -> None:
        if self._session is None:
            self._session = sessions.create_session(self.root, model=aiconfig.load_config(self.root).get("model", ""))
        self.send({"type": "session_loaded", "session": self._session})

    # ---- 审批 / 界面请求（由工作线程调用，阻塞等待主循环投递结果） ----
    def approve(self, name: str, args: dict, impact: str) -> bool:
        req_id = "ap-" + uuid.uuid4().hex[:8]
        ev = threading.Event()
        holder: dict = {}
        with self._lock:
            self._pending_approval[req_id] = (ev, holder)
        self.emit("need_approval", request_id=req_id, tool=name, args=args, impact=impact)
        ev.wait(timeout=APPROVAL_TIMEOUT)
        with self._lock:
            self._pending_approval.pop(req_id, None)
        return bool(holder.get("allow", False))

    def ui_call(self, tool: str, args: dict) -> dict:
        req_id = "ui-" + uuid.uuid4().hex[:8]
        ev = threading.Event()
        holder: dict = {}
        with self._lock:
            self._pending_ui[req_id] = (ev, holder)
        self.send({"type": "ui_request", "request_id": req_id, "tool": tool, "args": args})
        ev.wait(timeout=UI_TIMEOUT)
        with self._lock:
            self._pending_ui.pop(req_id, None)
        if "result" not in holder:
            return {"ok": False, "error_code": "UI_TIMEOUT",
                    "error": f"桌面端未在 {int(UI_TIMEOUT)} 秒内响应界面请求：{tool}"}
        return holder["result"]

    # ---- 主循环 ----
    def handle(self, msg: dict) -> bool:
        typ = msg.get("type")
        if typ == "hello":
            if isinstance(msg.get("context"), dict):
                self._context = msg["context"]
            cfg = aiconfig.load_config(self.root)
            pub = aiconfig.public_config(cfg)
            self.send({"type": "ready", "version": AI_VERSION, "mode": self.current_mode(cfg),
                       "config": pub, "sessions": sessions.list_sessions(self.root),
                       "session": None, "tools": len(REGISTRY), "ui": True})
            return True
        if typ == "context":
            if isinstance(msg.get("context"), dict):
                self._context = msg["context"]
            return True
        if typ == "config_get":
            self.send_config()
            return True
        if typ == "config_set":
            aiconfig.save_config(self.root, base_url=msg.get("base_url"), model=msg.get("model"),
                                 api_key=msg.get("api_key"), vision=msg.get("vision"))
            self.send_config()
            return True
        if typ == "reset_key":
            aiconfig.reset_key(self.root)
            self.send_config()
            return True
        if typ == "test_connection":
            if any(k in msg for k in ("base_url", "model", "api_key", "vision")):
                aiconfig.save_config(self.root, base_url=msg.get("base_url"), model=msg.get("model"),
                                     api_key=msg.get("api_key"), vision=msg.get("vision"))
            self.send_config()
            res = aiconfig.test_connection(aiconfig.load_config(self.root))
            res["type"] = "config_test"
            self.send(res)
            return True
        if typ == "list_sessions":
            self.send_sessions()
            return True
        if typ == "new_session":
            if self._busy:
                self.emit("error", error_code="BUSY", message="对话进行中，稍后再新建会话")
                return True
            self._session = sessions.create_session(self.root, model=aiconfig.load_config(self.root).get("model", ""))
            self.send_session()
            self.send_sessions()
            return True
        if typ == "load_session":
            if self._busy:
                self.emit("error", error_code="BUSY", message="对话进行中，稍后再切换会话")
                return True
            s = sessions.load_session(self.root, msg.get("session_id", ""))
            if s is None:
                self.emit("error", error_code="SESSION_NOT_FOUND", message="会话不存在")
                return True
            self._session = s
            self.send({"type": "session_loaded", "session": s})
            return True
        if typ == "delete_session":
            if self._busy:
                self.emit("error", error_code="BUSY", message="对话进行中，稍后再删除会话")
                return True
            sid = msg.get("session_id", "")
            sessions.delete_session(self.root, sid)
            if self._session and self._session.get("session_id") == sid:
                self._session = None
            self.send_sessions()
            if self._session is None:
                self.send_session()
                self.send_sessions()
            return True
        if typ == "approval":
            with self._lock:
                ent = self._pending_approval.get(msg.get("request_id", ""))
                if ent:
                    ent[1]["allow"] = bool(msg.get("allow"))
                    ent[0].set()
            return True
        if typ == "ui_result":
            with self._lock:
                ent = self._pending_ui.get(msg.get("request_id", ""))
                if ent:
                    data = msg.get("data") if msg.get("ok", True) else {
                        "ok": False, "error_code": "UI_FAILED", "error": msg.get("error", "界面动作失败")}
                    ent[1]["result"] = data if isinstance(data, dict) else {"ok": True, "value": data}
                    ent[0].set()
            return True
        if typ == "chat":
            self.start_chat(msg)
            return True
        if typ == "shutdown":
            return False
        self.emit("error", error_code="BAD_REQUEST", message=f"未知桥消息类型：{typ}")
        return True

    def start_chat(self, msg: dict) -> None:
        cid = msg.get("id") or "u"
        text = str(msg.get("text") or "").strip()
        images = [str(p) for p in (msg.get("images") or []) if p]
        if not text and not images:
            self.send({"type": "turn_done", "id": cid, "ok": False, "error_code": "EMPTY_MESSAGE",
                       "message": "消息为空"})
            return
        with self._lock:
            if self._busy:
                busy = True
            else:
                busy = False
                self._busy = True
        if busy:
            self.emit("error", error_code="BUSY", message="已有对话在进行，请等待本轮完成")
            self.send({"type": "turn_done", "id": cid, "ok": False, "error_code": "BUSY", "message": "对话进行中"})
            return

        def worker():
            try:
                if self._session is None:
                    self._session = sessions.create_session(
                        self.root, model=aiconfig.load_config(self.root).get("model", ""))
                if isinstance(msg.get("context"), dict):
                    self._context = msg["context"]
                ctx = ToolContext(root=self.root, ui_call=self.ui_call, approve=self.approve,
                                  emit=self.emit, session_id=self._session.get("session_id", ""))
                res = agent.run_turn(self.root, self._session, text or "（见截图）", ctx, images=images)
                out = {"type": "turn_done", "id": cid, "ok": bool(res.get("ok")),
                       "mode": res.get("mode"), "session_id": self._session.get("session_id"),
                       "steps": res.get("steps"), "tool_calls": res.get("tool_calls"),
                       "message": res.get("message", "")}
                if not res.get("ok"):
                    out["error_code"] = res.get("error_code")
                # 先释放单飞行锁再发终态：桌面端收到 turn_done 后立刻发下一条不会撞 BUSY。
                with self._lock:
                    self._busy = False
                self.send(out)
                self.send({"type": "session_loaded", "session": self._session})
                self.send_sessions()
            except Exception as exc:  # 工作线程异常也必须回一个终态
                self.emit("error", error_code="INTERNAL", message=f"AI 内核异常：{exc}")
                self.send({"type": "turn_done", "id": cid, "ok": False, "error_code": "INTERNAL",
                           "message": str(exc)})
            finally:
                with self._lock:
                    self._busy = False

        threading.Thread(target=worker, name="ai-turn", daemon=True).start()

    def run(self) -> int:
        for raw in sys.stdin:
            raw = raw.strip()
            if not raw:
                continue
            try:
                msg = json.loads(raw)
            except ValueError:
                self.emit("error", error_code="BAD_JSON", message="桥收到的不是合法 JSON")
                continue
            if not isinstance(msg, dict):
                continue
            if not self.handle(msg):
                break
        return 0


def main(argv=None) -> int:
    import argparse
    ap = argparse.ArgumentParser(description="CloudSentry AI 桌面桥（stdin/stdout JSON lines）")
    ap.add_argument("--root", default="")
    args = ap.parse_args(argv)
    return Bridge(args.root or None).run()
