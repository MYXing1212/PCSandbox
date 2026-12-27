# -*- coding: utf-8 -*-
"""aiconfig.py — AI 模型接入配置：env 优先、界面掩码、重置与删除、连接验证。

参考 MossFlow「接入的模型 / 会话管理」：
  - 兼容 OpenAI 兼容接口，可接 DeepSeek 等主流服务；
  - 密钥来源：环境变量优先，其次界面保存（out/ai/config.json）；状态显示来源与掩码；
  - 界面只显示掩码（如 sk-7****fb9d），不把完整密钥回传 UI / 写入日志。
"""
from __future__ import annotations

import json
import os
import time
import urllib.error
import urllib.request
from pathlib import Path

from . import AI_VERSION

DEFAULT_BASE_URL = "https://api.deepseek.com/v1"
DEFAULT_MODEL = "deepseek-flash"

ENV_KEY = "PCDV_AI_API_KEY"
ENV_BASE = "PCDV_AI_BASE_URL"
ENV_MODEL = "PCDV_AI_MODEL"
ENV_VISION = "PCDV_AI_VISION"

PACKAGE_DIR = Path(__file__).resolve().parent


def repo_root(root=None) -> Path:
    """仓库根：显式参数 > 环境变量 PCDV_ROOT > 包位置上两级。"""
    if root:
        return Path(root).resolve()
    env = os.environ.get("PCDV_ROOT")
    if env:
        return Path(env).resolve()
    return PACKAGE_DIR.parent.parent


def ai_dir(root=None) -> Path:
    d = repo_root(root) / "out" / "ai"
    d.mkdir(parents=True, exist_ok=True)
    return d


def config_path(root=None) -> Path:
    return ai_dir(root) / "config.json"


def mask_key(key: str) -> str:
    """只露首 3 与末 4 位（与 MossFlow 的 sk-7****fb9d 同口径）；过短整段掩码。"""
    key = (key or "").strip()
    if not key:
        return "未配置"
    if len(key) < 12:
        return "****"
    return f"{key[:3]}****{key[-4:]}"


def _read_file(root=None) -> dict:
    p = config_path(root)
    if not p.exists():
        return {}
    try:
        obj = json.loads(p.read_text(encoding="utf-8"))
        return obj if isinstance(obj, dict) else {}
    except (OSError, ValueError):
        return {}


def _write_file(data: dict, root=None) -> None:
    p = config_path(root)
    tmp = p.with_suffix(".json.tmp")
    tmp.write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding="utf-8")
    os.replace(tmp, p)
    try:
        os.chmod(p, 0o600)
    except OSError:
        pass


def load_config(root=None) -> dict:
    """合并后的运行时配置（含原始密钥，只在内核使用，不外发）。"""
    saved = _read_file(root)
    env_key = (os.environ.get(ENV_KEY) or "").strip()
    env_base = (os.environ.get(ENV_BASE) or "").strip()
    env_model = (os.environ.get(ENV_MODEL) or "").strip()
    env_vision = (os.environ.get(ENV_VISION) or "").strip()
    file_key = str(saved.get("api_key") or "").strip()
    api_key = env_key or file_key
    base_url = env_base or str(saved.get("base_url") or "").strip() or DEFAULT_BASE_URL
    model = env_model or str(saved.get("model") or "").strip() or DEFAULT_MODEL
    if env_vision in ("1", "true", "yes", "on"):
        vision = True
    elif env_vision in ("0", "false", "no", "off"):
        vision = False
    else:
        vision = bool(saved.get("vision", False))
    return {
        "base_url": base_url,
        "model": model,
        "api_key": api_key,
        "vision": vision,
        "key_source": "env" if env_key else ("file" if file_key else "none"),
        "base_url_source": "env" if env_base else ("file" if saved.get("base_url") else "default"),
        "model_source": "env" if env_model else ("file" if saved.get("model") else "default"),
        "config_file": str(config_path(root)),
    }


def public_config(cfg: dict) -> dict:
    """可安全回传界面/日志的配置视图：密钥只给掩码与来源。"""
    return {
        "base_url": cfg.get("base_url", DEFAULT_BASE_URL),
        "model": cfg.get("model", DEFAULT_MODEL),
        "vision": bool(cfg.get("vision")),
        "key_masked": mask_key(cfg.get("api_key", "")),
        "key_source": cfg.get("key_source", "none"),
        "has_key": bool(cfg.get("api_key")),
        "base_url_source": cfg.get("base_url_source", "default"),
        "model_source": cfg.get("model_source", "default"),
        "config_file": cfg.get("config_file", ""),
        "version": AI_VERSION,
    }


def save_config(root=None, base_url=None, model=None, api_key=None, vision=None) -> dict:
    """保存界面配置。api_key=None 表示不改密钥；api_key=\"\" 表示清除密钥。"""
    saved = _read_file(root)
    if base_url is not None:
        saved["base_url"] = str(base_url).strip()
    if model is not None:
        saved["model"] = str(model).strip()
    if api_key is not None:
        key = str(api_key).strip()
        if key:
            saved["api_key"] = key
        else:
            saved.pop("api_key", None)
    if vision is not None:
        saved["vision"] = bool(vision)
    _write_file(saved, root)
    return public_config(load_config(root))


def reset_key(root=None) -> dict:
    """重置/删除已保存的密钥：回到未配置（env 仍存在时继续生效）。"""
    saved = _read_file(root)
    saved.pop("api_key", None)
    _write_file(saved, root)
    return public_config(load_config(root))


def _post_chat(cfg: dict, payload: dict, timeout: float = 20.0) -> dict:
    url = cfg["base_url"].rstrip("/") + "/chat/completions"
    body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
    req = urllib.request.Request(url, data=body, method="POST")
    req.add_header("Content-Type", "application/json")
    req.add_header("Authorization", "Bearer " + cfg["api_key"])
    req.add_header("User-Agent", "CloudSentry-AI/" + AI_VERSION)
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        raw = resp.read().decode("utf-8", errors="replace")
    return json.loads(raw)


def test_connection(cfg: dict, timeout: float = 20.0) -> dict:
    """真实发送一条最短请求验证配置（不只是查模型列表）。失败只回错误码/摘要，不回密钥。"""
    if not cfg.get("api_key"):
        return {"ok": False, "error_code": "NO_API_KEY",
                "error": "尚未配置密钥：设置环境变量 PCDV_AI_API_KEY 或在「AI 配置」里填写"}
    t0 = time.time()
    payload = {
        "model": cfg.get("model"),
        "messages": [{"role": "user", "content": "ping"}],
        "max_tokens": 8,
        "stream": False,
    }
    try:
        obj = _post_chat(cfg, payload, timeout=timeout)
        latency = int((time.time() - t0) * 1000)
        if isinstance(obj, dict) and obj.get("choices"):
            return {"ok": True, "model": cfg.get("model"), "latency_ms": latency}
        return {"ok": False, "error_code": "BAD_RESPONSE", "latency_ms": latency,
                "error": "服务返回了无法识别的响应（缺 choices）"}
    except urllib.error.HTTPError as exc:
        detail = ""
        try:
            detail = exc.read().decode("utf-8", errors="replace")[:200]
        except Exception:
            pass
        code = "AUTH_FAILED" if exc.code in (401, 403) else f"HTTP_{exc.code}"
        return {"ok": False, "error_code": code,
                "error": f"HTTP {exc.code}：{detail or exc.reason}"}
    except urllib.error.URLError as exc:
        return {"ok": False, "error_code": "CONNECT_FAILED",
                "error": f"连接失败：{getattr(exc, 'reason', exc)}（检查代理与 Base URL）"}
    except (TimeoutError, OSError) as exc:
        return {"ok": False, "error_code": "TIMEOUT", "error": f"请求失败：{exc}"}
    except ValueError as exc:
        return {"ok": False, "error_code": "BAD_JSON", "error": f"响应不是合法 JSON：{exc}"}
