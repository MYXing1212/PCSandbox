# -*- coding: utf-8 -*-
"""runs.py — 运行记录 / 算法清单 / 报告的只读访问 + `explain_run` 确定性解释。

复用 tools/mcp/pcdv_mcp.py 的只读实现（同一份 canonicalDigest 口径、同一份 index/run 解析），
在其上补一层「解释」：把 run.json 变成模型与人都能直接读的结论：
  - 运行概况（算法 / 后端 / 来源 / 耗时 / 输入与哈希模式）
  - 判定（pass | fail | unknown + unknown_reason）
  - 关键指标（剔除 *_ms；按 manifest 口径优先展示）
  - 与同算法上一条运行的基线对比（digest 三态 + 参数差异 + 指标差异）
  - 一句话中文摘要 summary_zh（离线可用，不依赖大模型）
"""
from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

from .aiconfig import repo_root

_MCP = None


def mcp():
    """惰性加载 tools/mcp/pcdv_mcp.py（只用其纯函数与 State，不启动服务）。"""
    global _MCP
    if _MCP is not None:
        return _MCP
    path = Path(__file__).resolve().parents[1] / "mcp" / "pcdv_mcp.py"
    spec = importlib.util.spec_from_file_location("pcdv_mcp_shared", path)
    mod = importlib.util.module_from_spec(spec)
    sys.modules.setdefault("pcdv_mcp_shared", mod)
    spec.loader.exec_module(mod)
    _MCP = mod
    return mod


class ToolError(Exception):
    """与 MCP 同构的工具级错误：payload 直接回给模型/客户端。"""

    def __init__(self, payload: dict):
        super().__init__(payload.get("error", "tool error"))
        self.payload = payload


def state(root=None):
    m = mcp()
    r = repo_root(root)
    return m.State(r, read_only=True, caller="pcdv-ai", allow_roots=[r],
                   audit_path=r / "out" / "ai" / "audit.jsonl", telemetry_enabled=False)


def _wrap(fn, args: dict, root=None) -> dict:
    try:
        return fn(args, state(root))
    except ToolError:
        raise
    except Exception as exc:  # pcdv_mcp.ToolError
        payload = getattr(exc, "payload", None)
        if isinstance(payload, dict):
            raise ToolError(payload)
        raise ToolError({"ok": False, "error_code": "RUN_TOOL_FAILED", "error": str(exc)})


def list_algorithms(args: dict, root=None) -> dict:
    return _wrap(mcp().tool_list_algorithms, args, root)


def get_algorithm(args: dict, root=None) -> dict:
    return _wrap(mcp().tool_get_algorithm, args, root)


def list_runs(args: dict, root=None) -> dict:
    return _wrap(mcp().tool_list_runs, args, root)


def get_run(args: dict, root=None) -> dict:
    return _wrap(mcp().tool_get_run, args, root)


def compare_runs(args: dict, root=None) -> dict:
    return _wrap(mcp().tool_compare_runs, args, root)


def list_reports(args: dict | None = None, root=None) -> dict:
    return _wrap(mcp().tool_list_reports, args or {}, root)


def read_report(args: dict, root=None) -> dict:
    return _wrap(mcp().tool_read_report, args, root)


def build_reports(args: dict | None = None, root=None) -> dict:
    return _wrap(mcp().tool_build_reports, args or {}, root)


_VERDICT_WORD = {"pass": "合格", "fail": "不合格", "unknown": "未判定"}
_EQUIV_WORD = {"strict": "结果一致（严格）", "sampled": "结果一致（抽样）", "different": "不同"}


def _metric_items(run: dict) -> list[dict]:
    metrics = run.get("metrics") if isinstance(run.get("metrics"), dict) else {}
    out = []
    for item in metrics.get("metrics") or []:
        if not isinstance(item, dict):
            continue
        key = item.get("key")
        val = item.get("value")
        if isinstance(key, str) and isinstance(val, (int, float)) and not isinstance(val, bool):
            if key.endswith("_ms"):
                continue
            out.append({"key": key, "value": val, "unit": item.get("unit", ""),
                        "direction": "higher" if item.get("higher_is_better") else "lower",
                        "pass": item.get("pass")})
    return out


def _pick_key_metrics(items: list[dict], limit: int = 8) -> list[dict]:
    """优先展示判定/覆盖率/数量类指标：features、coverage、f1/precision/recall、rms、rmse 等。"""
    prio = ("features", "planes", "cylinders", "holes", "spheres", "coverage", "mean_confidence",
            "root_rms", "f1", "precision", "recall", "keep_ratio", "outlier_ratio",
            "inlier_rmse", "fitness", "faces", "step_bytes")
    rank = {k: i for i, k in enumerate(prio)}
    return sorted(items, key=lambda m: (rank.get(m["key"], 999), m["key"]))[:limit]


def _fmt(v) -> str:
    if isinstance(v, float):
        return f"{v:.4g}"
    if isinstance(v, int):
        return str(v)
    return str(v)


def explain_run(args: dict | None = None, root=None) -> dict:
    """把一条运行讲清楚：结论、指标、基线差异；省略 run_id 时取最新一条。"""
    args = args or {}
    run_id = args.get("run_id")
    r = repo_root(root)
    st = state(r)
    m = mcp()
    rows = m.read_index(st)
    if not run_id:
        if not rows:
            raise ToolError({"ok": False, "error_code": "NO_RUNS", "error": "尚无运行记录"})
        run_id = rows[-1].get("run_id")
    run = m.read_run_json(st, run_id)
    digest, strict, modes = m.run_digest(run)
    verdict = run.get("verdict") if isinstance(run.get("verdict"), dict) else {}
    vresult = verdict.get("result") or "unknown"
    unknown_reason = verdict.get("unknown_reason") or None
    metrics_all = _metric_items(run)
    key_metrics = _pick_key_metrics(metrics_all)
    params_exp = ((run.get("params") or {}).get("expanded") or {})
    inputs = [{"name": i.get("name"), "role": i.get("role"), "points": i.get("points"),
               "hash_mode": i.get("hash_mode"), "hash": (i.get("hash") or "")[:12]}
              for i in (run.get("inputs") or [])]

    # 基线：同算法、更早的一条
    baseline = None
    earlier = [rw for rw in rows if rw.get("algo_id") == run.get("algo_id") and rw.get("run_id") != run_id]
    if earlier:
        base_id = earlier[-1].get("run_id")
        try:
            base = m.read_run_json(st, base_id)
            bd, bs, _bm = m.run_digest(base)
            equiv = "different" if bd != digest else ("strict" if (strict and bs) else "sampled")
            bp = ((base.get("params") or {}).get("expanded") or {})
            pchanges = [{"key": k, "from": bp.get(k), "to": params_exp.get(k)}
                        for k in sorted(set(bp) | set(params_exp)) if bp.get(k) != params_exp.get(k)]
            bm_map = {x["key"]: x["value"] for x in _metric_items(base)}
            mchanges = []
            for x in key_metrics:
                old = bm_map.get(x["key"])
                if old is not None and old != x["value"]:
                    delta = x["value"] - old if isinstance(x["value"], (int, float)) and isinstance(old, (int, float)) else None
                    mchanges.append({"key": x["key"], "from": old, "to": x["value"],
                                     "delta": delta,
                                     "delta_pct": (round(delta / old * 100.0, 2) if delta is not None and old else None)})
            baseline = {"run_id": base_id, "equivalence": equiv, "equivalence_word": _EQUIV_WORD[equiv],
                        "param_changes": pchanges, "metric_changes": mchanges}
        except Exception:
            baseline = None

    # 一句话摘要（确定性模板，离线可用）
    bits = [f"运行 {run_id}（{run.get('algo_id', '?')}）"]
    bits.append(f"于 {run.get('created_at', '?')} 由 {run.get('source', '?')} 发起，"
                f"后端 {run.get('backend', '?')}，状态 {run.get('status', '?')}，耗时 {run.get('duration_ms', '?')} ms。")
    if inputs:
        i0 = inputs[0]
        bits.append(f"输入 {i0.get('name', '?')}（{i0.get('points', '?')} 点，哈希模式 {i0.get('hash_mode', '?')}）。")
    word = _VERDICT_WORD.get(vresult, vresult)
    if vresult == "unknown":
        bits.append(f"判定：{word}（原因 {unknown_reason or '未给出'}）。")
    else:
        bits.append(f"判定：{word}。")
    if key_metrics:
        bits.append("关键指标：" + "，".join(f"{x['key']}={_fmt(x['value'])}"
                                           + (f" {x['unit']}" if x.get("unit") else "") for x in key_metrics) + "。")
    if baseline:
        txt = f"与同算法上一条运行 {baseline['run_id']} 相比：{baseline['equivalence_word']}"
        if baseline["param_changes"]:
            txt += "；参数变化 " + "，".join(f"{c['key']} {_fmt(c['from'])}→{_fmt(c['to'])}"
                                             for c in baseline["param_changes"][:6])
        if baseline["metric_changes"]:
            txt += "；指标变化 " + "，".join(f"{c['key']} {_fmt(c['from'])}→{_fmt(c['to'])}"
                                             for c in baseline["metric_changes"][:6])
        bits.append(txt + "。")
    summary = "".join(bits)

    return {
        "ok": True,
        "run_id": run_id,
        "algo_id": run.get("algo_id"),
        "status": run.get("status"),
        "source": run.get("source"),
        "backend": run.get("backend"),
        "created_at": run.get("created_at"),
        "duration_ms": run.get("duration_ms"),
        "inputs": inputs,
        "params_expanded": params_exp,
        "verdict": {"result": vresult, "word": word, "unknown_reason": unknown_reason},
        "key_metrics": key_metrics,
        "all_metrics": [{"key": x["key"], "value": x["value"]} for x in metrics_all],
        "digest": {"digest": digest, "strict": strict, "hash_modes": modes},
        "baseline": baseline,
        "summary_zh": summary,
    }
