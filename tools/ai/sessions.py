# -*- coding: utf-8 -*-
"""sessions.py — AI 会话存储：多会话、持久化、重启后仍在。

参考 MossFlow「会话管理」：新建 / 切换 / 删除对话；会话历史持久保存。
每个会话一份 JSON：out/ai/sessions/<session_id>.json
  - messages   OpenAI 兼容消息序列（含 tool_calls / tool 结果，用于继续对话）
  - transcript 界面显示用的精简记录（user / assistant / tool / error）
"""
from __future__ import annotations

import datetime as _dt
import json
import os
import secrets
from pathlib import Path

from .aiconfig import ai_dir, repo_root

SCHEMA = "pcdv.ai.session/1"
MAX_MESSAGES = 200
MAX_TITLE = 28


def _now() -> str:
    return _dt.datetime.now().strftime("%Y-%m-%dT%H:%M:%S")


def sessions_dir(root=None) -> Path:
    d = ai_dir(root) / "sessions"
    d.mkdir(parents=True, exist_ok=True)
    return d


def _path(root, sid: str) -> Path:
    return sessions_dir(root) / (sid + ".json")


def new_session_id() -> str:
    now = _dt.datetime.now(_dt.timezone.utc)
    return "ai-" + now.strftime("%Y%m%dT%H%M%SZ") + "-" + secrets.token_hex(2)


def _title_of(text: str) -> str:
    t = " ".join((text or "").split())
    return (t[:MAX_TITLE] + "…") if len(t) > MAX_TITLE else (t or "新会话")


def create_session(root=None, title: str | None = None, model: str = "") -> dict:
    sid = new_session_id()
    now = _now()
    s = {
        "schema": SCHEMA,
        "session_id": sid,
        "title": title or "新会话",
        "created_at": now,
        "updated_at": now,
        "model": model,
        "messages": [],
        "transcript": [],
    }
    save_session(s, root)
    return s


def save_session(session: dict, root=None) -> None:
    sid = session.get("session_id")
    if not sid:
        raise ValueError("session 缺 session_id")
    session["updated_at"] = _now()
    if len(session.get("messages") or []) > MAX_MESSAGES:
        session["messages"] = session["messages"][-MAX_MESSAGES:]
    p = _path(root, sid)
    tmp = p.with_suffix(".json.tmp")
    tmp.write_text(json.dumps(session, ensure_ascii=False, indent=1), encoding="utf-8")
    os.replace(tmp, p)


def load_session(root, sid: str) -> dict | None:
    if not sid or "/" in sid or "\\" in sid or ".." in sid:
        return None
    p = _path(root, sid)
    if not p.exists():
        return None
    try:
        obj = json.loads(p.read_text(encoding="utf-8"))
        if isinstance(obj, dict) and obj.get("session_id"):
            obj.setdefault("messages", [])
            obj.setdefault("transcript", [])
            return obj
    except (OSError, ValueError):
        return None
    return None


def list_sessions(root=None) -> list[dict]:
    out = []
    for p in sorted(sessions_dir(root).glob("ai-*.json")):
        try:
            obj = json.loads(p.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            continue
        if not isinstance(obj, dict):
            continue
        users = [t for t in obj.get("transcript") or [] if t.get("role") == "user"]
        out.append({
            "session_id": obj.get("session_id", p.stem),
            "title": obj.get("title", "新会话"),
            "created_at": obj.get("created_at", ""),
            "updated_at": obj.get("updated_at", ""),
            "turns": len(users),
            "messages": len(obj.get("messages") or []),
            "model": obj.get("model", ""),
        })
    out.sort(key=lambda s: s.get("updated_at", ""), reverse=True)
    return out


def delete_session(root, sid: str) -> bool:
    p = _path(root, sid)
    if p.exists():
        try:
            p.unlink()
            return True
        except OSError:
            return False
    return False


def append_message(session: dict, message: dict) -> None:
    session.setdefault("messages", []).append(message)
    if message.get("role") == "user" and not session.get("title"):
        session["title"] = _title_of(str(message.get("content", "")))


def append_transcript(session: dict, role: str, text: str, **extra) -> None:
    item = {"role": role, "text": text, "ts": _now()}
    item.update({k: v for k, v in extra.items() if v is not None})
    session.setdefault("transcript", []).append(item)
    if role == "user":
        session["title"] = _title_of(text)
