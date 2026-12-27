# -*- coding: utf-8 -*-
"""snapshots.py — 算法参数快照与版本历史（snapshot / list / diff / restore / undo）。

参考 MossFlow「可回溯的版本管理」：每次修改前留存历史版本，支持撤销、对比与回滚。
配置保存在 out/ai/snapshots/<algo_id>.json：
  snapshots[] 按时间追加（s-0001, s-0002 …），每条带参数与 sha256；
  active       当前生效的版本指针（restore / undo 只移动指针，不删除历史）。
"""
from __future__ import annotations

import datetime as _dt
import hashlib
import json
import os
from pathlib import Path

from .aiconfig import ai_dir
from .runs import ToolError
from .workspace import load_context

SCHEMA = "pcdv.ai.snapshots/1"


def _now() -> str:
    return _dt.datetime.now().strftime("%Y-%m-%dT%H:%M:%S")


def snap_dir(root=None) -> Path:
    d = ai_dir(root) / "snapshots"
    d.mkdir(parents=True, exist_ok=True)
    return d


def _file(root, algo_id: str) -> Path:
    safe = "".join(c if (c.isalnum() or c in "._-") else "_" for c in algo_id)
    return snap_dir(root) / (safe + ".json")


def _load(root, algo_id: str) -> dict:
    p = _file(root, algo_id)
    if p.exists():
        try:
            obj = json.loads(p.read_text(encoding="utf-8"))
            if isinstance(obj, dict) and isinstance(obj.get("snapshots"), list):
                return obj
        except (OSError, ValueError):
            pass
    return {"schema": SCHEMA, "algo_id": algo_id, "active": None, "snapshots": []}


def _save(root, doc: dict) -> None:
    p = _file(root, doc["algo_id"])
    tmp = p.with_suffix(".json.tmp")
    tmp.write_text(json.dumps(doc, ensure_ascii=False, indent=1), encoding="utf-8")
    os.replace(tmp, p)


def params_digest(params: dict) -> str:
    payload = json.dumps(params or {}, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
    return hashlib.sha256(payload.encode("utf-8")).hexdigest()


def _ctx_params(root, algo_id: str) -> dict | None:
    ctx = load_context(root) or {}
    algo = ctx.get("algorithm") or {}
    if algo.get("algo_id") == algo_id and isinstance(algo.get("params"), dict):
        return dict(algo["params"])
    return None


def snapshot_params(root, algo_id: str, params: dict | None = None, note: str = "",
                    source: str = "ai") -> dict:
    if not algo_id:
        raise ToolError({"ok": False, "error_code": "PARAM_MISSING", "error": "需要 algo_id"})
    if params is None:
        params = _ctx_params(root, algo_id)
    if params is None:
        raise ToolError({"ok": False, "error_code": "PARAMS_REQUIRED",
                         "error": f"未提供 params，且工作区当前算法不是 {algo_id}；请显式传入 params"})
    if not isinstance(params, dict):
        raise ToolError({"ok": False, "error_code": "PARAM_INVALID", "error": "params 必须是对象"})
    doc = _load(root, algo_id)
    seq = len(doc["snapshots"]) + 1
    sid = f"s-{seq:04d}"
    entry = {"snapshot_id": sid, "created_at": _now(), "note": note or "",
             "params": params, "sha256": params_digest(params), "source": source}
    doc["snapshots"].append(entry)
    doc["active"] = sid
    doc["updated_at"] = _now()
    _save(root, doc)
    return {"ok": True, "algo_id": algo_id, "snapshot_id": sid, "sha256": entry["sha256"],
            "count": len(doc["snapshots"]), "active": sid,
            "params": params, "note": entry["note"]}


def list_snapshots(root, algo_id: str | None = None) -> dict:
    out = {}
    if algo_id:
        doc = _load(root, algo_id)
        out[algo_id] = doc
    else:
        for p in sorted(snap_dir(root).glob("*.json")):
            try:
                doc = json.loads(p.read_text(encoding="utf-8"))
            except (OSError, ValueError):
                continue
            if isinstance(doc, dict) and doc.get("algo_id"):
                out[doc["algo_id"]] = doc
    algos = []
    for aid, doc in out.items():
        snaps = doc.get("snapshots") or []
        algos.append({
            "algo_id": aid,
            "active": doc.get("active"),
            "count": len(snaps),
            "snapshots": [{k: s.get(k) for k in ("snapshot_id", "created_at", "note", "sha256", "source")}
                          for s in snaps[-10:]],
        })
    return {"ok": True, "algo_count": len(algos), "algorithms": algos}


def _find(doc: dict, sid: str) -> dict | None:
    for s in doc.get("snapshots") or []:
        if s.get("snapshot_id") == sid:
            return s
    return None


def diff_snapshots(root, algo_id: str, a: str | None = None, b: str | None = None) -> dict:
    doc = _load(root, algo_id)
    snaps = doc.get("snapshots") or []
    if not snaps:
        raise ToolError({"ok": False, "error_code": "SNAPSHOT_NOT_FOUND",
                         "error": f"{algo_id} 尚无参数快照"})
    if b is None:
        b = doc.get("active") or snaps[-1]["snapshot_id"]
    sb = _find(doc, b)
    if not sb:
        raise ToolError({"ok": False, "error_code": "SNAPSHOT_NOT_FOUND", "error": f"未知快照：{b}"})
    if a is None:
        idx = next((i for i, s in enumerate(snaps) if s["snapshot_id"] == b), len(snaps) - 1)
        if idx == 0:
            return {"ok": True, "algo_id": algo_id, "a": None, "b": b, "identical": True,
                    "added": {}, "removed": {}, "changed": {}, "summary": f"{b} 是首个快照，无可对比的上一版"}
        a = snaps[idx - 1]["snapshot_id"]
    sa = _find(doc, a)
    if not sa:
        raise ToolError({"ok": False, "error_code": "SNAPSHOT_NOT_FOUND", "error": f"未知快照：{a}"})
    pa, pb = sa.get("params") or {}, sb.get("params") or {}
    added = {k: pb[k] for k in sorted(set(pb) - set(pa))}
    removed = {k: pa[k] for k in sorted(set(pa) - set(pb))}
    changed = {k: {"from": pa[k], "to": pb[k]} for k in sorted(set(pa) & set(pb)) if pa[k] != pb[k]}
    identical = not (added or removed or changed)
    parts = []
    if identical:
        summary = f"{a} 与 {b} 参数完全一致"
    else:
        for k, v in changed.items():
            parts.append(f"{k}: {v['from']}→{v['to']}")
        for k, v in added.items():
            parts.append(f"+{k}={v}")
        for k, v in removed.items():
            parts.append(f"-{k}={v}")
        summary = f"{a} → {b}：" + "，".join(parts)
    return {"ok": True, "algo_id": algo_id, "a": a, "b": b, "identical": identical,
            "added": added, "removed": removed, "changed": changed, "summary": summary}


def restore_snapshot(root, algo_id: str, snapshot_id: str | None = None) -> dict:
    doc = _load(root, algo_id)
    snaps = doc.get("snapshots") or []
    if not snaps:
        raise ToolError({"ok": False, "error_code": "SNAPSHOT_NOT_FOUND",
                         "error": f"{algo_id} 尚无参数快照"})
    sid = snapshot_id or doc.get("active") or snaps[-1]["snapshot_id"]
    s = _find(doc, sid)
    if not s:
        raise ToolError({"ok": False, "error_code": "SNAPSHOT_NOT_FOUND", "error": f"未知快照：{sid}"})
    previous = doc.get("active")
    if previous and previous != sid:
        doc.setdefault("past", []).append(previous)
    doc["active"] = sid
    doc["updated_at"] = _now()
    _save(root, doc)
    return {"ok": True, "algo_id": algo_id, "snapshot_id": sid, "previous_active": previous,
            "params": s.get("params") or {}, "sha256": s.get("sha256"),
            "note": s.get("note", ""), "count": len(snaps)}


def undo_snapshot(root, algo_id: str) -> dict:
    """撤销最近一次恢复/切换：优先回到 past 栈顶，否则回到 active 在列表中的上一版。"""
    doc = _load(root, algo_id)
    snaps = doc.get("snapshots") or []
    if not snaps:
        raise ToolError({"ok": False, "error_code": "SNAPSHOT_NOT_FOUND",
                         "error": f"{algo_id} 尚无参数快照"})
    active = doc.get("active") or snaps[-1]["snapshot_id"]
    past = doc.get("past") or []
    target_id = past.pop() if past else None
    if target_id is None:
        idx = next((i for i, s in enumerate(snaps) if s["snapshot_id"] == active), len(snaps) - 1)
        if idx <= 0:
            raise ToolError({"ok": False, "error_code": "NO_PREVIOUS_SNAPSHOT",
                             "error": f"{algo_id} 当前已是首个快照 {active}，无法继续撤销"})
        target_id = snaps[idx - 1]["snapshot_id"]
    target = _find(doc, target_id)
    if not target:
        raise ToolError({"ok": False, "error_code": "SNAPSHOT_NOT_FOUND", "error": f"未知快照：{target_id}"})
    doc["past"] = past
    doc["active"] = target["snapshot_id"]
    doc["updated_at"] = _now()
    _save(root, doc)
    return {"ok": True, "algo_id": algo_id, "snapshot_id": target["snapshot_id"],
            "undone_from": active, "params": target.get("params") or {},
            "sha256": target.get("sha256"), "note": target.get("note", "")}
