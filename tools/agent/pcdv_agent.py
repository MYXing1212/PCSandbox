#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""pcdv_agent.py — CloudSentry 确定性 Agent（Plan / Act + 审批 + 检查点，纯标准库）。

借鉴 Cline 的 Plan/Act 双模式、写操作审批与检查点，以及 Rerun 的「skills 教用法、tools 管能力」分层：
  - 规划器是**确定性**的（关键词 → 计划模板），不依赖 LLM：同一目标同一计划、可复现、可审计；
  - 所有能力都走 MCP 工具（tools/mcp/pcdv_mcp.py），Agent 不直接调算法库、不直接写 runs；
  - Plan 模式：MCP server 以 `--read-only` 启动，计划中的写步骤只展示不执行（协议层保证零写入）；
  - Act 模式：读步骤直接执行；写步骤先创建 checkpoint（备份将被改写的文件 + 记录 current_run_id 指针），
    再请求批准（`--yes` 自动批准；可交互时 y/N；无输入默认拒绝，拒绝后状态与操作前一致）；
  - 每次会话写 `out/agent/<session_id>/transcript.jsonl`（只追加，日志永不删改）与 `state.json`
    （当前 run 指针、最近检查点）；同时向 `out/telemetry/events.jsonl` 追加
    `agent_session_started` / `approval_shown` / `approval_approved` / `approval_rejected` / `checkpoint_restored`；
  - `--restore <cp_id>`：把备份文件回灌并恢复 `current_run_id` 指针，transcript 追加 checkpoint_restored
    （早期日志保留可读；运行记录只追加不回滚）。

用法：
  python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测" --plan-only
  python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测"            # 交互审批 y/N
  python tools/agent/pcdv_agent.py --goal "跑一次缺陷检测" --yes --json
  python tools/agent/pcdv_agent.py --goal "对比最近两次运行"
  python tools/agent/pcdv_agent.py --goal "重建报告" --yes
  python tools/agent/pcdv_agent.py --restore cp-01

退出码：0 成功 / 2 用法错误 / 3 写操作被拒绝 / 4 工具调用失败 / 5 检查点恢复失败
"""
from __future__ import annotations

import argparse
import datetime as _dt
import hashlib
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SERVER = ROOT / "tools" / "mcp" / "pcdv_mcp.py"
VERSION = "1.3.0"

# 只把这些事件同时写入 out/telemetry/events.jsonl（PRD §11 Agent 埋点清单）
TELEMETRY_EVENTS = {"agent_session_started", "approval_shown", "approval_approved",
                    "approval_rejected", "checkpoint_restored"}

ALGO_HINTS = [
    ("去噪", "denoise.sor"), ("denoise", "denoise.sor"),
    ("配准", "register.geotrans-icp"), ("register", "register.geotrans-icp"),
    ("测量", "measure.dimensions"), ("尺寸", "measure.dimensions"), ("measure", "measure.dimensions"),
    ("多模态", "defect.multimodal-seg"), ("multimodal", "defect.multimodal-seg"),
    ("法向", "defect.normal-anomaly"), ("normal", "defect.normal-anomaly"),
    ("实例", "defect.instance-seg"), ("instance", "defect.instance-seg"),
    ("异常", "defect.anomaly-3d"), ("anomaly", "defect.anomaly-3d"),
    ("ptv3", "defect.ptv3-seg"),
    ("pointnet", "defect.pointnet2-seg"), ("分割", "defect.pointnet2-seg"),
]
DEFAULT_INPUT = {
    "defect": "samples/industrial/flange_pipe.xyz",
    "denoise": "samples/industrial/flange_pipe.xyz",
    "register": "samples/industrial/register_bracket_src.xyz",
    "measure": "samples/industrial/sheet_bracket.ply",
}
DEFAULT_SECONDARY = {"register": "samples/industrial/register_bracket_ref.xyz"}
DISCOVERY_KEYWORDS = ("缺陷", "去噪", "配准", "测量", "异常", "实例", "多模态", "法向", "分割", "点云")


# ---------------------------------------------------------------------------
# 小工具
# ---------------------------------------------------------------------------
def iso_now() -> str:
    now = _dt.datetime.now(_dt.timezone.utc)
    return now.strftime("%Y-%m-%dT%H:%M:%S.") + f"{now.microsecond // 1000:03d}Z"


def utc_tag() -> str:
    return time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())


def append_jsonl(path: Path, obj: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "a", encoding="utf-8") as f:
        f.write(json.dumps(obj, ensure_ascii=False, separators=(",", ":")) + "\n")
        f.flush()


def read_json(path: Path):
    return json.loads(path.read_text(encoding="utf-8"))


def write_json_atomic(path: Path, obj: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(json.dumps(obj, ensure_ascii=False, indent=1), encoding="utf-8")
    os.replace(tmp, path)


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def count_lines(path: Path) -> int:
    if not path.exists():
        return 0
    return sum(1 for ln in path.read_text(encoding="utf-8").splitlines() if ln.strip())


def latest_run_id() -> str | None:
    idx = ROOT / "out" / "runs" / "index.jsonl"
    if not idx.exists():
        return None
    last = None
    for line in idx.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            rid = json.loads(line).get("run_id")
        except ValueError:
            continue
        if rid:
            last = rid
    return last


def sanitize_args(args: dict) -> dict:
    """检查点/日志里不留绝对路径：路径类参数只记文件名。"""
    out = {}
    for k, v in (args or {}).items():
        if k in ("input", "secondary", "out_ply") and isinstance(v, str):
            out[k] = os.path.basename(v.replace("\\", "/"))
        elif isinstance(v, str):
            out[k] = v[:160]
        elif isinstance(v, dict):
            out[k] = {kk: (vv if isinstance(vv, (int, float, bool)) or vv is None else str(vv)[:60])
                      for kk, vv in list(v.items())[:24]}
        else:
            out[k] = v
    return out


def resolve_path(path: str, ctx: dict):
    cur = ctx
    for tok in str(path).split("."):
        if isinstance(cur, list):
            try:
                cur = cur[int(tok)]
            except (ValueError, IndexError):
                return None
        elif isinstance(cur, dict):
            cur = cur.get(tok)
        else:
            return None
        if cur is None:
            return None
    return cur


def resolve_args(value, ctx: dict):
    if isinstance(value, str):
        if value.startswith("$"):
            return resolve_path(value[1:], ctx)
        return value
    if isinstance(value, dict):
        return {k: resolve_args(v, ctx) for k, v in value.items()}
    if isinstance(value, list):
        return [resolve_args(v, ctx) for v in value]
    return value


# ---------------------------------------------------------------------------
# MCP 客户端（stdio JSON-RPC 2.0）
# ---------------------------------------------------------------------------
class McpClient:
    def __init__(self, root: Path, read_only: bool, caller: str):
        cmd = [sys.executable, str(SERVER), "--root", str(root), "--caller", caller]
        if read_only:
            cmd.append("--read-only")
        self.p = subprocess.Popen(cmd, cwd=str(root), stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.n = 0
        self._closed = False
        self.request("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                    "clientInfo": {"name": "pcdv-agent", "version": VERSION}})

    def request(self, method: str, params=None):
        self.n += 1
        msg = {"jsonrpc": "2.0", "id": self.n, "method": method}
        if params is not None:
            msg["params"] = params
        self.p.stdin.write((json.dumps(msg, ensure_ascii=False) + "\n").encode("utf-8"))
        self.p.stdin.flush()
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise RuntimeError("MCP server 提前关闭了 stdout")
            line = line.strip()
            if not line:
                continue
            try:
                obj = json.loads(line.decode("utf-8"))
            except ValueError:
                continue
            if obj.get("id") == self.n:
                return obj

    def call(self, tool: str, args=None) -> dict:
        r = self.request("tools/call", {"name": tool, "arguments": args or {}})
        if "error" in r:
            return {"rpc_error": r["error"]}
        res = r.get("result") or {}
        try:
            payload = json.loads(res["content"][0]["text"])
        except (KeyError, IndexError, TypeError, ValueError):
            payload = {"raw": str(res)[:400]}
        return {"is_error": bool(res.get("isError")), "payload": payload}

    def close(self) -> None:
        if self._closed:
            return
        self._closed = True
        try:
            if self.p.stdin:
                self.p.stdin.close()
        except Exception:
            pass
        try:
            self.p.wait(timeout=5)
        except Exception:
            try:
                self.p.kill()
            except Exception:
                pass


# ---------------------------------------------------------------------------
# 确定性规划器
# ---------------------------------------------------------------------------
def _step(title: str, tool: str, arguments=None, risk: str = "read", key: str = "",
          skip_if_missing=None, repeat=None) -> dict:
    return {"title": title, "tool": tool, "arguments": arguments or {}, "risk": risk,
            "key": key or tool, "skip_if_missing": skip_if_missing or [], "repeat": repeat}


def infer_algo(goal: str, opts) -> str:
    if getattr(opts, "algo", ""):
        return opts.algo
    g = (goal or "").lower()
    for kw, algo in ALGO_HINTS:
        if kw in g:
            return algo
    return "defect.surface-residual"


def infer_input(algo: str, opts) -> str:
    if getattr(opts, "input", ""):
        return opts.input
    if "multimodal" in algo:
        return "samples/industrial/weld_scan.xyz"
    return DEFAULT_INPUT.get(algo.split(".")[0], "samples/industrial/flange_pipe.xyz")


def infer_secondary(algo: str, opts) -> str | None:
    if getattr(opts, "secondary", ""):
        return opts.secondary
    return DEFAULT_SECONDARY.get(algo.split(".")[0])


def _plan_run(goal: str, opts):
    algo = infer_algo(goal, opts)
    inp = infer_input(algo, opts)
    sec = infer_secondary(algo, opts)
    prefix = algo.split(".")[0]
    steps = [
        _step("查询算法清单（确认家族与可用后端）", "list_algorithms",
              {"query": prefix if not getattr(opts, "algo", "") else algo}, key="algos"),
        _step(f"读取 {algo} 参数 schema 与验收规则", "get_algorithm", {"algo_id": algo}, key="algo"),
    ]
    sub_args = {"algo_id": algo, "input": inp, "backend": getattr(opts, "backend", "ort"),
                "full_hash": bool(getattr(opts, "full_hash", False))}
    if sec:
        sub_args["secondary"] = sec
    if getattr(opts, "params", None):
        sub_args["params"] = opts.params
    if getattr(opts, "preset", ""):
        sub_args["preset"] = opts.preset
    if getattr(opts, "overrides", None):
        sub_args["overrides"] = opts.overrides
    steps.append(_step(f"提交推理 {algo}（source=mcp，异步作业）", "submit_run", sub_args,
                       risk="write", key="job"))
    steps.append(_step("轮询作业直到结束（job poll）", "job",
                       {"job_id": "$job.job_id", "action": "poll"}, key="job",
                       skip_if_missing=["job.job_id"],
                       repeat={"until_terminal": True,
                               "max_seconds": int(getattr(opts, "wait_seconds", 30) or 30),
                               "interval": 0.3}))
    steps.append(_step("读取运行工单、判定与 digest", "get_run", {"run_id": "$job.run_id"},
                       key="run", skip_if_missing=["job.run_id"]))
    return "run", f"提交一次推理（{algo}）并读取工单与判定；写步骤 submit_run 需审批", steps


def _plan_compare(goal: str, opts):
    steps = [
        _step("取最近 2 条运行记录", "list_runs", {"limit": 2}, key="runs"),
        _step("对比两条运行的 digest 三态与差异", "compare_runs",
              {"run_id_a": "$runs.0.run_id", "run_id_b": "$runs.1.run_id"}, key="compare",
              skip_if_missing=["runs.0.run_id", "runs.1.run_id"]),
    ]
    return "compare", "对比最近两条运行（只读）：digest 三态 + 参数/输入/指标差异", steps


def _plan_status(goal: str, opts):
    steps = [
        _step("查看最近 5 条运行记录", "list_runs", {"limit": 5}, key="runs"),
        _step("列出报告页与摘要", "list_reports", {}, key="reports"),
    ]
    return "status", "只读概览：最近运行 + 报告清单", steps


def _plan_build(goal: str, opts):
    steps = [
        _step("先看现有报告页", "list_reports", {}, key="reports_before"),
        _step("重算评测并重建 HTML 报告", "build_reports", {}, risk="write", key="reports"),
    ]
    return "build_reports", "重算评测（eval_metrics）并重建全部报告页；写步骤 build_reports 需审批", steps


def _plan_discovery(goal: str, opts):
    kw = next((k for k in DISCOVERY_KEYWORDS if k in (goal or "")), "")
    steps = [
        _step("按关键词查算法", "list_algorithms", {"query": kw} if kw else {}, key="algos"),
        _step("查看最近 3 条运行", "list_runs", {"limit": 3}, key="runs"),
    ]
    return "discovery", "未匹配到写操作模板，仅做只读发现（算法关键词 + 最近运行）", steps


def build_plan(goal: str, opts):
    g = (goal or "").lower()
    if any(k in g for k in ("对比", "比较", "compare", "diff")):
        return _plan_compare(goal, opts)
    if any(k in g for k in ("报告", "report")) and any(
            k in g for k in ("重建", "重新", "生成", "刷新", "build", "更新")):
        return _plan_build(goal, opts)
    if any(k in g for k in ("跑", "执行", "推理", "检测", "run", "submit", "试一下")):
        return _plan_run(goal, opts)
    if any(k in g for k in ("历史", "状态", "最近", "列表", "status", "list", "查看", "看看")):
        return _plan_status(goal, opts)
    return _plan_discovery(goal, opts)


# ---------------------------------------------------------------------------
# Agent 主流程
# ---------------------------------------------------------------------------
class Agent:
    def __init__(self, opts, mode: str):
        self.opts = opts
        self.mode = mode  # plan | act
        self.root = ROOT
        self.sid = "agent-" + utc_tag() + "-" + os.urandom(2).hex()
        self.session_dir = self.root / "out" / "agent" / self.sid
        self.session_dir.mkdir(parents=True, exist_ok=True)
        self.cp_dir = self.session_dir / "checkpoints"
        self.transcript_path = self.session_dir / "transcript.jsonl"
        self.state_path = self.session_dir / "state.json"
        self.telemetry_path = self.root / "out" / "telemetry" / "events.jsonl"
        self.user_id = os.environ.get("PCDV_USER_ID") or "local"
        self.ctx = {}
        self.checkpoints = []
        self.state = {
            "session_id": self.sid,
            "mode": mode,
            "goal": opts.goal,
            "current_run_id": latest_run_id(),
            "created_at": iso_now(),
            "updated_at": iso_now(),
            "last_checkpoint": None,
        }
        write_json_atomic(self.state_path, self.state)
        self.client = McpClient(self.root, read_only=(mode == "plan"), caller="pcdv-agent")

    # ---- 落盘事件 ----
    def emit(self, event: str, **props) -> None:
        line = {"ts": iso_now(), "event": event, "version": VERSION,
                "user_id": self.user_id, "session_id": self.sid}
        line.update(props)
        append_jsonl(self.transcript_path, line)
        if event in TELEMETRY_EVENTS:
            append_jsonl(self.telemetry_path, line)

    def _save_state(self) -> None:
        self.state["updated_at"] = iso_now()
        write_json_atomic(self.state_path, self.state)

    # ---- 检查点 ----
    def new_checkpoint(self, step: dict) -> dict:
        self.cp_dir.mkdir(parents=True, exist_ok=True)
        idx = len(list(self.cp_dir.glob("cp-*.json"))) + 1
        cp_id = f"cp-{idx:02d}"
        backup_root = self.cp_dir / cp_id / "files"
        targets = []
        if step["tool"] == "build_reports":
            rep = self.root / "reports"
            targets = sorted(rep.glob("*.html"))
            extra = [rep / "eval.json", rep / "iterations.json"]
            targets += [p for p in extra if p.exists()]
            targets += sorted((rep / "raw").glob("instances_*.jsonl"))
        # submit_run / job(cancel)：只新增 run/job 目录，不改写既有文件 → 只备份指针
        backup = {}
        for p in targets:
            if not p.exists():
                continue
            rel = p.relative_to(self.root).as_posix()
            dst = backup_root / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(p, dst)
            backup[rel] = sha256_file(p)
        cp = {
            "cp_id": cp_id,
            "session_id": self.sid,
            "created_at": iso_now(),
            "step_id": step["id"],
            "tool": step["tool"],
            "args": sanitize_args(step.get("arguments") or {}),
            "before": {
                "current_run_id": self.state.get("current_run_id"),
                "runs_index_lines": count_lines(self.root / "out" / "runs" / "index.jsonl"),
                "backup": backup,
            },
            "note": "恢复时回灌备份文件并把 current_run_id 指针拨回；运行记录与 transcript 只追加不回滚",
        }
        write_json_atomic(self.cp_dir / f"{cp_id}.json", cp)
        self.state["last_checkpoint"] = cp_id
        self._save_state()
        self.emit("checkpoint_created", cp_id=cp_id, step_id=step["id"], tool=step["tool"],
                  backup_files=sorted(backup.keys()), current_run_id=cp["before"]["current_run_id"])
        return cp

    # ---- 审批 ----
    def _approval_lines(self, step: dict) -> list[str]:
        tool = step["tool"]
        args = step.get("arguments") or {}
        if tool == "submit_run":
            params = args.get("params") or {}
            p_txt = "、".join(f"{k}={v}" for k, v in params.items()) if params else "默认（未覆盖）"
            return [
                f"算法：{args.get('algo_id')}  后端：{args.get('backend', 'ort')}  full_hash：{bool(args.get('full_hash'))}",
                f"参数变更：{p_txt}",
                f"样本：{os.path.basename(str(args.get('input', '')))}"
                + (f" + {os.path.basename(str(args.get('secondary')))}" if args.get("secondary") else "") + "（只读，不修改）",
                "文件清单：新增 out/runs/<run_id>/run.json、out/runs/index.jsonl 追加一行、out/mcp_jobs/<job_id>/job.json",
            ]
        if tool == "build_reports":
            return [
                "变更文件：重写 reports/*.html（全部页面）、reports/eval.json、reports/raw/instances_*.jsonl",
                "不变更：算法、模型、点云样本与 out/runs 工单；检查点已备份将被改写的报告与评测文件",
            ]
        if tool == "job" and (args.get("action") or "poll") == "cancel":
            return [f"将终止运行中作业 {args.get('job_id')}（不产生 run 工单）"]
        return [f"工具 {tool}：{json.dumps(sanitize_args(args), ensure_ascii=False)}"]

    def approve(self, step: dict):
        lines = self._approval_lines(step)
        self.emit("approval_shown", tool=step["tool"], step_id=step["id"], risk="write",
                  summary=" | ".join(lines))
        if getattr(self.opts, "yes", False):
            approved, how = True, "auto_yes"
        else:
            out = sys.stderr if getattr(self.opts, "json", False) else sys.stdout
            out.write(f"\n[审批] 步骤 {step['id']}：{step['title']}\n")
            for ln in lines:
                out.write(f"  - {ln}\n")
            out.write("批准执行？[y/N] ")
            out.flush()
            try:
                ans = sys.stdin.readline() if sys.stdin is not None else ""
            except Exception:
                ans = ""
            approved = ans.strip().lower() in ("y", "yes", "是", "批准", "approve")
            how = "interactive_yes" if approved else ("interactive_no" if ans.strip() else "no_input")
        self.emit("approval_approved" if approved else "approval_rejected",
                  tool=step["tool"], step_id=step["id"], how=how)
        return approved, how

    # ---- 结果摘要 ----
    def _summarize_payload(self, tool: str, payload: dict, attempts: int = 1) -> str:
        if tool == "list_algorithms":
            return f"{payload.get('total')} 个算法命中"
        if tool == "get_algorithm":
            ps = (payload.get("params_schema") or {}).get("params") or []
            return f"{len(ps)} 个参数；验收家族 {(payload.get('algorithm') or {}).get('acceptance', {}).get('family')}"
        if tool == "list_runs":
            return f"返回 {payload.get('returned')} 条（索引共 {payload.get('total_in_index')} 条）"
        if tool == "get_run":
            vr = (payload.get("run") or {}).get("verdict")
            extra = ""
            if isinstance(vr, dict) and vr.get("result") == "unknown" and vr.get("unknown_reason"):
                extra = f"（{vr.get('unknown_reason')}）"
            return (f"{payload.get('run_id')} 判定 {payload.get('verdict_word')}{extra} "
                    f"digest {(payload.get('digest') or {}).get('digest', '')[:12]}…")
        if tool == "compare_runs":
            return payload.get("summary") or payload.get("equivalence_word", "")
        if tool == "list_reports":
            return f"{payload.get('total')} 个报告页"
        if tool == "read_report":
            return f"{payload.get('page')}（{payload.get('total_chars')} 字）"
        if tool == "submit_run":
            return f"job {payload.get('job_id')} 状态 {payload.get('state')}"
        if tool == "job":
            extra = f" run={payload.get('run_id')} 判定={payload.get('verdict_word')}" if payload.get("run_id") else ""
            return f"状态 {payload.get('state')}（poll {attempts} 次）{extra}"
        if tool == "build_reports":
            return f"重建 {len(payload.get('pages') or [])} 个页面"
        return "ok"

    def _store_ctx(self, step: dict, payload: dict) -> None:
        tool = step["tool"]
        self.ctx[step.get("key") or tool] = payload
        if tool == "list_runs":
            self.ctx["runs"] = payload.get("runs") or []
        elif tool in ("submit_run", "job"):
            self.ctx["job"] = payload
        elif tool == "get_run":
            self.ctx["run"] = payload
        elif tool == "compare_runs":
            self.ctx["compare"] = payload
        elif tool == "build_reports":
            self.ctx["reports"] = payload
        elif tool == "list_reports":
            self.ctx["reports"] = payload
        elif tool == "list_algorithms":
            self.ctx["algos"] = payload
        elif tool == "get_algorithm":
            self.ctx["algo"] = payload

    # ---- 执行单步 ----
    def execute_step(self, step: dict) -> dict:
        args = resolve_args(step.get("arguments") or {}, self.ctx)
        missing = [p for p in step.get("skip_if_missing", []) if resolve_path(p, self.ctx) in (None, "")]
        if missing:
            return {"status": "skipped", "detail": f"缺少前置结果：{', '.join(missing)}",
                    "approval": "not_required", "ok": True, "result": None}

        approval = "not_required"
        cp_id = None
        if step["risk"] == "write":
            if self.mode == "plan":
                return {"status": "planned", "approval": "not_requested", "ok": True, "result": None,
                        "detail": "Plan 模式不执行写操作（MCP server 以 --read-only 启动）"}
            cp = self.new_checkpoint(step)
            cp_id = cp["cp_id"]
            self.checkpoints.append(cp_id)
            approved, how = self.approve(step)
            if not approved:
                return {"status": "rejected", "approval": "rejected", "ok": False, "result": None,
                        "cp_id": cp_id, "detail": f"审批未通过（{how}），未执行任何写入"}
            approval = "approved"

        repeat = step.get("repeat") or {}
        max_seconds = int(repeat.get("max_seconds", 30) or 30)
        interval = float(repeat.get("interval", 0.3) or 0.3)
        t0 = time.time()
        attempts = 0
        res = None
        payload = {}
        while True:
            attempts += 1
            res = self.client.call(step["tool"], args)
            if res.get("rpc_error") or res.get("is_error"):
                break
            payload = res.get("payload") or {}
            self._store_ctx(step, payload)
            if not repeat.get("until_terminal") or payload.get("terminal"):
                break
            if time.time() - t0 > max_seconds:
                break
            time.sleep(interval)

        if res.get("rpc_error"):
            err = res["rpc_error"]
            return {"status": "error", "approval": approval, "ok": False, "result": None,
                    "cp_id": cp_id, "error_code": str(err.get("code")),
                    "detail": f"RPC {err.get('code')}：{str(err.get('message', ''))[:200]}"}
        if res.get("is_error"):
            pl = res.get("payload") or {}
            return {"status": "error", "approval": approval, "ok": False, "result": pl, "cp_id": cp_id,
                    "error_code": pl.get("error_code"),
                    "detail": f"{pl.get('error_code')}：{str(pl.get('error', ''))[:200]}"}

        # 当前 run 指针：job 结束/有新 run_id 时推进（失败作业也会落 failed 工单，指针同样推进，可由检查点回拨）
        rid = payload.get("run_id")
        if rid and self.state.get("current_run_id") != rid:
            self.state["current_run_id"] = rid
            self._save_state()

        # 作业终态非 succeeded：pcdv_cli 失败时会留下来 failed 工单，但 MCP 的 job 调用本身仍是 ok；
        # 这里把该步标为 error，保证 CI 从退出码（4）感知失败，而不是把“提交成功”当“推理成功”。
        if step["tool"] == "job" and payload.get("state") in ("failed", "cancelled", "interrupted"):
            st = payload.get("state")
            code = payload.get("error_code") or ("JOB_" + st.upper())
            self.emit("tool_called", step_id=step["id"], tool=step["tool"], ok=False,
                      attempts=attempts, duration_ms=int((time.time() - t0) * 1000))
            return {"status": "error", "approval": approval, "ok": False, "result": payload,
                    "cp_id": cp_id, "error_code": code,
                    "detail": f"作业 {st}（{code}）：{str(payload.get('error') or '')[:200]}"}

        self.emit("tool_called", step_id=step["id"], tool=step["tool"], ok=True,
                  attempts=attempts, duration_ms=int((time.time() - t0) * 1000))
        return {"status": "ok", "approval": approval, "ok": True, "result": payload, "cp_id": cp_id,
                "detail": self._summarize_payload(step["tool"], payload, attempts)}

    # ---- 会话主流程 ----
    def run(self) -> int:
        opts = self.opts
        self.emit("agent_session_started", mode=self.mode, goal=opts.goal,
                  yes=bool(getattr(opts, "yes", False)))
        template, note, steps = build_plan(opts.goal, opts)
        self.emit("plan_created", template=template, note=note,
                  steps=[{"id": i, "tool": s["tool"], "risk": s["risk"], "title": s["title"]}
                         for i, s in enumerate(steps, 1)])
        if not getattr(opts, "json", False):
            mode_txt = "Plan（只读）" if self.mode == "plan" else "Act（可写，写步骤需审批）"
            print(f"[会话] {self.sid}  模式={mode_txt}")
            print(f"[目标] {opts.goal} → 模板 {template}：{note}")

        results = []
        for i, s in enumerate(steps, 1):
            s["id"] = i
            self.emit("step_started", step_id=i, tool=s["tool"], risk=s["risk"])
            r = self.execute_step(s)
            r.update({"id": i, "tool": s["tool"], "risk": s["risk"], "title": s["title"]})
            results.append(r)
            self.emit("step_finished", step_id=i, tool=s["tool"], status=r["status"], ok=r["ok"])
            if not getattr(opts, "json", False):
                tag = {"ok": "完成", "rejected": "已拒绝", "skipped": "跳过",
                       "planned": "计划未执行", "error": "失败"}.get(r["status"], r["status"])
                line = f"[{tag}] {i}. {s['title']}（{s['tool']}）"
                if r.get("detail"):
                    line += f" — {r['detail']}"
                print(line)

        summary = self._build_summary(template, note, results)
        self.emit("session_finished", template=template, ok=summary["ok"], steps=len(results),
                  checkpoints=self.checkpoints, run_id=summary.get("run_id"))
        self.client.close()
        if getattr(opts, "json", False):
            print(json.dumps(summary, ensure_ascii=False))
        else:
            self._print_summary(summary)
        return summary["exit_code"]

    def _build_summary(self, template: str, note: str, results: list) -> dict:
        job = self.ctx.get("job") or {}
        run_pack = self.ctx.get("run") or {}
        run_obj = run_pack.get("run") if isinstance(run_pack.get("run"), dict) else {}
        cmp_ = self.ctx.get("compare") or {}
        rep = self.ctx.get("reports") or {}
        run_id = job.get("run_id") or run_obj.get("run_id") or run_pack.get("run_id")
        verdict = job.get("verdict") or run_pack.get("verdict")
        verdict_word = job.get("verdict_word") or run_pack.get("verdict_word")
        # run.json 的 verdict 是对象（result/unknown_reason/…）；index 摘要是字符串
        vobj = run_obj.get("verdict") if isinstance(run_obj.get("verdict"), dict) else {}
        if isinstance(verdict, dict):
            vobj = vobj or verdict
            verdict = verdict.get("result")
        unknown_reason = (vobj.get("unknown_reason") if verdict == "unknown" else None) or job.get("unknown_reason")
        errors = [r for r in results if r["status"] == "error"]
        rejected = [r for r in results if r["status"] == "rejected"]
        exit_code = 4 if errors else (3 if rejected else 0)
        steps_out = []
        for r in results:
            steps_out.append({
                "id": r["id"], "tool": r["tool"], "risk": r["risk"], "title": r["title"],
                "status": r["status"], "approval": r["approval"], "ok": r["ok"],
                "detail": (r.get("detail") or "")[:300],
                "cp_id": r.get("cp_id"), "error_code": r.get("error_code"),
            })
        return {
            "ok": exit_code == 0,
            "exit_code": exit_code,
            "mode": self.mode,
            "session_id": self.sid,
            "goal": self.opts.goal,
            "template": template,
            "note": note,
            "steps": steps_out,
            "result": {
                "run_id": run_id,
                "verdict": verdict,
                "verdict_word": verdict_word,
                "unknown_reason": unknown_reason,
                "equivalence": cmp_.get("equivalence"),
                "equivalence_word": cmp_.get("equivalence_word"),
                "compare_summary": cmp_.get("summary"),
                "pages": rep.get("pages") or [],
                "current_run_id": self.state.get("current_run_id"),
            },
            "checkpoints": self.checkpoints,
            "transcript": (self.session_dir / "transcript.jsonl").relative_to(self.root).as_posix(),
            "state_file": self.state_path.relative_to(self.root).as_posix(),
        }

    def _print_summary(self, summary: dict) -> None:
        res = summary["result"]
        print(f"[结果] ok={summary['ok']} exit={summary['exit_code']}")
        if res.get("run_id"):
            extra = f"（未知原因：{res['unknown_reason']}）" if res.get("unknown_reason") else ""
            print(f"  run_id={res['run_id']} 判定={res.get('verdict_word') or res.get('verdict')}{extra}")
        if res.get("equivalence"):
            print(f"  对比={res.get('equivalence_word')}（{res.get('compare_summary', '')}）")
        if res.get("pages"):
            print(f"  报告页 {len(res['pages'])} 个")
        print(f"  当前 run 指针={res.get('current_run_id')} 检查点={summary['checkpoints'] or '无'}")
        print(f"  transcript={summary['transcript']}")


# ---------------------------------------------------------------------------
# 检查点恢复（--restore）
# ---------------------------------------------------------------------------
def _find_checkpoints(cp_id: str, session: str = ""):
    """cp_id 按会话独立编号（cp-01…），跨会话可能重名 → 收集全部候选，由调用方取最新。"""
    pat = f"*/checkpoints/{cp_id}.json"
    found = sorted((ROOT / "out" / "agent").glob(pat))
    if session:
        s = session.strip()
        found = [p for p in found if p.parent.parent.name == s or p.parent.parent.name.endswith(s)]
    return found


def cmd_restore(cp_id: str, as_json: bool, session: str = "") -> int:
    found = _find_checkpoints(cp_id, session)
    if not found:
        where = f"会话 {session} 下" if session else "查找 out/agent/*/checkpoints/"
        payload = {"ok": False, "exit_code": 5, "error_code": "CHECKPOINT_NOT_FOUND",
                   "error": f"未找到检查点 {cp_id}（{where}）"}
        print(json.dumps(payload, ensure_ascii=False) if as_json else payload["error"])
        return 5
    # 同一 cp_id 存在于多个会话时，取 created_at 最新的那个（最新会话优先）
    scored = []
    for p in found:
        try:
            obj = read_json(p)
        except (OSError, ValueError):
            continue
        if isinstance(obj, dict):
            scored.append((str(obj.get("created_at") or ""), p.as_posix(), p, obj))
    if not scored:
        payload = {"ok": False, "exit_code": 5, "error_code": "CHECKPOINT_INVALID",
                   "error": "检查点解析失败：文件不是合法 JSON 对象"}
        print(json.dumps(payload, ensure_ascii=False) if as_json else payload["error"])
        return 5
    scored.sort(key=lambda t: (t[0], t[1]))
    cp_path, cp = scored[-1][2], scored[-1][3]
    other_matches = len(scored) - 1
    session_dir = cp_path.parent.parent
    backup_dir = cp_path.parent / cp["cp_id"] / "files"
    before = cp.get("before") or {}
    restored = []
    for rel, sha in sorted((before.get("backup") or {}).items()):
        src = backup_dir / rel
        dst = ROOT / rel
        if not src.exists():
            payload = {"ok": False, "exit_code": 5, "error_code": "BACKUP_MISSING",
                       "error": f"检查点备份文件缺失：{rel}"}
            print(json.dumps(payload, ensure_ascii=False) if as_json else payload["error"])
            return 5
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src, dst)
        actual = sha256_file(dst)
        if actual != sha:
            payload = {"ok": False, "exit_code": 5, "error_code": "RESTORE_HASH_MISMATCH",
                       "error": f"恢复后校验不一致：{rel}"}
            print(json.dumps(payload, ensure_ascii=False) if as_json else payload["error"])
            return 5
        restored.append(rel)

    state_path = session_dir / "state.json"
    state = read_json(state_path) if state_path.exists() else {"session_id": cp.get("session_id")}
    previous_pointer = state.get("current_run_id")
    state["session_id"] = state.get("session_id") or cp.get("session_id")
    state["current_run_id"] = before.get("current_run_id")
    state["last_checkpoint"] = cp["cp_id"]
    state["last_restored"] = cp["cp_id"]
    state["updated_at"] = iso_now()
    write_json_atomic(state_path, state)

    line = {"ts": iso_now(), "event": "checkpoint_restored", "version": VERSION,
            "user_id": os.environ.get("PCDV_USER_ID") or "local",
            "session_id": state.get("session_id"), "cp_id": cp["cp_id"],
            "restored_files": restored, "current_run_id": state["current_run_id"],
            "note": "transcript 只追加不删除，历史日志保留可读"}
    append_jsonl(session_dir / "transcript.jsonl", line)
    append_jsonl(ROOT / "out" / "telemetry" / "events.jsonl", line)

    payload = {
        "ok": True,
        "exit_code": 0,
        "cp_id": cp["cp_id"],
        "session_id": state.get("session_id"),
        "tool": cp.get("tool"),
        "restored_files": restored,
        "current_run_id": state["current_run_id"],
        "previous_run_id": previous_pointer,
        "matched_checkpoints": len(scored),
        "other_matches": other_matches,
        "transcript": (session_dir / "transcript.jsonl").relative_to(ROOT).as_posix(),
        "state_file": state_path.relative_to(ROOT).as_posix(),
    }
    if as_json:
        print(json.dumps(payload, ensure_ascii=False))
    else:
        print(f"[恢复] {cp['cp_id']}（会话 {state.get('session_id')}）：回灌 {len(restored)} 个文件，当前 run 指针 "
              f"{previous_pointer} → {state['current_run_id']}")
        if other_matches:
            print(f"  注意：同 id 检查点在 {len(scored)} 个会话中存在，已取最新；可用 --session <id> 精确指定")
        print(f"  transcript={payload['transcript']}")
    return 0


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------
def parse_args(argv=None):
    ap = argparse.ArgumentParser(description="CloudSentry 确定性 Agent（Plan/Act + 审批 + 检查点）")
    ap.add_argument("--goal", default="", help="自然语言目标（如：跑一次缺陷检测 / 对比最近两次运行 / 重建报告）")
    ap.add_argument("--plan-only", action="store_true", help="Plan 模式：只读，写步骤只展示不执行")
    ap.add_argument("--yes", action="store_true", help="Act 模式下自动批准写操作（默认需人工 y/N）")
    ap.add_argument("--json", action="store_true", help="stdout 只输出一份 JSON 摘要")
    ap.add_argument("--input", default="", help="覆盖输入点云（仓内相对路径）")
    ap.add_argument("--secondary", default="", help="覆盖 secondary / GT 点云路径")
    ap.add_argument("--algo", default="", help="覆盖算法 id")
    ap.add_argument("--params", default="", help="参数覆盖 JSON，如 '{\"defect_depth\":0.2}'")
    ap.add_argument("--preset", default="", help="参数预设名")
    ap.add_argument("--overrides", default="", help="阈值覆盖 JSON，如 '{\"f1\":0.8}'")
    ap.add_argument("--backend", default="ort", choices=["ort", "torch", "trt", "open3d"])
    ap.add_argument("--full-hash", action="store_true", help="强制全量哈希（--full-hash）")
    ap.add_argument("--wait-seconds", type=int, default=30, help="轮询作业的最长等待秒数（默认 30）")
    ap.add_argument("--restore", default="", help="恢复指定检查点，如 --restore cp-01")
    ap.add_argument("--session", default="", help="配合 --restore 使用：指定会话 id（或其后缀），默认取最新会话")
    return ap.parse_args(argv)


def _parse_json_obj(text: str, name: str):
    text = (text or "").strip()
    if not text:
        return None
    try:
        obj = json.loads(text)
    except ValueError as exc:
        raise ValueError(f"{name} 不是合法 JSON：{exc}")
    if not isinstance(obj, dict):
        raise ValueError(f"{name} 必须是 JSON 对象")
    return obj


def main(argv=None) -> int:
    ns = parse_args(argv)
    if ns.restore:
        return cmd_restore(ns.restore, ns.json, ns.session)
    if not (ns.goal or "").strip():
        msg = {"ok": False, "exit_code": 2, "error_code": "USAGE",
               "error": "缺少 --goal（或 --restore <cp_id>）"}
        print(json.dumps(msg, ensure_ascii=False) if ns.json else "用法：--goal \"...\" [--plan-only|--yes|--json] 或 --restore cp-01")
        return 2
    try:
        ns.params = _parse_json_obj(ns.params, "--params")
        ns.overrides = _parse_json_obj(ns.overrides, "--overrides")
    except ValueError as exc:
        msg = {"ok": False, "exit_code": 2, "error_code": "USAGE", "error": str(exc)}
        print(json.dumps(msg, ensure_ascii=False) if ns.json else str(exc))
        return 2
    mode = "plan" if ns.plan_only else "act"
    agent = Agent(ns, mode)
    try:
        return agent.run()
    finally:
        agent.client.close()


if __name__ == "__main__":
    sys.exit(main())
