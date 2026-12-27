# -*- coding: utf-8 -*-
"""llm.py — OpenAI 兼容 Chat Completions 客户端（纯 urllib）。

能力（参考 MossFlow「接入的模型 / 会话管理 4.2.7」）：
  - tools / tool_calls 函数调用；vision（image_url data URL）；
  - 临时超时、断连、限流或 5xx 最多重试当次请求一次；已完成的工具调用不重放；
  - 测试用 mock：环境变量 PCDV_AI_MOCK_FILE 指向 JSON 数组，每次请求取一条；
    条目带 "__transient__": true 表示该次请求先失败一次再取下一个（验证重试）。
"""
from __future__ import annotations

import base64
import json
import os
import time
import urllib.error
import urllib.request

from . import AI_VERSION

TRANSIENT_STATUS = {408, 409, 429, 500, 502, 503, 504}
_RETRYABLE_NET = (TimeoutError, ConnectionError, OSError)


class LlmError(Exception):
    def __init__(self, code: str, message: str):
        super().__init__(message)
        self.code = code
        self.message = message


_MOCK_POS: dict[str, int] = {}


def _is_mock() -> bool:
    return bool(os.environ.get("PCDV_AI_MOCK_FILE"))


def chat(cfg: dict, messages: list[dict], tools: list[dict] | None = None,
         timeout: float = 90.0, temperature: float = 0.2, max_tokens: int = 1200) -> dict:
    """发一次 chat 请求，返回 assistant message（dict）。失败抛 LlmError。"""
    if _is_mock():
        return _chat_mock(messages, tools)
    if not cfg.get("api_key"):
        raise LlmError("NO_API_KEY", "未配置 API 密钥（环境变量 PCDV_AI_API_KEY 或界面设置）")
    payload = {
        "model": cfg.get("model"),
        "messages": messages,
        "temperature": temperature,
        "max_tokens": max_tokens,
        "stream": False,
    }
    if tools:
        payload["tools"] = tools
        payload["tool_choice"] = "auto"
    url = cfg["base_url"].rstrip("/") + "/chat/completions"
    body = json.dumps(payload, ensure_ascii=False).encode("utf-8")

    attempt = 0
    while True:
        req = urllib.request.Request(url, data=body, method="POST")
        req.add_header("Content-Type", "application/json")
        req.add_header("Authorization", "Bearer " + cfg["api_key"])
        req.add_header("User-Agent", "CloudSentry-AI/" + AI_VERSION)
        try:
            with urllib.request.urlopen(req, timeout=timeout) as resp:
                raw = resp.read().decode("utf-8", errors="replace")
            try:
                obj = json.loads(raw)
            except ValueError as exc:
                raise LlmError("BAD_JSON", f"响应不是合法 JSON：{exc}")
            choices = obj.get("choices") if isinstance(obj, dict) else None
            if not choices:
                raise LlmError("BAD_RESPONSE", "响应缺 choices")
            msg = choices[0].get("message") or {}
            if not isinstance(msg, dict):
                raise LlmError("BAD_RESPONSE", "choices[0].message 非法")
            msg.setdefault("role", "assistant")
            msg["__usage"] = obj.get("usage") or {}
            return msg
        except urllib.error.HTTPError as exc:
            detail = ""
            try:
                detail = exc.read().decode("utf-8", errors="replace")[:300]
            except Exception:
                pass
            if exc.code in TRANSIENT_STATUS and attempt == 0:
                attempt += 1
                time.sleep(0.4)
                continue
            code = "AUTH_FAILED" if exc.code in (401, 403) else f"HTTP_{exc.code}"
            raise LlmError(code, f"HTTP {exc.code}：{detail or exc.reason}")
        except urllib.error.URLError as exc:
            if attempt == 0:
                attempt += 1
                time.sleep(0.4)
                continue
            raise LlmError("CONNECT_FAILED", f"连接失败：{getattr(exc, 'reason', exc)}")
        except _RETRYABLE_NET as exc:
            if attempt == 0:
                attempt += 1
                time.sleep(0.4)
                continue
            raise LlmError("NETWORK_ERROR", f"网络错误：{exc}")


def _chat_mock(messages, tools):
    path = os.environ["PCDV_AI_MOCK_FILE"]
    entries = json.loads(open(path, encoding="utf-8").read())
    if not isinstance(entries, list):
        entries = [entries]
    idx = _MOCK_POS.get(path, 0)
    while idx < len(entries) and isinstance(entries[idx], dict) and entries[idx].get("__transient__"):
        idx += 1  # 测试用：表示这一次请求先失败一次（重试后成功）
    if idx >= len(entries):
        _MOCK_POS[path] = idx
        return {"role": "assistant", "content": "（mock 响应已耗尽）"}
    msg = entries[idx]
    idx += 1
    _MOCK_POS[path] = idx
    state = os.environ.get("PCDV_AI_MOCK_STATE")
    if state:
        try:
            open(state, "w", encoding="utf-8").write(json.dumps({"index": idx}))
        except OSError:
            pass
    if isinstance(msg, dict) and "__message__" in msg:
        msg = msg["__message__"]
    if not isinstance(msg, dict):
        msg = {"role": "assistant", "content": str(msg)}
    # mock 支持简写 tool_calls: [{"id","name","arguments":{...}}]
    tcs = msg.get("tool_calls")
    if tcs and any(isinstance(t, dict) and "function" not in t for t in tcs):
        fixed = []
        for t in tcs:
            if "function" in t:
                fixed.append(t)
            else:
                fixed.append({
                    "id": t.get("id") or f"call_{len(fixed)}",
                    "type": "function",
                    "function": {"name": t.get("name", ""),
                                 "arguments": json.dumps(t.get("arguments") or {}, ensure_ascii=False)},
                })
        msg = dict(msg)
        msg["tool_calls"] = fixed
    msg.setdefault("role", "assistant")
    return msg


def tools_payload(tool_defs: list[dict]) -> list[dict]:
    """把内部工具定义（name/description/parameters）转成 OpenAI tools 字段。"""
    return [{
        "type": "function",
        "function": {"name": t["name"], "description": t["description"],
                     "parameters": t.get("parameters") or {"type": "object", "properties": {}}},
    } for t in tool_defs]


def parse_tool_calls(message: dict) -> list[dict]:
    out = []
    for i, tc in enumerate(message.get("tool_calls") or []):
        fn = tc.get("function") or {}
        name = fn.get("name") or ""
        raw = fn.get("arguments")
        args = {}
        if isinstance(raw, dict):
            args = raw
        elif isinstance(raw, str) and raw.strip():
            try:
                args = json.loads(raw)
            except ValueError:
                args = {"__raw__": raw}
        if not isinstance(args, dict):
            args = {"__raw__": args}
        out.append({"id": tc.get("id") or f"call_{i}", "name": name, "arguments": args})
    return out


def encode_image_data_url(path: str, mime: str = "image/png") -> str:
    with open(path, "rb") as fh:
        b64 = base64.b64encode(fh.read()).decode("ascii")
    return f"data:{mime};base64,{b64}"


def build_user_content(text: str, image_paths: list[str] | None = None, vision: bool = False):
    """按能力构造 user content：支持视觉时附 image_url（data URL），否则只回文本并说明。"""
    paths = [p for p in (image_paths or []) if p]
    if not paths:
        return text
    if not vision:
        return text + "\n（注：当前模型配置未开启视觉，已忽略 " + str(len(paths)) + " 张截图附件）"
    parts = [{"type": "text", "text": text}]
    for p in paths[:2]:
        try:
            parts.append({"type": "image_url", "image_url": {"url": encode_image_data_url(p)}})
        except OSError:
            parts.append({"type": "text", "text": f"（截图读取失败：{p}）"})
    return parts
