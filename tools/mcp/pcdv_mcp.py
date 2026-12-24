#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""pcdv_mcp.py — CloudSentry MCP data server（纯标准库，stdio JSON-RPC 2.0）。

设计依据（docs/PRD-v1.3-runs-mcp-agent.md §8F 与 docs/research/desktop-ai-tooling-benchmark.md）：
  - 借鉴 Rerun 的 catalog MCP 与 FiftyOne MCP 的工具治理：工具少而稳（10 个）、每个工具带风险等级
    （read / write）、支持 `--read-only` 默认拒绝写工具、每次调用重新校验权限与路径白名单、全部写操作记审计。
  - 长任务委托语义：submit_run 立即返回 job_id（不阻塞等推理完成），随后 job(action=poll|cancel)；
    同一时刻只允许一个推理任务，冲突立即返回 JSON-RPC 错误 -32011 BUSY（不排队、不新建 run 目录）。
  - 工具清单不硬编码 18 个算法工具：list_algorithms / get_algorithm 从 models/algorithms.manifest.json
    + pcdv_cli param-schema 动态生成，并支持 query 关键词过滤。

工具（10 个，tools/list 可见）：
  1. list_algorithms   read   列算法（manifest 摘要，支持 query/family/risk 过滤）
  2. get_algorithm     read   取单个算法：manifest 条目 + 参数 schema（param-schema）
  3. list_runs         read   列运行记录（out/runs/index.jsonl，可按算法/状态/结论/来源过滤）
  4. get_run           read   取单条 run.json + canonicalDigest（三态判定依据）+ 产物存在性
  5. compare_runs      read   两条 run 的 digest 三态（strict/sampled/different）+ 参数量/输入/指标差异
  6. list_reports      read   列 reports/*.html 与评测/探针摘要
  7. read_report       read   读报告正文（去标签纯文本，可 query 检索片段，可 max_chars 截断）
  8. submit_run        write  异步提交推理（source=mcp，支持 full_hash），立即返回 job_id
  9. job               write  action=poll 查状态/结果；action=cancel 终止运行中的作业
  10. build_reports    write  重算评测并重建 HTML 报告（eval_metrics.py + build_reports.py）

兼容别名（不在 tools/list 中，避免超过 10 个工具上限）：run_algorithm → submit_run。

JSON-RPC 错误码：
  -32700 Parse error / -32600 Invalid Request / -32601 Method not found / -32602 Invalid params
  -32011 BUSY（单飞行锁：已有任务在跑）
  -32012 READ_ONLY_DENIED（--read-only 下调用写工具）
  -32013 PATH_DENIED（输入路径不在 --allow-root 白名单内）

审计：`out/audit/mcp-audit.jsonl`（追加写；只记 entity 名/hash/文件名，不记点云内容与绝对路径）。
埋点：`out/telemetry/events.jsonl` 追加 `mcp_tool_called` / `mcp_tool_denied`（字段对齐 common/Telemetry）。

用法：
  python tools/mcp/pcdv_mcp.py [--root <仓库根>] [--read-only] [--caller <名字>]
                               [--allow-root <目录>]... [--audit <jsonl>] [--qt-bin <Qt bin>]
  环境变量：PCDV_MCP_CALLER（审计归属，仅记录不做鉴权）、PCDV_USER_ID（埋点 user_id）、
            PCDV_QT_BIN（Qt bin 目录，缺省时从 scripts/build.sh 的 QT= 自动探测）、
            PCDV_MCP_PATH_PREPEND（追加到子进程 PATH 前缀）。
"""
from __future__ import annotations

import argparse
import datetime as _dt
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

SERVER_NAME = "pcdv-data"
SERVER_TITLE = "CloudSentry 数据服务"
SERVER_VERSION = "1.3.0"
DEFAULT_PROTOCOL = "2025-06-18"

RUN_ID_RE = re.compile(r"^r-\d{8}-\d{6}-[0-9a-f]{4}$")
JOB_ID_RE = re.compile(r"^j-\d{8}-\d{6}-[0-9a-f]{4}$")
PAGE_RE = re.compile(r"^[a-z0-9][a-z0-9._-]*\.html$")

_STRIP_KEYS = {"timestamp", "device", "device_text", "run_id", "session_id"}
_VERDICT_WORD = {"pass": "合格", "fail": "不合格", "unknown": "已出结果"}
_EQUIV_WORD = {"strict": "结果一致（严格）", "sampled": "结果一致（抽样）", "different": "不同"}


# ---------------------------------------------------------------------------
# 基础工具
# ---------------------------------------------------------------------------
def iso_now() -> str:
    now = _dt.datetime.now(_dt.timezone.utc)
    return now.strftime("%Y-%m-%dT%H:%M:%S.") + f"{now.microsecond // 1000:03d}Z"


def utc_session_tag() -> str:
    return time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())


def iso_from_mtime(p: Path) -> str:
    ts = _dt.datetime.fromtimestamp(p.stat().st_mtime, _dt.timezone.utc)
    return ts.strftime("%Y-%m-%dT%H:%M:%SZ")


def append_jsonl(path: Path, obj: dict) -> None:
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        with open(path, "a", encoding="utf-8") as f:
            f.write(json.dumps(obj, ensure_ascii=False, separators=(",", ":")) + "\n")
            f.flush()
    except OSError:
        pass


def write_json_atomic(path: Path, obj: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(json.dumps(obj, ensure_ascii=False, indent=1), encoding="utf-8")
    os.replace(tmp, path)


def read_json(path: Path):
    return json.loads(path.read_text(encoding="utf-8"))


class RpcError(Exception):
    """JSON-RPC 层错误（协议/策略拒绝）。"""

    def __init__(self, code: int, message: str, data=None, reason: str = ""):
        super().__init__(message)
        self.code = code
        self.message = message
        self.data = data
        self.reason = reason

    def to_dict(self) -> dict:
        err = {"code": self.code, "message": self.message}
        if self.data is not None:
            err["data"] = self.data
        return err


class ToolError(Exception):
    """工具级业务错误（isError=true，内容为结构化 JSON）。"""

    def __init__(self, payload: dict):
        super().__init__(payload.get("error", "tool error"))
        self.payload = payload


# ---------------------------------------------------------------------------
# 根目录 / CLI / Qt 运行环境
# ---------------------------------------------------------------------------
def discover_qt_bin(root: Path) -> str:
    cands = []
    env_qt = os.environ.get("PCDV_QT_BIN", "").strip()
    if env_qt:
        cands.append(env_qt)
    build_sh = root / "scripts" / "build.sh"
    if build_sh.exists():
        try:
            for line in build_sh.read_text(encoding="utf-8", errors="ignore").splitlines():
                m = re.match(r'\s*QT="([^"]+)"', line)
                if m:
                    cands.append(os.path.join(m.group(1).replace("/", os.sep), "bin"))
                    break
        except OSError:
            pass
    for c in cands:
        if os.path.isdir(c):
            return c
    return ""


def cli_env(root: Path) -> dict:
    env = os.environ.copy()
    pre_dir = env.get("PCDV_MCP_PATH_PREPEND", "").strip()
    if pre_dir:
        env["PATH"] = pre_dir + os.pathsep + env.get("PATH", "")
    qt = discover_qt_bin(root)
    if qt:
        env["PATH"] = qt + os.pathsep + env.get("PATH", "")
    return env


class State:
    def __init__(self, root: Path, read_only: bool, caller: str, allow_roots, audit_path: Path,
                 telemetry_enabled: bool = True):
        self.root = root.resolve()
        self.read_only = read_only
        self.caller = caller or "unknown"
        self.user_id = os.environ.get("PCDV_USER_ID") or "local"
        self.session_id = os.environ.get("PCDV_MCP_SESSION") or ("mcp-" + utc_session_tag())
        self.allow_roots = [Path(p).resolve() for p in allow_roots] if allow_roots else [self.root]
        self.audit_path = audit_path
        self.telemetry_path = self.root / "out" / "telemetry" / "events.jsonl"
        self.telemetry_enabled = telemetry_enabled
        self.reports_dir = self.root / "reports"
        self.runs_dir = self.root / "out" / "runs"
        self.jobs_dir = self.root / "out" / "mcp_jobs"
        self.manifest_path = self.root / "models" / "algorithms.manifest.json"
        exe = "pcdv_cli.exe" if os.name == "nt" else "pcdv_cli"
        self.cli = self.root / "out" / "bin" / exe

    # ---- 审计 / 埋点 ----
    def audit(self, **entry) -> None:
        line = {
            "ts": iso_now(),
            "caller": self.caller,
            "session_id": self.session_id,
            "read_only": self.read_only,
        }
        line.update(entry)
        append_jsonl(self.audit_path, line)

    def telemetry(self, event: str, **props) -> None:
        if not self.telemetry_enabled:
            return
        line = {
            "ts": iso_now(),
            "event": event,
            "version": SERVER_VERSION,
            "user_id": self.user_id,
            "session_id": self.session_id,
        }
        line.update(props)
        append_jsonl(self.telemetry_path, line)

    # ---- manifest ----
    def manifest(self) -> dict:
        if not self.manifest_path.exists():
            raise ToolError({"ok": False, "error_code": "MANIFEST_MISSING",
                             "error": "未找到 models/algorithms.manifest.json"})
        try:
            return read_json(self.manifest_path)
        except (OSError, ValueError) as exc:
            raise ToolError({"ok": False, "error_code": "MANIFEST_INVALID",
                             "error": f"manifest 解析失败：{exc}"})

    def algorithm(self, algo_id: str) -> dict:
        man = self.manifest()
        for a in man.get("algorithms", []):
            if a.get("id") == algo_id:
                return a
        raise ToolError({"ok": False, "error_code": "ALGO_NOT_FOUND",
                         "error": f"未知算法：{algo_id}（可用 list_algorithms 查询 18 个算法）",
                         "available": [x.get("id") for x in man.get("algorithms", [])]})

    # ---- 路径白名单 ----
    def resolve_read_path(self, value: str, arg_name: str) -> Path:
        if not isinstance(value, str) or not value.strip():
            raise ToolError({"ok": False, "error_code": "PATH_INVALID",
                             "error": f"{arg_name} 必须是非空路径字符串"})
        raw = Path(value)
        target = raw if raw.is_absolute() else (self.root / raw)
        try:
            resolved = target.resolve()
        except OSError:
            resolved = target
        if not self._allowed(resolved):
            raise RpcError(-32013, f"PATH_DENIED：{arg_name} 不在允许目录（--allow-root）内",
                           {"reason": "path_denied", "arg": arg_name, "value": os.path.basename(value)},
                           reason="path_denied")
        return resolved

    def resolve_write_path(self, value: str, arg_name: str) -> Path:
        resolved = self.resolve_read_path(value, arg_name)
        # 写路径必须在 root 下的 out/ 或 reports/ 内，防止任意写
        rel_ok = False
        for sub in ("out", "reports"):
            base = (self.root / sub).resolve()
            try:
                resolved.relative_to(base)
                rel_ok = True
                break
            except ValueError:
                continue
        if not rel_ok:
            raise RpcError(-32013, f"PATH_DENIED：{arg_name} 只能写到 out/ 或 reports/ 下",
                           {"reason": "path_denied", "arg": arg_name, "value": os.path.basename(value)},
                           reason="path_denied")
        return resolved

    def _allowed(self, resolved: Path) -> bool:
        for base in self.allow_roots:
            try:
                resolved.relative_to(base)
                return True
            except ValueError:
                continue
        return False

    def rel(self, resolved: Path) -> str:
        try:
            return resolved.relative_to(self.root).as_posix()
        except ValueError:
            return resolved.name

    def cli_path(self, resolved: Path) -> str:
        """给 pcdv_cli 的路径参数：仓内用相对路径，仓外（--allow-root）用绝对路径。"""
        try:
            return resolved.relative_to(self.root).as_posix()
        except ValueError:
            return str(resolved)

    # ---- CLI ----
    def run_cli(self, args, timeout: int = 120):
        if not self.cli.exists():
            raise ToolError({"ok": False, "error_code": "CLI_MISSING",
                             "error": "未找到 out/bin/pcdv_cli.exe，请先执行 sh scripts/build.sh"})
        try:
            proc = subprocess.run([str(self.cli)] + list(args), cwd=str(self.root),
                                  env=cli_env(self.root), capture_output=True, timeout=timeout)
        except subprocess.TimeoutExpired:
            raise ToolError({"ok": False, "error_code": "CLI_TIMEOUT",
                             "error": f"pcdv_cli 执行超时（{timeout}s）"})
        except OSError as exc:
            raise ToolError({"ok": False, "error_code": "CLI_SPAWN_FAILED",
                             "error": f"无法启动 pcdv_cli：{exc}"})
        out = proc.stdout.decode("utf-8", errors="replace")
        err = proc.stderr.decode("utf-8", errors="replace")
        return proc.returncode, out, err

    def cli_json(self, args, timeout: int = 120):
        code, out, err = self.run_cli(args, timeout=timeout)
        text = out.strip()
        if not text:
            raise ToolError({"ok": False, "error_code": "CLI_NO_OUTPUT",
                             "error": f"pcdv_cli 无 JSON 输出（exit={code}）：{err.strip()[:300]}"})
        try:
            obj = json.loads(text)
        except ValueError:
            # 多行 JSON（如 param-schema 美化输出）整体解析失败时，退回逐行找最后一个完整 JSON 行
            obj = None
            for line in reversed(text.splitlines()):
                line = line.strip()
                if line.startswith("{"):
                    try:
                        obj = json.loads(line)
                        break
                    except ValueError:
                        continue
            if obj is None:
                raise ToolError({"ok": False, "error_code": "CLI_BAD_OUTPUT",
                                 "error": f"pcdv_cli 输出不是合法 JSON（exit={code}）：{text[:200]}"})
        return code, obj, err


# ---------------------------------------------------------------------------
# run 读取与 canonicalDigest（与 pipeline/RunStore.cpp 同口径）
# ---------------------------------------------------------------------------
def _is_stripped_key(k) -> bool:
    return isinstance(k, str) and (k.endswith("_ms") or k in _STRIP_KEYS)


def _strip_volatile(v):
    if isinstance(v, dict):
        return {k: _strip_volatile(x) for k, x in v.items() if not _is_stripped_key(k)}
    if isinstance(v, list):
        out = []
        for el in v:
            if isinstance(el, dict):
                mk = el.get("key")
                if isinstance(mk, str) and _is_stripped_key(mk):
                    continue
                out.append(_strip_volatile(el))
            else:
                out.append(_strip_volatile(el))
        return out
    return v


def _qnormalize(v):
    """贴近 QJsonDocument 的数字序列化：整数值的 float 写作整数。"""
    if isinstance(v, dict):
        return {k: _qnormalize(x) for k, x in v.items()}
    if isinstance(v, list):
        return [_qnormalize(x) for x in v]
    if isinstance(v, bool):
        return v
    if isinstance(v, float) and v.is_integer():
        return int(v)
    return v


def _qt_number(v) -> str:
    """Qt6 QJsonDocument 数字序列化：最短十进制表示；定/科学计数取较短者（相等用定式）。"""
    from decimal import Decimal
    if v != v or v in (float("inf"), float("-inf")):
        return "null"
    if v == 0:
        return "0"
    neg = v < 0
    d = Decimal(repr(abs(v)))
    _, digits, exp = d.as_tuple()
    digits = list(digits)
    while len(digits) > 1 and digits[-1] == 0:
        digits.pop()
        exp += 1
    ds = "".join(str(x) for x in digits)
    nd = len(ds)
    if exp >= 0:
        fixed = ds + "0" * exp
    else:
        k = -exp
        if nd > k:
            fixed = ds[: nd - k] + "." + ds[nd - k:]
        else:
            fixed = "0." + "0" * (k - nd) + ds
    e = exp + nd - 1
    mant = ds[0] if nd == 1 else ds[0] + "." + ds[1:]
    sci = mant + "e" + ("+" if e >= 0 else "-") + str(abs(e)).zfill(2)
    out = fixed if len(fixed) <= len(sci) else sci
    return ("-" if neg else "") + out


def _qt_dumps(v) -> str:
    """与 QJsonDocument::toJson(Compact) 逐字节一致的 JSON 序列化（键按 Unicode 排序）。"""
    if v is None:
        return "null"
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, int):
        return str(v)
    if isinstance(v, float):
        return _qt_number(v)
    if isinstance(v, str):
        return json.dumps(v, ensure_ascii=False)
    if isinstance(v, list):
        return "[" + ",".join(_qt_dumps(x) for x in v) + "]"
    if isinstance(v, dict):
        return "{" + ",".join(
            json.dumps(str(k), ensure_ascii=False) + ":" + _qt_dumps(v[k])
            for k in sorted(v.keys())) + "}"
    return json.dumps(v, ensure_ascii=False)


def run_digest(run: dict):
    """返回 (digest, strict, hash_modes)；与 RunStore::canonicalDigest 逐字节一致（selftest 交叉核对）。"""
    inputs = run.get("inputs") or []
    strict = bool(inputs) and all(i.get("hash_mode") == "full" for i in inputs)
    metrics = run.get("metrics") if isinstance(run.get("metrics"), dict) else {}
    obj = {
        "algo_id": run.get("algo_id", ""),
        "backend": run.get("backend", ""),
        "params_expanded": (run.get("params") or {}).get("expanded") or {},
        "inputs": [i.get("hash", "") for i in inputs],
        "metrics": _strip_volatile(metrics),
    }
    payload = _qt_dumps(_qnormalize(obj)).encode("utf-8")
    return hashlib.sha256(payload).hexdigest(), strict, [i.get("hash_mode", "") for i in inputs]


def read_run_json(state: State, run_id: str) -> dict:
    if not isinstance(run_id, str) or not RUN_ID_RE.match(run_id):
        raise ToolError({"ok": False, "error_code": "RUN_ID_INVALID",
                         "error": f"run_id 格式非法：{run_id!r}（应形如 r-YYYYMMDD-HHMMSS-xxxx）"})
    path = state.runs_dir / run_id / "run.json"
    if not path.exists():
        raise ToolError({"ok": False, "error_code": "RUN_NOT_FOUND",
                         "error": f"未找到运行记录：{run_id}", "run_id": run_id})
    try:
        return read_json(path)
    except (OSError, ValueError) as exc:
        raise ToolError({"ok": False, "error_code": "RUN_JSON_INVALID",
                         "error": f"run.json 解析失败：{exc}", "run_id": run_id})


def flatten_numeric_metrics(metrics) -> dict:
    """把 run.json 的 metrics.metrics[] 摊平成 {key: number}（剔除 *_ms）。"""
    out = {}
    if not isinstance(metrics, dict):
        return out
    for item in metrics.get("metrics") or []:
        if not isinstance(item, dict):
            continue
        key = item.get("key")
        val = item.get("value")
        if isinstance(key, str) and isinstance(val, (int, float)) and not isinstance(val, bool):
            if _is_stripped_key(key):
                continue
            out[key] = val
    return out


def read_index(state: State):
    idx = state.runs_dir / "index.jsonl"
    rows = []
    if not idx.exists():
        return rows
    for line in idx.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            obj = json.loads(line)
        except ValueError:
            continue
        if isinstance(obj, dict) and obj.get("run_id"):
            rows.append(obj)
    return rows


# ---------------------------------------------------------------------------
# 工具实现：只读
# ---------------------------------------------------------------------------
def tool_list_algorithms(args: dict, state: State) -> dict:
    man = state.manifest()
    algos = man.get("algorithms") or []
    query = (args.get("query") or "").strip().lower()
    family = (args.get("family") or "").strip()
    risk = (args.get("risk") or "").strip()
    limit = args.get("limit")
    out = []
    for a in algos:
        if family and (a.get("acceptance") or {}).get("family") != family and a.get("kind") != family:
            continue
        if risk and a.get("risk") != risk:
            continue
        if query:
            hay = " ".join(str(a.get(k, "")) for k in ("id", "name", "kind", "type", "description")).lower()
            if not all(tok in hay for tok in query.split()):
                continue
        acc = a.get("acceptance") or {}
        out.append({
            "id": a.get("id"),
            "name": a.get("name"),
            "kind": a.get("kind"),
            "type": a.get("type"),
            "risk": a.get("risk"),
            "cost": a.get("cost"),
            "backends": a.get("backends", []),
            "inputs": a.get("inputs", []),
            "needs_secondary": bool(a.get("needs_secondary")),
            "fallback": a.get("fallback", ""),
            "acceptance": {
                "family": acc.get("family"),
                "required": acc.get("required", []),
                "pass_flag_keys": acc.get("pass_flag_keys", []),
            },
            "description": a.get("description", ""),
        })
    if isinstance(limit, int) and limit > 0:
        out = out[:limit]
    return {
        "ok": True,
        "total": len(out),
        "returned": len(out),
        "manifest": {"schema": man.get("schema"), "updated": man.get("updated"),
                     "hash": man.get("hash")},
        "algorithms": out,
        "hint": "用 get_algorithm 取参数 schema 与验收规则；用 submit_run 提交推理（异步 job）。",
    }


def tool_get_algorithm(args: dict, state: State) -> dict:
    algo_id = args.get("algo_id")
    if not isinstance(algo_id, str) or not algo_id.strip():
        raise ToolError({"ok": False, "error_code": "PARAM_MISSING", "error": "缺少 algo_id"})
    a = state.algorithm(algo_id.strip())
    man = state.manifest()
    result = {
        "ok": True,
        "algorithm": a,
        "hash_policy": man.get("hash"),
        "params_schema": None,
        "params_error": None,
    }
    try:
        code, obj, err = state.cli_json(["param-schema", algo_id], timeout=30)
        if code == 0 and isinstance(obj, dict):
            result["params_schema"] = {
                "schema_id": obj.get("id"),
                "notice": obj.get("notice", ""),
                "params": obj.get("params", []),
            }
        else:
            result["params_error"] = (err or "").strip()[:300] or f"param-schema exit={code}"
    except ToolError as exc:
        result["params_error"] = exc.payload.get("error", "param-schema 不可用")
    result["hint"] = ("params 中每个键含 type/default/min/max/unit；submit_run 的 params 只需给要覆盖的键。"
                      "acceptance.required 是判定参与键；阈值由运行时 metrics_def / overrides 决定。")
    return result


def _main_metric_summary(row: dict):
    flat = row.get("metrics_flat") or {}
    if not isinstance(flat, dict) or not flat:
        return None
    for key in ("f1", "chamfer", "rmse", "precision", "recall", "aabb_x_dev"):
        if isinstance(flat.get(key), (int, float)):
            return {"key": key, "value": flat[key]}
    for k in sorted(flat.keys()):
        if isinstance(flat.get(k), (int, float)):
            return {"key": k, "value": flat[k]}
    return None


def tool_list_runs(args: dict, state: State) -> dict:
    limit = args.get("limit", 20)
    if not isinstance(limit, int) or limit < 1:
        raise ToolError({"ok": False, "error_code": "PARAM_INVALID", "error": "limit 必须是正整数"})
    limit = min(limit, 200)
    rows = read_index(state)
    algo_id = args.get("algo_id")
    status = args.get("status")
    verdict = args.get("verdict")
    source = args.get("source")
    session_id = args.get("session_id")

    def keep(r):
        if algo_id and r.get("algo_id") != algo_id:
            return False
        if status and r.get("status") != status:
            return False
        if verdict:
            v = r.get("verdict")
            if verdict == "none":
                if v is not None:
                    return False
            elif v != verdict:
                return False
        if source and r.get("source") != source:
            return False
        if session_id and r.get("session_id") != session_id:
            return False
        return True

    matched = [r for r in rows if keep(r)]
    matched.reverse()  # index.jsonl 追加写，倒序为最新在前
    out = []
    for r in matched[:limit]:
        out.append({
            "run_id": r.get("run_id"),
            "session_id": r.get("session_id"),
            "created_at": r.get("created_at"),
            "source": r.get("source"),
            "algo_id": r.get("algo_id"),
            "backend": r.get("backend"),
            "input": r.get("input"),
            "status": r.get("status"),
            "verdict": r.get("verdict"),
            "verdict_word": _VERDICT_WORD.get(r.get("verdict"), "—"),
            "unknown_reason": r.get("unknown_reason") or None,
            "duration_ms": r.get("duration_ms"),
            "main_metric": _main_metric_summary(r),
        })
    res = {
        "ok": True,
        "total_in_index": len(rows),
        "total_matched": len(matched),
        "returned": len(out),
        "runs": out,
    }
    if not rows:
        res["hint"] = "尚无运行记录：用 submit_run 提交第一次推理，或运行 pcdv_cli run。"
    return res


def tool_get_run(args: dict, state: State) -> dict:
    run_id = args.get("run_id")
    run = read_run_json(state, run_id)
    include_metrics = args.get("include_metrics", True)
    digest, strict, modes = run_digest(run)
    verdict = run.get("verdict")
    vres = verdict.get("result") if isinstance(verdict, dict) else None
    artifacts = run.get("artifacts") or {}
    present = {
        "instances": bool(artifacts.get("instances")),
        "result_cloud": bool(artifacts.get("result_cloud")),
        "report": bool(artifacts.get("report")),
        "screenshots": len(artifacts.get("screenshots") or []),
    }
    if not include_metrics:
        run = {k: v for k, v in run.items() if k != "metrics"}
    return {
        "ok": True,
        "run_id": run_id,
        "run": run,
        "verdict_word": _VERDICT_WORD.get(vres, "—"),
        "digest": {"digest": digest, "strict": strict, "hash_modes": modes,
                   "rule": "SHA-256 over {algo_id, backend, params.expanded, inputs[].hash, metrics} "
                           "剔除 *_ms / timestamp / device / device_text / run_id / session_id"},
        "artifacts_present": present,
        "metric_keys": sorted(flatten_numeric_metrics(run.get("metrics")).keys()),
    }


def tool_compare_runs(args: dict, state: State) -> dict:
    a_id, b_id = args.get("run_id_a"), args.get("run_id_b")
    if not isinstance(a_id, str) or not isinstance(b_id, str):
        raise ToolError({"ok": False, "error_code": "PARAM_MISSING",
                         "error": "需要 run_id_a 与 run_id_b"})
    a = read_run_json(state, a_id)
    b = read_run_json(state, b_id)
    da, sa, ma = run_digest(a)
    db, sb, mb = run_digest(b)
    if da != db:
        equiv = "different"
    else:
        equiv = "strict" if (sa and sb) else "sampled"

    pa = (a.get("params") or {}).get("expanded") or {}
    pb = (b.get("params") or {}).get("expanded") or {}
    params_diff = []
    for k in sorted(set(pa) | set(pb)):
        if pa.get(k) != pb.get(k):
            params_diff.append({"key": k, "a": pa.get(k), "b": pb.get(k)})

    ia = a.get("inputs") or []
    ib = b.get("inputs") or []
    inputs_diff = []
    for i in range(max(len(ia), len(ib))):
        xa = ia[i] if i < len(ia) else {}
        xb = ib[i] if i < len(ib) else {}
        inputs_diff.append({
            "role": xa.get("role") or xb.get("role"),
            "name_a": xa.get("name"), "name_b": xb.get("name"),
            "hash_a": xa.get("hash"), "hash_b": xb.get("hash"),
            "same": xa.get("hash") == xb.get("hash"),
            "hash_mode_a": xa.get("hash_mode"), "hash_mode_b": xb.get("hash_mode"),
        })

    fa, fb = flatten_numeric_metrics(a.get("metrics")), flatten_numeric_metrics(b.get("metrics"))
    metrics_diff = []
    for k in sorted(set(fa) | set(fb)):
        if fa.get(k) != fb.get(k):
            delta = None
            if isinstance(fa.get(k), (int, float)) and isinstance(fb.get(k), (int, float)):
                delta = round(fb[k] - fa[k], 6)
            metrics_diff.append({"key": k, "a": fa.get(k), "b": fb.get(k), "delta_b_minus_a": delta})

    same_algo = a.get("algo_id") == b.get("algo_id")
    va = (a.get("verdict") or {}).get("result") if isinstance(a.get("verdict"), dict) else None
    vb = (b.get("verdict") or {}).get("result") if isinstance(b.get("verdict"), dict) else None
    inputs_changed = sum(1 for x in inputs_diff if not x["same"])
    if equiv == "different":
        extras = []
        if a.get("backend") != b.get("backend"):
            extras.append("后端不同")
        if not same_algo:
            extras.append("算法不同")
        if va != vb:
            extras.append("判定不同")
        summary = (f"不同：参数差异 {len(params_diff)} 项、指标差异 {len(metrics_diff)} 项、"
                   f"输入哈希差异 {inputs_changed} 项" + ("、" + "、".join(extras) if extras else ""))
    else:
        modes = ",".join(sorted(set(ma) | set(mb))) or "—"
        summary = (f"{_EQUIV_WORD[equiv]}：参数、指标与输入哈希均一致"
                   f"（输入 {len(inputs_diff)} 个，哈希模式 {modes}）")
    return {
        "ok": True,
        "equivalence": equiv,
        "equivalence_word": _EQUIV_WORD[equiv],
        "same_algorithm": same_algo,
        "a": {"run_id": a_id, "algo_id": a.get("algo_id"), "backend": a.get("backend"),
              "status": a.get("status"), "verdict": va, "verdict_word": _VERDICT_WORD.get(va, "—"),
              "digest": da, "strict": sa, "hash_modes": ma},
        "b": {"run_id": b_id, "algo_id": b.get("algo_id"), "backend": b.get("backend"),
              "status": b.get("status"), "verdict": vb, "verdict_word": _VERDICT_WORD.get(vb, "—"),
              "digest": db, "strict": sb, "hash_modes": mb},
        "diff": {
            "backend_changed": a.get("backend") != b.get("backend"),
            "algo_changed": not same_algo,
            "params_changed": params_diff,
            "inputs": inputs_diff,
            "metrics_changed": metrics_diff,
            "verdict_changed": va != vb,
        },
        "summary": summary,
    }


def _extract_title(html: str) -> str:
    m = re.search(r"(?is)<title>(.*?)</title>", html)
    if m:
        return m.group(1).replace(" · 鉴云 CloudSentry 测试报告", "").strip()
    m = re.search(r"(?is)<h1[^>]*>(.*?)</h1>", html)
    if m:
        return re.sub(r"\s+", " ", re.sub(r"(?s)<[^>]+>", "", m.group(1))).strip()
    return ""


def _html_to_text(html: str) -> str:
    s = re.sub(r"(?is)<(script|style)[^>]*>.*?</\1>", " ", html)
    s = re.sub(r"(?is)<br\s*/?>|</(p|div|tr|li|h[1-6]|section|table|pre|details)>", "\n", s)
    s = re.sub(r"(?is)</t[dh]>", "  ", s)
    s = re.sub(r"(?s)<[^>]+>", " ", s)
    for a, b in (("&nbsp;", " "), ("&lt;", "<"), ("&gt;", ">"), ("&quot;", '"'),
                 ("&#39;", "'"), ("&amp;", "&")):
        s = s.replace(a, b)
    lines = [re.sub(r"[ \t]+", " ", ln).strip() for ln in s.splitlines()]
    return "\n".join(ln for ln in lines if ln)


def _report_summary(state: State) -> dict:
    out = {}
    ev = state.reports_dir / "eval.json"
    if ev.exists():
        try:
            e = read_json(ev)
            out["eval"] = {
                "generated_at": e.get("generated_at"),
                "binary": len(e.get("binary") or []),
                "multiclass": len(e.get("multiclass") or []),
                "instances": len(e.get("instances") or []),
                "cross_check_ok": bool((e.get("compare") or {}).get("categories", {}).get("cross_check_ok")),
            }
        except (OSError, ValueError):
            out["eval"] = None
    pr = state.reports_dir / "raw" / "probe_result.json"
    if pr.exists():
        try:
            p = read_json(pr)
            out["probe"] = {"pass": p.get("pass"), "total": p.get("total"),
                            "generated_at": p.get("generated_at")}
        except (OSError, ValueError):
            out["probe"] = None
    it = state.reports_dir / "iterations.json"
    if it.exists():
        try:
            hist = read_json(it)
            if isinstance(hist, list) and hist:
                out["iterations"] = {"count": len(hist), "last": hist[-1]}
        except (OSError, ValueError):
            pass
    return out


def tool_list_reports(args: dict, state: State) -> dict:
    if not state.reports_dir.exists():
        return {"ok": True, "reports": [], "hint": "reports/ 目录不存在：先运行 build_reports。"}
    pages = sorted(state.reports_dir.glob("*.html"), key=lambda p: (p.name != "index.html", p.name))
    reps = []
    for p in pages:
        try:
            html = p.read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        reps.append({
            "page": p.name,
            "title": _extract_title(html) or p.stem,
            "size_bytes": p.stat().st_size,
            "updated_at": iso_from_mtime(p),
        })
    return {
        "ok": True,
        "total": len(reps),
        "reports": reps,
        "summary": _report_summary(state),
        "hint": "用 read_report(page, query?) 读取正文；build_reports 可重算评测并重建页面。",
    }


def tool_read_report(args: dict, state: State) -> dict:
    page = args.get("page")
    if not isinstance(page, str) or not PAGE_RE.match(page):
        raise ToolError({"ok": False, "error_code": "PAGE_INVALID",
                         "error": f"page 必须是 reports/ 下的 .html 文件名：{page!r}"})
    path = (state.reports_dir / page).resolve()
    try:
        path.relative_to(state.reports_dir.resolve())
    except ValueError:
        raise RpcError(-32013, "PATH_DENIED：page 必须在 reports/ 内",
                       {"reason": "path_denied", "arg": "page"}, reason="path_denied")
    if not path.exists():
        raise ToolError({"ok": False, "error_code": "PAGE_NOT_FOUND",
                         "error": f"报告页不存在：{page}（用 list_reports 查看可用页面）"})
    html = path.read_text(encoding="utf-8", errors="replace")
    text = _html_to_text(html)
    max_chars = args.get("max_chars", 4000)
    if not isinstance(max_chars, int) or max_chars < 200:
        max_chars = 4000
    max_chars = min(max_chars, 12000)
    query = (args.get("query") or "").strip()
    result = {"ok": True, "page": page, "title": _extract_title(html),
              "total_chars": len(text), "query": query or None}
    if query:
        hits = []
        q = query.lower()
        for i, line in enumerate(text.splitlines(), 1):
            if q in line.lower():
                idx = line.lower().find(q)
                start = max(0, idx - 80)
                snippet = line[start:start + 260]
                hits.append({"line": i, "text": ("…" if start else "") + snippet})
                if len(hits) >= 15:
                    break
        result.update({"hits": hits, "hit_count": len(hits)})
    else:
        result["text"] = text[:max_chars]
        result["truncated"] = len(text) > max_chars
    return result


# ---------------------------------------------------------------------------
# 作业管理（单飞行锁 + 异步 submit + poll/cancel）
# ---------------------------------------------------------------------------
class JobManager:
    def __init__(self, state: State):
        self.state = state
        self._lock = threading.RLock()
        self._procs = {}
        self._threads = {}
        self._finalized = set()
        state.jobs_dir.mkdir(parents=True, exist_ok=True)
        self.reap_stale()

    # ---- 持久化 ----
    def _job_path(self, job_id: str) -> Path:
        return self.state.jobs_dir / job_id / "job.json"

    def _save(self, job: dict) -> None:
        job["updated_at"] = iso_now()
        write_json_atomic(self._job_path(job["job_id"]), job)

    def _load(self, job_id: str) -> dict:
        if not isinstance(job_id, str) or not JOB_ID_RE.match(job_id):
            raise ToolError({"ok": False, "error_code": "JOB_ID_INVALID",
                             "error": f"job_id 格式非法：{job_id!r}"})
        path = self._job_path(job_id)
        if not path.exists():
            raise ToolError({"ok": False, "error_code": "JOB_NOT_FOUND",
                             "error": f"未找到作业：{job_id}"})
        try:
            return read_json(path)
        except (OSError, ValueError) as exc:
            raise ToolError({"ok": False, "error_code": "JOB_JSON_INVALID",
                             "error": f"job.json 解析失败：{exc}"})

    def reap_stale(self) -> None:
        """服务重启后，上一次进程遗留的 running 作业标记为 interrupted（不阻塞新的提交）。"""
        for jp in sorted(self.state.jobs_dir.glob("j-*/job.json")):
            try:
                job = read_json(jp)
            except (OSError, ValueError):
                continue
            if job.get("state") != "running":
                continue
            job_id = job.get("job_id")
            if job_id in self._procs:
                continue
            job["state"] = "interrupted"
            job["error"] = "server_restart"
            self._save(job)

    def find_running(self):
        for jp in sorted(self.state.jobs_dir.glob("j-*/job.json")):
            try:
                job = read_json(jp)
            except (OSError, ValueError):
                continue
            if job.get("state") == "running":
                return job
        return None

    # ---- 提交 ----
    def submit(self, args: dict) -> dict:
        st = self.state
        algo_id = args.get("algo_id")
        input_arg = args.get("input")
        if not isinstance(algo_id, str) or not algo_id.strip():
            raise ToolError({"ok": False, "error_code": "PARAM_MISSING", "error": "缺少 algo_id"})
        algo_id = algo_id.strip()
        a = st.algorithm(algo_id)  # 未知算法直接报 ALGO_NOT_FOUND
        if not isinstance(input_arg, str) or not input_arg.strip():
            raise ToolError({"ok": False, "error_code": "PARAM_MISSING", "error": "缺少 input 路径"})
        in_path = st.resolve_read_path(input_arg, "input")
        if not in_path.is_file():
            raise ToolError({"ok": False, "error_code": "INPUT_NOT_FOUND",
                             "error": f"输入点云不存在：{os.path.basename(input_arg)}"})
        secondary_arg = args.get("secondary")
        sec_path = None
        if secondary_arg:
            sec_path = st.resolve_read_path(secondary_arg, "secondary")
            if not sec_path.is_file():
                raise ToolError({"ok": False, "error_code": "INPUT_NOT_FOUND",
                                 "error": f"secondary 点云不存在：{os.path.basename(secondary_arg)}"})
        if a.get("needs_secondary") and sec_path is None:
            raise ToolError({"ok": False, "error_code": "SECONDARY_REQUIRED",
                             "error": f"{algo_id} 需要 --secondary（目标/GT 点云）"})
        params = args.get("params") or {}
        if not isinstance(params, dict):
            raise ToolError({"ok": False, "error_code": "PARAM_INVALID", "error": "params 必须是对象"})
        overrides = args.get("overrides") or {}
        if not isinstance(overrides, dict) or any(
                not isinstance(v, (int, float)) or isinstance(v, bool) for v in overrides.values()):
            raise ToolError({"ok": False, "error_code": "PARAM_INVALID",
                             "error": "overrides 必须是 {指标键: 数值}"})
        backend = args.get("backend") or "ort"
        if backend not in ("ort", "torch", "trt", "open3d"):
            raise ToolError({"ok": False, "error_code": "PARAM_INVALID",
                             "error": "backend 只能是 ort / torch / trt / open3d"})
        preset = args.get("preset") or ""
        full_hash = bool(args.get("full_hash", False))
        out_ply = None
        out_ply_arg = args.get("out_ply")
        if out_ply_arg:
            out_ply = st.resolve_write_path(out_ply_arg, "out_ply")
            out_ply.parent.mkdir(parents=True, exist_ok=True)

        with self._lock:
            running = self.find_running()
            if running is not None:
                raise RpcError(-32011,
                               f"BUSY：当前已有任务在运行（job_id={running.get('job_id')}，"
                               f"algo={running.get('algo_id')}），请先 poll 或 cancel",
                               {"reason": "busy", "job_id": running.get("job_id"),
                                "algo_id": running.get("algo_id")},
                               reason="busy")

            job_id = "j-%s-%s" % (time.strftime("%Y%m%d-%H%M%S", time.gmtime()),
                                  os.urandom(2).hex())
            cmd = [str(st.cli), "run", "--algo", algo_id, "--input", st.cli_path(in_path),
                   "--backend", backend, "--source", "mcp", "--session", st.session_id, "--json"]
            if sec_path is not None:
                cmd += ["--secondary", st.cli_path(sec_path)]
            if params:
                cmd += ["--params", json.dumps(params, ensure_ascii=False, separators=(",", ":"))]
            if preset:
                cmd += ["--preset", preset]
            if overrides:
                cmd += ["--overrides", json.dumps(overrides, ensure_ascii=False, separators=(",", ":"))]
            if full_hash:
                cmd += ["--full-hash"]
            if out_ply is not None:
                cmd += ["--out-ply", st.cli_path(out_ply)]

            job = {
                "job_id": job_id,
                "state": "running",
                "created_at": iso_now(),
                "updated_at": iso_now(),
                "session_id": st.session_id,
                "caller": st.caller,
                "algo_id": algo_id,
                "input": os.path.basename(str(in_path)),
                "secondary": os.path.basename(str(sec_path)) if sec_path else None,
                "params": params,
                "preset": preset,
                "overrides": overrides,
                "backend": backend,
                "full_hash": full_hash,
                "out_ply": st.rel(out_ply) if out_ply is not None else None,
                "pid": None,
                "exit_code": None,
                "run_id": None,
                "verdict": None,
                "verdict_word": None,
                "duration_ms": None,
                "error": None,
                "error_code": None,
                "result": None,
            }
            self._save(job)
            if not st.cli.exists():
                job["state"] = "failed"
                job["error"] = "CLI_MISSING：未找到 out/bin/pcdv_cli.exe"
                job["error_code"] = "CLI_MISSING"
                self._save(job)
                raise ToolError({"ok": False, "error_code": "CLI_MISSING",
                                 "error": "未找到 out/bin/pcdv_cli.exe，请先执行 sh scripts/build.sh"})
            try:
                proc = subprocess.Popen(cmd, cwd=str(st.root), env=cli_env(st.root),
                                        stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                        stdin=subprocess.DEVNULL)
            except OSError as exc:
                job["state"] = "failed"
                job["error"] = f"spawn 失败：{exc}"
                job["error_code"] = "CLI_SPAWN_FAILED"
                self._save(job)
                raise ToolError({"ok": False, "error_code": "CLI_SPAWN_FAILED",
                                 "error": f"无法启动 pcdv_cli：{exc}"})
            job["pid"] = proc.pid
            self._save(job)
            self._procs[job_id] = proc
            th = threading.Thread(target=self._finalize, args=(job_id, proc), daemon=True)
            self._threads[job_id] = th
            th.start()

        # 等待（可选）必须在锁外做：收尾线程也需要拿同一把锁，持锁 join 会互相等
        wait_ms = args.get("wait_ms", 0)
        if isinstance(wait_ms, int) and wait_ms > 0:
            try:
                proc.wait(timeout=min(wait_ms, 120000) / 1000.0)
            except subprocess.TimeoutExpired:
                pass
            if proc.poll() is not None:
                th.join(timeout=5)

        with self._lock:
            return self._job_result(self._load(job_id), include_result=True)

    def _finalize(self, job_id: str, proc) -> None:
        try:
            out_b, err_b = proc.communicate()
        except Exception:  # pragma: no cover - 进程句柄异常时也要收尾
            out_b, err_b = b"", b""
        with self._lock:
            if job_id in self._finalized:
                return
            self._finalized.add(job_id)
            try:
                job = self._load(job_id)
            except ToolError:
                return
            out = (out_b or b"").decode("utf-8", errors="replace").strip()
            err = (err_b or b"").decode("utf-8", errors="replace").strip()
            cli_json = None
            for line in reversed(out.splitlines()):
                line = line.strip()
                if line.startswith("{"):
                    try:
                        cli_json = json.loads(line)
                        break
                    except ValueError:
                        continue
            job["exit_code"] = proc.returncode
            if job.get("cancel_requested"):
                job["state"] = "cancelled"
                job["error"] = "cancelled_by_client"
                job["error_code"] = "CANCELLED"
            elif cli_json is not None and proc.returncode == 0 and cli_json.get("ok"):
                job["state"] = "succeeded"
                job["run_id"] = cli_json.get("run_id")
                job["verdict"] = (cli_json.get("verdict") or {}).get("result")
                job["verdict_word"] = _VERDICT_WORD.get(job["verdict"], "—")
                job["duration_ms"] = cli_json.get("elapsed_ms")
            else:
                job["state"] = "failed"
                err_msg = (cli_json.get("error") if isinstance(cli_json, dict) else None) \
                    or err or f"pcdv_cli exit={proc.returncode}"
                job["error"] = err_msg[:500]
                job["error_code"] = (cli_json.get("error_code") if isinstance(cli_json, dict) else None) \
                    or ("ALGO_FAILED" if proc.returncode == 3 else "CLI_FAILED")
                if isinstance(cli_json, dict):
                    job["run_id"] = cli_json.get("run_id")
            job["result"] = cli_json
            self._save(job)
            self._procs.pop(job_id, None)

    def _job_result(self, job: dict, include_result: bool = False) -> dict:
        res = {
            "ok": True,
            "job_id": job.get("job_id"),
            "state": job.get("state"),
            "terminal": job.get("state") in ("succeeded", "failed", "cancelled", "interrupted"),
            "algo_id": job.get("algo_id"),
            "input": job.get("input"),
            "backend": job.get("backend"),
            "full_hash": job.get("full_hash"),
            "session_id": job.get("session_id"),
            "created_at": job.get("created_at"),
            "updated_at": job.get("updated_at"),
            "run_id": job.get("run_id"),
            "verdict": job.get("verdict"),
            "verdict_word": job.get("verdict_word"),
            "duration_ms": job.get("duration_ms"),
            "error": job.get("error"),
            "error_code": job.get("error_code"),
        }
        if include_result and job.get("result") is not None:
            res["result"] = job.get("result")
        if job.get("state") == "running":
            res["hint"] = "任务仍在运行：稍后再次调用 job(action=poll, job_id=...)；可 action=cancel 终止。"
        elif job.get("state") in ("succeeded",):
            res["hint"] = "用 get_run(run_id) 取完整工单与判定；get_run 可读 metrics 与 digest。"
        return res

    # ---- 查询 / 取消 ----
    def poll(self, args: dict) -> dict:
        job_id = args.get("job_id")
        th = None
        with self._lock:
            job = self._load(job_id)
            if job.get("state") == "running":
                proc = self._procs.get(job_id)
                if proc is not None and proc.poll() is not None:
                    th = self._threads.get(job_id)
        if th is not None:
            th.join(timeout=3)
            with self._lock:
                job = self._load(job_id)
        return self._job_result(job, include_result=True)

    def cancel(self, args: dict) -> dict:
        job_id = args.get("job_id")
        th = None
        with self._lock:
            job = self._load(job_id)
            if job.get("state") != "running":
                res = self._job_result(job, include_result=False)
                res["cancelled"] = False
                res["hint"] = "任务已结束，无需取消"
                return res
            job["cancel_requested"] = True
            self._save(job)
            proc = self._procs.get(job_id)
            if proc is not None and proc.poll() is None:
                try:
                    proc.terminate()
                except OSError:
                    pass
                try:
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    try:
                        proc.kill()
                    except OSError:
                        pass
            th = self._threads.get(job_id)
        # 锁外等收尾线程（它在 _finalize 里需要拿锁写 job.json）
        if th is not None:
            th.join(timeout=5)
        with self._lock:
            job = self._load(job_id)
            res = self._job_result(job, include_result=False)
            res["cancelled"] = job.get("state") == "cancelled"
            if res["cancelled"]:
                res["hint"] = "已取消（不产生 run 工单）；可重新 submit_run。"
            return res


# ---------------------------------------------------------------------------
# 工具实现：写（build_reports）
# ---------------------------------------------------------------------------
def tool_build_reports(args: dict, state: State) -> dict:
    include_eval = args.get("include_eval", True)
    py = sys.executable or "python"
    steps = []
    if include_eval:
        code, out, err = _run_py(state, [str(state.root / "tools" / "reportgen" / "eval_metrics.py")], 180)
        steps.append({"step": "eval_metrics", "exit": code, "ok": code == 0,
                      "stdout_tail": (out or "").strip()[-400:],
                      "stderr_tail": (err or "").strip()[-400:]})
        if code != 0:
            raise ToolError({"ok": False, "error_code": "EVAL_FAILED",
                             "error": "eval_metrics.py 执行失败",
                             "steps": steps})
    code, out, err = _run_py(state, [str(state.root / "tools" / "reportgen" / "build_reports.py")], 240)
    steps.append({"step": "build_reports", "exit": code, "ok": code == 0,
                  "stdout_tail": (out or "").strip()[-600:],
                  "stderr_tail": (err or "").strip()[-400:]})
    if code != 0:
        raise ToolError({"ok": False, "error_code": "BUILD_REPORTS_FAILED",
                         "error": "build_reports.py 执行失败", "steps": steps})
    pages = sorted(p.name for p in state.reports_dir.glob("*.html"))
    return {
        "ok": True,
        "steps": steps,
        "pages": pages,
        "summary": _report_summary(state),
        "hint": "用 list_reports / read_report 查看更新后的页面。",
    }


def _run_py(state: State, py_args, timeout: int):
    try:
        proc = subprocess.run([sys.executable or "python"] + py_args, cwd=str(state.root),
                              capture_output=True, timeout=timeout)
        return proc.returncode, proc.stdout.decode("utf-8", errors="replace"), \
            proc.stderr.decode("utf-8", errors="replace")
    except subprocess.TimeoutExpired:
        return 124, "", f"timeout {timeout}s"
    except OSError as exc:
        return 127, "", str(exc)


# ---------------------------------------------------------------------------
# 工具注册表（10 个工具；risk 分级 + JSON Schema）
# ---------------------------------------------------------------------------
def _schema(props: dict, required=None) -> dict:
    s = {"type": "object", "properties": props, "additionalProperties": False}
    if required:
        s["required"] = required
    return s


TOOL_DEFS = [
    {
        "name": "list_algorithms",
        "description": "列算法摘要（18 个：家族/风险/后端/验收 required）；query 匹配 id/名称/描述。",
        "inputSchema": _schema({
            "query": {"type": "string", "description": "关键词，如 缺陷 / denoise / 3D"},
            "family": {"type": "string", "description": "家族过滤：defect/denoise/register/measure"},
            "risk": {"type": "string", "enum": ["read", "write"]},
            "limit": {"type": "integer", "minimum": 1, "maximum": 50},
        }),
        "annotations": {"readOnlyHint": True, "destructiveHint": False, "idempotentHint": True,
                        "openWorldHint": False, "risk": "read"},
    },
    {
        "name": "get_algorithm",
        "description": "取算法详情：manifest 条目 + 参数 schema（default/min/max/unit）+ 验收规则。",
        "inputSchema": _schema({"algo_id": {"type": "string"}}, ["algo_id"]),
        "annotations": {"readOnlyHint": True, "destructiveHint": False, "idempotentHint": True,
                        "openWorldHint": False, "risk": "read"},
    },
    {
        "name": "list_runs",
        "description": "列运行记录（最新在前），可按算法/状态/结论/来源/会话过滤；主指标为摘要。",
        "inputSchema": _schema({
            "limit": {"type": "integer", "minimum": 1, "maximum": 200, "default": 20},
            "algo_id": {"type": "string"},
            "status": {"type": "string", "enum": ["succeeded", "failed", "aborted"]},
            "verdict": {"type": "string", "enum": ["pass", "fail", "unknown", "none"]},
            "source": {"type": "string", "enum": ["ui", "probe", "batch", "mcp"]},
            "session_id": {"type": "string"},
        }),
        "annotations": {"readOnlyHint": True, "destructiveHint": False, "idempotentHint": True,
                        "openWorldHint": False, "risk": "read"},
    },
    {
        "name": "get_run",
        "description": "取 run.json 全文（verdict/inputs/metrics/artifacts）+ canonicalDigest。",
        "inputSchema": _schema({
            "run_id": {"type": "string", "description": "形如 r-YYYYMMDD-HHMMSS-xxxx"},
            "include_metrics": {"type": "boolean", "default": True},
        }, ["run_id"]),
        "annotations": {"readOnlyHint": True, "destructiveHint": False, "idempotentHint": True,
                        "openWorldHint": False, "risk": "read"},
    },
    {
        "name": "compare_runs",
        "description": "对比两 run：digest 三态（strict/sampled/different）+ 参数/输入/指标差异。",
        "inputSchema": _schema({
            "run_id_a": {"type": "string"}, "run_id_b": {"type": "string"},
        }, ["run_id_a", "run_id_b"]),
        "annotations": {"readOnlyHint": True, "destructiveHint": False, "idempotentHint": True,
                        "openWorldHint": False, "risk": "read"},
    },
    {
        "name": "list_reports",
        "description": "列 reports/*.html 页面与评测/探针/迭代摘要。",
        "inputSchema": _schema({}),
        "annotations": {"readOnlyHint": True, "destructiveHint": False, "idempotentHint": True,
                        "openWorldHint": False, "risk": "read"},
    },
    {
        "name": "read_report",
        "description": "读报告正文（纯文本）；query 按行检索片段，max_chars 截断。",
        "inputSchema": _schema({
            "page": {"type": "string", "description": "如 eval.html / runs.html"},
            "query": {"type": "string", "description": "关键词（可选），返回命中行片段"},
            "max_chars": {"type": "integer", "minimum": 200, "maximum": 12000, "default": 4000},
        }, ["page"]),
        "annotations": {"readOnlyHint": True, "destructiveHint": False, "idempotentHint": True,
                        "openWorldHint": False, "risk": "read"},
    },
    {
        "name": "submit_run",
        "description": "异步提交推理：立即返回 job_id（source=mcp，写 run 工单）；单飞行锁冲突返回 -32011 BUSY；full_hash 强制全量哈希。",
        "inputSchema": _schema({
            "algo_id": {"type": "string"},
            "input": {"type": "string", "description": "主点云路径（仓内相对，如 samples/industrial/flange_pipe.xyz）"},
            "secondary": {"type": "string", "description": "目标/GT 点云路径（可选）"},
            "params": {"type": "object", "description": "参数覆盖（只给要改的键）"},
            "preset": {"type": "string"},
            "overrides": {"type": "object", "description": "阈值覆盖 {metric: number}"},
            "backend": {"type": "string", "enum": ["ort", "torch", "trt", "open3d"], "default": "ort"},
            "full_hash": {"type": "boolean", "default": False},
            "out_ply": {"type": "string", "description": "结果点云 PLY（out/ 或 reports/ 下相对路径）"},
            "wait_ms": {"type": "integer", "minimum": 0, "maximum": 120000, "default": 0},
        }, ["algo_id", "input"]),
        "annotations": {"readOnlyHint": False, "destructiveHint": False, "idempotentHint": False,
                        "openWorldHint": False, "risk": "write"},
    },
    {
        "name": "job",
        "description": "作业 poll（默认：状态/run_id/结果）或 cancel（终止运行中任务，不产生 run 工单）。",
        "inputSchema": _schema({
            "job_id": {"type": "string"},
            "action": {"type": "string", "enum": ["poll", "cancel"], "default": "poll"},
        }, ["job_id"]),
        "annotations": {"readOnlyHint": False, "destructiveHint": False, "idempotentHint": True,
                        "openWorldHint": False, "risk": "write",
                        "readSafeActions": ["poll"]},
    },
    {
        "name": "build_reports",
        "description": "重算评测并重建全部 HTML 报告（eval_metrics + build_reports），返回页面清单与摘要。",
        "inputSchema": _schema({"include_eval": {"type": "boolean", "default": True}}),
        "annotations": {"readOnlyHint": False, "destructiveHint": False, "idempotentHint": True,
                        "openWorldHint": False, "risk": "write"},
    },
]

TOOL_NAMES = [t["name"] for t in TOOL_DEFS]
TOOL_DEF_BY_NAME = {t["name"]: t for t in TOOL_DEFS}
ALIASES = {"run_algorithm": "submit_run"}

_READ_HANDLERS = {
    "list_algorithms": tool_list_algorithms,
    "get_algorithm": tool_get_algorithm,
    "list_runs": tool_list_runs,
    "get_run": tool_get_run,
    "compare_runs": tool_compare_runs,
    "list_reports": tool_list_reports,
    "read_report": tool_read_report,
    "build_reports": tool_build_reports,
}


def is_write_call(name: str, args: dict) -> bool:
    if name in ("submit_run", "build_reports"):
        return True
    if name == "job":
        return (args or {}).get("action", "poll") == "cancel"
    return False


def filter_tools(query: str):
    q = (query or "").strip().lower()
    if not q:
        return list(TOOL_DEFS)
    toks = q.split()
    out = []
    for t in TOOL_DEFS:
        hay = " ".join([t["name"], t.get("description", ""), t["annotations"].get("risk", "")]).lower()
        score = sum(hay.count(tok) for tok in toks)
        if score > 0:
            out.append((score, t))
    out.sort(key=lambda x: -x[0])
    return [t for _, t in out]


def summarize_args(name: str, args: dict) -> dict:
    """审计参数摘要：路径只留文件名，不记录点云内容/绝对路径；字符串截断。"""
    out = {}
    if not isinstance(args, dict):
        return out
    for k, v in args.items():
        if k in ("input", "secondary", "out_ply") and isinstance(v, str):
            out[k] = os.path.basename(v.replace("\\", "/"))
        elif isinstance(v, dict):
            # params / overrides：只留标量与键，不展开深结构
            out[k] = {kk: (vv if isinstance(vv, (int, float, bool)) or vv is None
                           else str(vv)[:60]) for kk, vv in list(v.items())[:24]}
        elif isinstance(v, str):
            out[k] = v[:160]
        elif isinstance(v, (int, float, bool)) or v is None:
            out[k] = v
        elif isinstance(v, list):
            out[k] = [x if isinstance(x, (int, float, bool, str)) else str(x) for x in v[:16]]
        else:
            out[k] = str(v)[:160]
    return out


def entity_of(name: str, args: dict, result=None) -> str:
    if isinstance(args, dict):
        if args.get("algo_id"):
            return "algo:" + str(args.get("algo_id"))
        if args.get("run_id"):
            return "run:" + str(args.get("run_id"))
        if args.get("run_id_a") or args.get("run_id_b"):
            return f"compare:{args.get('run_id_a')}:{args.get('run_id_b')}"
        if args.get("page"):
            return "report:" + str(args.get("page"))
        if args.get("job_id"):
            return "job:" + str(args.get("job_id"))
        if name == "list_reports":
            return "reports:*"
        if name == "list_algorithms":
            return "algorithms:*"
        if name == "list_runs":
            return "runs:*"
        if name == "build_reports":
            return "reports:*"
    return name


# ---------------------------------------------------------------------------
# JSON-RPC 服务循环
# ---------------------------------------------------------------------------
class Server:
    def __init__(self, state: State):
        self.state = state
        self.jobs = JobManager(state)

    # ---- 工具调用统一入口（权限 / 审计 / 埋点 / 错误映射） ----
    def call_tool(self, params: dict) -> dict:
        st = self.state
        if not isinstance(params, dict):
            raise RpcError(-32602, "tools/call params 必须是对象")
        raw_name = params.get("name")
        args = params.get("arguments") or {}
        if not isinstance(raw_name, str) or not raw_name:
            raise RpcError(-32602, "tools/call 缺少 name")
        name = ALIASES.get(raw_name, raw_name)
        if name not in TOOL_DEF_BY_NAME:
            raise RpcError(-32602, f"Unknown tool: {raw_name}", {"available": TOOL_NAMES})
        if not isinstance(args, dict):
            raise RpcError(-32602, "arguments 必须是对象")
        t0 = time.time()
        risk = "write" if is_write_call(name, args) else "read"
        audit_args = summarize_args(name, args)
        entity = entity_of(name, args)
        run_id_for_audit = args.get("run_id") if isinstance(args.get("run_id"), str) else None

        def finish(result: str, error_code=None, extra=None):
            entry = {
                "tool": name, "risk": risk, "args": audit_args, "entity": entity,
                "result": result, "error_code": error_code,
                "duration_ms": int((time.time() - t0) * 1000),
            }
            if run_id_for_audit:
                entry["run_id"] = run_id_for_audit
            if extra:
                entry.update(extra)
            st.audit(**entry)

        # --read-only：每次调用现场重校验，不沿用缓存
        if st.read_only and is_write_call(name, args):
            finish("denied", "READ_ONLY", {"reason": "read_only"})
            st.telemetry("mcp_tool_denied", tool=name, reason="read_only", risk=risk)
            st.telemetry("mcp_tool_called", tool=name, ok=False, duration_ms=int((time.time() - t0) * 1000),
                         risk=risk, error_code="READ_ONLY")
            raise RpcError(-32012, f"READ_ONLY：--read-only 模式禁止写工具 {name}",
                           {"reason": "read_only", "tool": name}, reason="read_only")

        handler = _READ_HANDLERS.get(name)
        try:
            if name == "submit_run":
                result = self.jobs.submit(args)
            elif name == "job":
                action = args.get("action", "poll")
                if action == "cancel":
                    result = self.jobs.cancel(args)
                elif action == "poll":
                    result = self.jobs.poll(args)
                else:
                    raise ToolError({"ok": False, "error_code": "PARAM_INVALID",
                                     "error": "action 只能是 poll 或 cancel"})
            elif handler is not None:
                result = handler(args, st)
            else:  # pragma: no cover
                raise RpcError(-32601, f"工具未实现：{name}")
        except RpcError as exc:
            code_name = {(-32011): "BUSY", (-32012): "READ_ONLY", (-32013): "PATH_DENIED"}.get(
                exc.code, "RPC_ERROR")
            finish("denied" if exc.code in (-32011, -32012, -32013) else "error", code_name,
                   {"reason": exc.reason} if exc.reason else None)
            dur = int((time.time() - t0) * 1000)
            if exc.code == -32013:
                st.telemetry("mcp_tool_denied", tool=name, reason="path_denied", risk=risk)
            st.telemetry("mcp_tool_called", tool=name, ok=False, duration_ms=dur, risk=risk,
                         error_code=code_name)
            raise
        except ToolError as exc:
            code = exc.payload.get("error_code") or "TOOL_ERROR"
            finish("error", code)
            st.telemetry("mcp_tool_called", tool=name, ok=False,
                         duration_ms=int((time.time() - t0) * 1000), risk=risk, error_code=code)
            return {"isError": True,
                    "content": [{"type": "text",
                                 "text": json.dumps(exc.payload, ensure_ascii=False)}]}

        dur = int((time.time() - t0) * 1000)
        extra_run = None
        if isinstance(result, dict):
            if result.get("run_id"):
                extra_run = result.get("run_id")
            elif isinstance(result.get("job"), dict) and result["job"].get("run_id"):
                extra_run = result["job"].get("run_id")
        finish("ok", None, {"run_id": extra_run} if extra_run else None)
        st.telemetry("mcp_tool_called", tool=name, ok=True, duration_ms=dur, risk=risk)
        return {"content": [{"type": "text", "text": json.dumps(result, ensure_ascii=False)}]}

    # ---- 请求分发 ----
    def handle(self, msg) -> dict | None:
        if not isinstance(msg, dict):
            return {"jsonrpc": "2.0", "id": None,
                    "error": {"code": -32600, "message": "Invalid Request"}}
        mid = msg.get("id")
        is_request = "id" in msg
        method = msg.get("method")
        params = msg.get("params") or {}
        if not isinstance(method, str):
            return {"jsonrpc": "2.0", "id": mid,
                    "error": {"code": -32600, "message": "Invalid Request: missing method"}} \
                if is_request else None
        if method.startswith("notifications/"):
            return None
        try:
            if method == "initialize":
                proto = params.get("protocolVersion") if isinstance(params, dict) else None
                instructions = (
                    "CloudSentry 算法验证台的数据面：先 list_algorithms / get_algorithm 看能力与参数，"
                    "再用 submit_run 提交推理（异步 job_id，job(action=poll|cancel) 跟踪），"
                    "用 list_runs / get_run / compare_runs 查工单与复现一致性，"
                    "list_reports / read_report 读报告，build_reports 重建报告。"
                    + ("当前为只读模式：写工具会被拒绝。" if self.state.read_only else "")
                )
                result = {
                    "protocolVersion": proto if isinstance(proto, str) and proto else DEFAULT_PROTOCOL,
                    "capabilities": {"tools": {"listChanged": False}},
                    "serverInfo": {"name": SERVER_NAME, "title": SERVER_TITLE,
                                   "version": SERVER_VERSION},
                    "instructions": instructions,
                }
            elif method == "ping":
                result = {}
            elif method == "tools/list":
                q = params.get("query") if isinstance(params, dict) else None
                tools = filter_tools(q or "")
                txt = json.dumps(tools, ensure_ascii=False, separators=(",", ":"))
                result = {"tools": tools,
                          "_meta": {"total": len(tools), "returned": len(tools),
                                    "chars": len(txt), "query": q or None}}
            elif method == "tools/call":
                result = self.call_tool(params)
            elif method in ("resources/list", "prompts/list"):
                key = "resources" if method.startswith("resources") else "prompts"
                result = {key: []}
            else:
                raise RpcError(-32601, f"Method not found: {method}")
        except RpcError as exc:
            if not is_request:
                return None
            return {"jsonrpc": "2.0", "id": mid, "error": exc.to_dict()}
        except Exception as exc:  # 兜底：未预期异常回 -32603，不把 stderr 混进 stdout
            print(f"[pcdv_mcp] internal error: {exc!r}", file=sys.stderr)
            if not is_request:
                return None
            return {"jsonrpc": "2.0", "id": mid,
                    "error": {"code": -32603, "message": f"Internal error: {exc}"}}
        if not is_request:
            return None
        return {"jsonrpc": "2.0", "id": mid, "result": result}


def _iter_input_messages(stdin):
    """MCP stdio：行分隔 JSON-RPC；同时容忍 Content-Length 分帧的输入。"""
    while True:
        line = stdin.readline()
        if not line:
            return
        if not line.strip():
            continue
        if line.lower().startswith(b"content-length:"):
            try:
                length = int(line.split(b":", 1)[1].strip())
            except (ValueError, IndexError):
                continue
            while True:
                h = stdin.readline()
                if not h or h.strip() == b"":
                    break
            body = stdin.read(length)
            if body:
                yield body
        else:
            yield line


def serve(state: State) -> int:
    srv = Server(state)
    stdout = sys.stdout.buffer
    stdin = sys.stdin.buffer
    print(f"[pcdv_mcp] {SERVER_NAME} {SERVER_VERSION} ready "
          f"(root={state.root}, read_only={state.read_only}, caller={state.caller}, "
          f"session={state.session_id})", file=sys.stderr, flush=True)
    for raw in _iter_input_messages(stdin):
        try:
            msg = json.loads(raw.decode("utf-8"))
        except (ValueError, UnicodeDecodeError):
            resp = {"jsonrpc": "2.0", "id": None,
                    "error": {"code": -32700, "message": "Parse error"}}
            stdout.write((json.dumps(resp, ensure_ascii=False) + "\n").encode("utf-8"))
            stdout.flush()
            continue
        if isinstance(msg, list):  # 批量请求：逐个处理
            resps = [r for r in (srv.handle(m) for m in msg) if r is not None]
            if resps:
                stdout.write((json.dumps(resps, ensure_ascii=False) + "\n").encode("utf-8"))
                stdout.flush()
            continue
        resp = srv.handle(msg)
        if resp is not None:
            stdout.write((json.dumps(resp, ensure_ascii=False) + "\n").encode("utf-8"))
            stdout.flush()
    return 0


def parse_args(argv=None):
    ap = argparse.ArgumentParser(description="CloudSentry MCP data server（stdio JSON-RPC 2.0）")
    ap.add_argument("--root", default=str(Path(__file__).resolve().parents[2]),
                    help="仓库根目录（默认 tools/mcp 的上两级）")
    ap.add_argument("--read-only", action="store_true",
                    help="只读模式：拒绝 submit_run / build_reports / job(action=cancel)")
    ap.add_argument("--caller", default=os.environ.get("PCDV_MCP_CALLER", "unknown"),
                    help="审计归属名（不做鉴权）")
    ap.add_argument("--allow-root", action="append", default=[],
                    help="允许读写的目录（可重复；默认仅仓库根）")
    ap.add_argument("--audit", default="", help="审计 JSONL 路径（默认 <root>/out/audit/mcp-audit.jsonl）")
    ap.add_argument("--qt-bin", default="", help="Qt bin 目录（覆盖自动探测，等价 PCDV_QT_BIN）")
    ap.add_argument("--no-telemetry", action="store_true", help="不写 out/telemetry/events.jsonl")
    return ap.parse_args(argv)


def main(argv=None) -> int:
    ns = parse_args(argv)
    if ns.qt_bin:
        os.environ["PCDV_QT_BIN"] = ns.qt_bin
    root = Path(ns.root).resolve()
    allow = ns.allow_root or []
    audit = Path(ns.audit) if ns.audit else (root / "out" / "audit" / "mcp-audit.jsonl")
    state = State(root=root, read_only=ns.read_only, caller=ns.caller, allow_roots=allow,
                  audit_path=audit, telemetry_enabled=not ns.no_telemetry)
    return serve(state)


if __name__ == "__main__":
    sys.exit(main())
