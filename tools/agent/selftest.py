#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""tools/agent/selftest.py — 对 pcdv_agent.py 做端到端自检（真实起 MCP server + CLI 作业）。

覆盖（对应 PRD §8G 验收：Plan 零写入 / Act 写操作先展示再审批 / Reject 后状态一致 /
Restore 恢复文件与 run 指针且日志保留 / --json 退出码与机器可读摘要）：
  - Plan 模式：只读，写步骤 planned，run/job/索引/报告页零写入，不产生检查点
  - Act --yes：submit_run 前建 checkpoint(cp-01) → poll 到 succeeded → get_run，
    run 工单 source=mcp、session_id=mcp-*，state.current_run_id 推进
  - 审批拒绝（stdin "n" / 空输入）：exit 3，不产生 run/job，报告文件不变
  - 交互批准（stdin "y"）：exit 0，提示走 stderr 不污染 --json stdout
  - 只读模板（compare / status / discovery）：无检查点、无审批
  - 重建报告：checkpoints 备份 reports/*.html + eval.json + iterations.json + raw 实例
  - --restore：同 id 检查点多会话时取最新；回灌文件 sha256 校验一致；run 指针回拨；
    日志与工单只追加不回滚；--session 精确指定
  - 错误路径：CHECKPOINT_NOT_FOUND exit 5、缺少 --goal / 非法 JSON exit 2
  - transcript / telemetry 事件齐全、字段完整、不含绝对路径

用法：python tools/agent/selftest.py
退出码：0 全绿；1 存在 FAIL。
"""
from __future__ import annotations

import hashlib
import json
import re
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
AGENT = HERE / "pcdv_agent.py"

RUNS_DIR = ROOT / "out" / "runs"
JOBS_DIR = ROOT / "out" / "mcp_jobs"
AGENT_DIR = ROOT / "out" / "agent"
REPORTS = ROOT / "reports"
INDEX = RUNS_DIR / "index.jsonl"
TELEMETRY = ROOT / "out" / "telemetry" / "events.jsonl"
RUN_ID_RE = re.compile(r"^r-\d{8}-\d{6}-[0-9a-f]{4}$")
JOB_ID_RE = re.compile(r"^j-\d{8}-\d{6}-[0-9a-f]{4}$")
REQUIRED_TELEMETRY = {"agent_session_started", "approval_shown", "approval_approved",
                      "approval_rejected", "checkpoint_restored"}

results = []
created_sids = []


def check(name: str, cond, detail: str = "") -> bool:
    ok = bool(cond)
    results.append((name, ok, str(detail)))
    tail = f" — {detail}" if detail else ""
    print(f"[{'PASS' if ok else 'FAIL'}] {name}{tail}")
    return ok


def count_lines(path: Path) -> int:
    if not path.exists():
        return 0
    try:
        return sum(1 for ln in path.read_text(encoding="utf-8", errors="replace").splitlines() if ln.strip())
    except OSError:
        return 0


def count_dirs(base: Path, prefix: str) -> int:
    if not base.exists():
        return 0
    return sum(1 for p in base.iterdir() if p.is_dir() and p.name.startswith(prefix))


def sha(path: Path) -> str:
    try:
        return hashlib.sha256(path.read_bytes()).hexdigest()
    except OSError:
        return ""


def snap() -> dict:
    return {
        "runs": count_dirs(RUNS_DIR, "r-"),
        "jobs": count_dirs(JOBS_DIR, "j-"),
        "index": count_lines(INDEX),
        "eval_json": sha(REPORTS / "eval.json"),
        "eval_html": sha(REPORTS / "eval.html"),
        "index_html": sha(REPORTS / "index.html"),
    }


def run_agent(args, stdin_text=None, timeout=240) -> dict:
    t0 = time.time()
    p = subprocess.run([sys.executable, str(AGENT)] + list(args), cwd=str(ROOT),
                       input=stdin_text, capture_output=True, text=True,
                       encoding="utf-8", errors="replace", timeout=timeout)
    out = (p.stdout or "").strip()
    single = None
    js = None
    if "--json" in args:
        lines = [ln for ln in out.splitlines() if ln.strip()]
        single = len(lines) == 1
        try:
            js = json.loads(out)
        except ValueError:
            js = None
        if js is not None and isinstance(js, dict) and js.get("session_id"):
            created_sids.append(js["session_id"])
    return {"rc": p.returncode, "out": out, "err": (p.stderr or "").strip(), "js": js,
            "single": single, "seconds": round(time.time() - t0, 2)}


def read_json(path: Path):
    return json.loads(path.read_text(encoding="utf-8"))


def read_lines(path: Path) -> list:
    if not path.exists():
        return []
    out = []
    for ln in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if not ln.strip():
            continue
        try:
            out.append(json.loads(ln))
        except ValueError:
            out.append({"__raw__": ln})
    return out


def transcript(sid: str) -> list:
    return read_lines(AGENT_DIR / sid / "transcript.jsonl")


def events(rows: list) -> list:
    return [r.get("event") for r in rows]


def step_of(js: dict, tool: str, nth: int = 0) -> dict:
    hits = [s for s in (js or {}).get("steps", []) if s.get("tool") == tool]
    return hits[nth] if len(hits) > nth else {}


def main() -> int:
    print("=" * 72)
    print("Agent selftest：Plan/Act + 审批 + 检查点 + JSON 摘要")
    print("=" * 72)

    s0 = snap()
    tele_base = count_lines(TELEMETRY)

    # ------------------------------------------------------------------ A Plan（run）
    r = run_agent(["--goal", "跑一次缺陷检测", "--plan-only", "--json"])
    js = r["js"] or {}
    check("Plan：exit 0 且 stdout 为单份 JSON", r["rc"] == 0 and js and r["single"],
          f"rc={r['rc']} single={r['single']}")
    check("Plan：模板 run，步骤=list_algorithms/get_algorithm/submit_run/job/get_run",
          js.get("template") == "run"
          and [s.get("tool") for s in js.get("steps", [])] == ["list_algorithms", "get_algorithm", "submit_run", "job", "get_run"],
          str([s.get("tool") for s in js.get("steps", [])]))
    sub = step_of(js, "submit_run")
    check("Plan：写步骤 submit_run=planned（approval=not_requested，未执行）",
          sub.get("status") == "planned" and sub.get("approval") == "not_requested" and sub.get("ok") is True,
          f"status={sub.get('status')} approval={sub.get('approval')}")
    check("Plan：读写工具已就绪（list_algorithms/get_algorithm 有结果）",
          step_of(js, "list_algorithms").get("status") == "ok"
          and step_of(js, "get_algorithm").get("status") == "ok")
    check("Plan：job/get_run 因缺前置 job_id 被跳过",
          step_of(js, "job").get("status") == "skipped" and step_of(js, "get_run").get("status") == "skipped"
          and "job.job_id" in (step_of(js, "job").get("detail") or ""),
          step_of(js, "job").get("detail"))
    check("Plan：不产生检查点", js.get("checkpoints") == [], str(js.get("checkpoints")))
    sid_plan = js.get("session_id") or ""
    st_plan = read_json(AGENT_DIR / sid_plan / "state.json") if sid_plan else {}
    check("Plan：state.json mode=plan 且当前 run 指针指向历史最新 run",
          st_plan.get("mode") == "plan" and (st_plan.get("current_run_id") or "").startswith("r-"),
          f"mode={st_plan.get('mode')} ptr={st_plan.get('current_run_id')}")
    s1 = snap()
    check("Plan：零写入（run/job 数、索引行数、报告页哈希均不变）", s0 == s1, f"{s0} -> {s1}")

    tr = transcript(sid_plan)
    check("Plan：transcript 记录 agent_session_started → plan_created → step_* → session_finished",
          events(tr)[:2] == ["agent_session_started", "plan_created"]
          and events(tr)[-1] == "session_finished"
          and events(tr).count("step_finished") == 5,
          str(events(tr)))
    tc_plan = [t for t in tr if t.get("event") == "tool_called"]
    check("Plan：只读工具调用已落 transcript（tool_called），写工具未调用",
          len(tc_plan) >= 2 and all(t.get("tool") not in ("submit_run", "build_reports") for t in tc_plan),
          f"{len(tc_plan)} 次")

    # ------------------------------------------------------------------ B Plan（build）
    r = run_agent(["--goal", "重建报告", "--plan-only", "--json"])
    js = r["js"] or {}
    check("Plan(build)：模板 build_reports，build_reports=planned",
          r["rc"] == 0 and js.get("template") == "build_reports"
          and step_of(js, "build_reports").get("status") == "planned", f"rc={r['rc']}")
    s2 = snap()
    check("Plan(build)：零写入（报告页与 eval.json 未被重写）", s1 == s2, f"{s1} -> {s2}")

    # ------------------------------------------------------------------ C Act --yes（run）
    r = run_agent(["--goal", "跑一次缺陷检测", "--yes", "--json"])
    js = r["js"] or {}
    check("Act：exit 0 且 stdout 为单份 JSON", r["rc"] == 0 and js and r["single"],
          f"rc={r['rc']} single={r['single']} seconds={r['seconds']}")
    check("Act：模板 run，5 步 ok，ok=true，exit_code=0",
          js.get("ok") is True and js.get("exit_code") == 0 and js.get("template") == "run"
          and [s.get("status") for s in js.get("steps", [])] == ["ok"] * 5,
          str([s.get("status") for s in js.get("steps", [])]))
    sub = step_of(js, "submit_run")
    check("Act：submit_run 经审批（approval=approved）并带检查点 cp-01",
          sub.get("approval") == "approved" and sub.get("cp_id") == "cp-01"
          and bool(JOB_ID_RE.match((sub.get("detail") or "").split("job ")[-1].split(" ")[0])),
          f"approval={sub.get('approval')} cp={sub.get('cp_id')}")
    job_step = step_of(js, "job")
    run_id = (js.get("result") or {}).get("run_id")
    check("Act：job 轮询到 succeeded 并带出 run_id",
          job_step.get("status") == "ok" and "succeeded" in (job_step.get("detail") or "")
          and bool(RUN_ID_RE.match(run_id or "")),
          f"detail={job_step.get('detail')} run_id={run_id}")
    check("Act：get_run 读回工单与 digest",
          step_of(js, "get_run").get("status") == "ok"
          and run_id in (step_of(js, "get_run").get("detail") or ""),
          step_of(js, "get_run").get("detail"))
    res = js.get("result") or {}
    check("Act：result 摘要含 run_id/verdict/verdict_word/unknown_reason/current_run_id",
          res.get("run_id") == run_id and res.get("verdict") in ("pass", "fail", "unknown")
          and bool(res.get("verdict_word")) and res.get("current_run_id") == run_id
          and "unknown_reason" in res,
          f"verdict={res.get('verdict')} reason={res.get('unknown_reason')}")
    check("Act：checkpoints=['cp-01'] 且 transcript/state_file 路径存在",
          js.get("checkpoints") == ["cp-01"]
          and (ROOT / (js.get("transcript") or "x")).exists()
          and (ROOT / (js.get("state_file") or "x")).exists(),
          str(js.get("checkpoints")))
    s_run = js.get("session_id") or ""
    st_run = read_json(AGENT_DIR / s_run / "state.json") if s_run else {}
    check("Act：state.current_run_id 推进到新 run，last_checkpoint=cp-01",
          st_run.get("current_run_id") == run_id and st_run.get("last_checkpoint") == "cp-01",
          f"ptr={st_run.get('current_run_id')} last_cp={st_run.get('last_checkpoint')}")
    run_json = RUNS_DIR / (run_id or "x") / "run.json"
    rr = read_json(run_json) if run_json.exists() else {}
    check("Act：工单 run.json 存在，source=mcp、session_id=mcp-*、algo=defect.surface-residual",
          rr.get("source") == "mcp" and str(rr.get("session_id", "")).startswith("mcp-")
          and rr.get("algo_id") == "defect.surface-residual",
          f"source={rr.get('source')} session={rr.get('session_id')} algo={rr.get('algo_id')}")
    s3 = snap()
    check("Act：新增 1 个 run 目录与 1 个 job 目录，索引 +1",
          s3["runs"] == s2["runs"] + 1 and s3["jobs"] == s2["jobs"] + 1 and s3["index"] == s2["index"] + 1,
          f"runs {s2['runs']}->{s3['runs']}, jobs {s2['jobs']}->{s3['jobs']}, index {s2['index']}->{s3['index']}")
    check("Act：报告页未被改写（run 模板不碰 reports/）",
          s3["eval_json"] == s2["eval_json"] and s3["index_html"] == s2["index_html"])

    cp_run = read_json(AGENT_DIR / s_run / "checkpoints" / "cp-01.json")
    prev_ptr = cp_run.get("before", {}).get("current_run_id")
    check("Act：cp-01 记录执行前状态（current_run_id=旧指针，runs_index_lines=执行前行数）",
          cp_run.get("session_id") == s_run and cp_run.get("tool") == "submit_run"
          and prev_ptr != run_id and cp_run.get("before", {}).get("runs_index_lines") == s2["index"],
          f"prev_ptr={prev_ptr} lines={cp_run.get('before', {}).get('runs_index_lines')}")

    tr_run = transcript(s_run)
    types_run = events(tr_run)
    check("Act：transcript 事件序 plan_created → checkpoint_created → approval_shown → approval_approved(auto_yes)；含 tool_called/session_finished",
          "plan_created" in types_run and "checkpoint_created" in types_run
          and types_run.index("approval_shown") < types_run.index("approval_approved")
          and types_run.index("checkpoint_created") < types_run.index("approval_shown")
          and "tool_called" in types_run and types_run[-1] == "session_finished",
          str(types_run))
    ap_ok = [t for t in tr_run if t.get("event") == "approval_approved"]
    check("Act：approval_approved.how=auto_yes", bool(ap_ok) and ap_ok[0].get("how") == "auto_yes",
          str(ap_ok[:1]))

    # ------------------------------------------------------------------ D 审批拒绝（n）
    before_rej = snap()
    r = run_agent(["--goal", "跑一次缺陷检测", "--json"], stdin_text="n\n")
    js = r["js"] or {}
    check("拒绝：exit 3、ok=false、exit_code=3", r["rc"] == 3 and js.get("ok") is False and js.get("exit_code") == 3,
          f"rc={r['rc']} ok={js.get('ok')}")
    sub = step_of(js, "submit_run")
    check("拒绝：submit_run=rejected（approval=rejected），后续步骤跳过",
          sub.get("status") == "rejected" and sub.get("approval") == "rejected"
          and step_of(js, "job").get("status") == "skipped",
          f"status={sub.get('status')} approval={sub.get('approval')}")
    check("拒绝：审批提示打印到 stderr（含“批准执行？”），stdout 仍为单份 JSON",
          "批准执行？" in r["err"] and "批准执行？" not in r["out"] and r["single"],
          f"err_has={'批准执行？' in r['err']} single={r['single']}")
    s_rej = js.get("session_id") or ""
    cp_dir = AGENT_DIR / s_rej / "checkpoints"
    check("拒绝：检查点先建后审（cp-01 已备份 before 状态，便于回滚演练）",
          (cp_dir / "cp-01.json").exists(),
          str(sorted(p.name for p in cp_dir.glob("cp-*.json"))) if cp_dir.exists() else "no cp dir")
    s4 = snap()
    check("拒绝：状态一致——无新 run/job 目录，索引与报告页未变",
          s4 == before_rej, f"{before_rej} -> {s4}")
    js_rej = json.loads((AGENT_DIR / s_rej / "state.json").read_text(encoding="utf-8")) if s_rej else {}
    check("拒绝：state.current_run_id 不推进（仍指向被拒绝会话开始时的最新 run）",
          js_rej.get("current_run_id") == run_id and js_rej.get("mode") == "act",
          f"ptr={js_rej.get('current_run_id')} expect={run_id}")
    tr_rej = transcript(s_rej)
    rej_ev = [t for t in tr_rej if t.get("event") == "approval_rejected"]
    check("拒绝：transcript 记录 approval_shown → approval_rejected(how=interactive_no)",
          bool(rej_ev) and rej_ev[0].get("how") == "interactive_no"
          and "approval_approved" not in events(tr_rej),
          f"{rej_ev[:1]}")

    # ------------------------------------------------------------------ E 空输入默认拒绝（build 目标）
    before_e = snap()
    r = run_agent(["--goal", "重建报告", "--json"], stdin_text="")
    js = r["js"] or {}
    check("空输入：默认拒绝（exit 3，build_reports=rejected）",
          r["rc"] == 3 and step_of(js, "build_reports").get("status") == "rejected",
          f"rc={r['rc']} step={step_of(js, 'build_reports').get('status')}")
    s5 = snap()
    check("空输入：报告文件未被改写（eval.json/index.html 哈希不变）", s5 == before_e, f"{before_e} -> {s5}")
    rej2 = [t for t in transcript(js.get("session_id") or "") if t.get("event") == "approval_rejected"]
    check("空输入：approval_rejected.how=no_input", bool(rej2) and rej2[0].get("how") == "no_input",
          str(rej2[:1]))

    # ------------------------------------------------------------------ F 交互批准（y）
    r = run_agent(["--goal", "跑一次去噪", "--json"], stdin_text="y\n")
    js = r["js"] or {}
    check("交互批准：exit 0，submit_run=ok（approval=approved），产出新 run",
          r["rc"] == 0 and js.get("ok") is True
          and step_of(js, "submit_run").get("approval") == "approved"
          and bool(RUN_ID_RE.match((js.get("result") or {}).get("run_id") or "")),
          f"rc={r['rc']} run={(js.get('result') or {}).get('run_id')} algo_note={(js.get('note') or '')[:30]}")
    ap_y = [t for t in transcript(js.get("session_id") or "") if t.get("event") == "approval_approved"]
    check("交互批准：approval_approved.how=interactive_yes，提示只出现在 stderr",
          bool(ap_y) and ap_y[0].get("how") == "interactive_yes"
          and "批准执行？" in r["err"] and "批准执行？" not in r["out"] and r["single"],
          str(ap_y[:1]))

    # ------------------------------------------------------------------ F2 作业失败（参数越界 → CLI PARAM_INVALID → 留 failed 工单）
    before_f2 = snap()
    r = run_agent(["--goal", "跑一次缺陷检测", "--params", '{"defect_depth": 9999}', "--yes", "--json"])
    js = r["js"] or {}
    res = js.get("result") or {}
    job_step = step_of(js, "job")
    fail_run = res.get("run_id") or ""
    check("失败作业：exit 4、ok=false，job 步骤 error（error_code=PARAM_INVALID）",
          r["rc"] == 4 and js.get("ok") is False and js.get("exit_code") == 4
          and job_step.get("status") == "error" and job_step.get("error_code") == "PARAM_INVALID",
          f"rc={r['rc']} step={job_step.get('status')} code={job_step.get('error_code')}")
    fail_json = RUNS_DIR / fail_run / "run.json"
    fr = read_json(fail_json) if fail_json.exists() else {}
    check("失败作业：failed 工单留痕（run.json status=failed），摘要带 run_id 且指针推进",
          bool(RUN_ID_RE.match(fail_run)) and fr.get("status") == "failed" and bool(fr.get("error"))
          and res.get("verdict") is None and res.get("current_run_id") == fail_run,
          f"run_id={fail_run} status={fr.get('status')} verdict={res.get('verdict')}")
    s7 = snap()
    check("失败作业：索引 +1（失败也留痕），报告页未被改写",
          s7["index"] == before_f2["index"] + 1 and s7["runs"] == before_f2["runs"] + 1
          and s7["eval_json"] == before_f2["eval_json"] and s7["index_html"] == before_f2["index_html"],
          f"index {before_f2['index']}->{s7['index']}")
    tr_f2 = transcript(js.get("session_id") or "")
    check("失败作业：transcript 记录 checkpoint_created/approval_approved 与失败步骤 step_finished(ok=false)",
          "checkpoint_created" in events(tr_f2) and "approval_approved" in events(tr_f2)
          and any(t.get("event") == "step_finished" and t.get("tool") == "job" and t.get("ok") is False
                  for t in tr_f2),
          str(events(tr_f2)))

    # ------------------------------------------------------------------ G 只读模板（compare/status/discovery）
    r = run_agent(["--goal", "对比最近两次运行", "--json"])
    js = r["js"] or {}
    res = js.get("result") or {}
    check("对比模板：exit 0，list_runs + compare_runs 均 ok，无需审批",
          r["rc"] == 0 and js.get("template") == "compare"
          and step_of(js, "list_runs").get("status") == "ok"
          and step_of(js, "compare_runs").get("status") == "ok"
          and step_of(js, "compare_runs").get("approval") == "not_required",
          f"rc={r['rc']} steps={[(s.get('tool'), s.get('status')) for s in js.get('steps', [])]}")
    check("对比模板：result.equivalence ∈ {strict,sampled,different} 且有中文/摘要",
          res.get("equivalence") in ("strict", "sampled", "different")
          and bool(res.get("equivalence_word")) and bool(res.get("compare_summary")),
          f"eq={res.get('equivalence')} word={res.get('equivalence_word')} sum={res.get('compare_summary')}")
    check("对比模板：不产生检查点", js.get("checkpoints") == [], str(js.get("checkpoints")))

    r = run_agent(["--goal", "最近有什么运行记录", "--json"])
    js = r["js"] or {}
    check("状态模板：exit 0，list_runs + list_reports 均 ok，模板=status",
          r["rc"] == 0 and js.get("template") == "status"
          and step_of(js, "list_runs").get("status") == "ok"
          and step_of(js, "list_reports").get("status") == "ok",
          f"rc={r['rc']} tpl={js.get('template')}")

    r = run_agent(["--goal", "帮我看一下去噪算法", "--json"])
    js = r["js"] or {}
    check("发现模板：exit 0，list_algorithms(query 去噪)+list_runs 均 ok，模板=discovery",
          r["rc"] == 0 and js.get("template") == "discovery"
          and step_of(js, "list_algorithms").get("status") == "ok"
          and step_of(js, "list_runs").get("status") == "ok"
          and "算法" in (step_of(js, "list_algorithms").get("detail") or ""),
          f"rc={r['rc']} tpl={js.get('template')} detail={step_of(js, 'list_algorithms').get('detail')}")

    # ------------------------------------------------------------------ H 重建报告（Act --yes）
    s6 = snap()
    r = run_agent(["--goal", "重建报告", "--yes", "--json"])
    js = r["js"] or {}
    res = js.get("result") or {}
    pages = res.get("pages") or []
    check("重建报告：exit 0，list_reports → build_reports(approved, cp-01) 两步入 ok",
          r["rc"] == 0 and js.get("ok") is True and js.get("template") == "build_reports"
          and step_of(js, "build_reports").get("status") == "ok"
          and step_of(js, "build_reports").get("approval") == "approved"
          and step_of(js, "build_reports").get("cp_id") == "cp-01",
          f"rc={r['rc']} steps={[(s.get('tool'), s.get('status'), s.get('approval')) for s in js.get('steps', [])]}")
    check("重建报告：返回 11 个页面，含 index.html / eval.html / runs.html",
          len(pages) == 11 and {"index.html", "eval.html", "runs.html"} <= set(pages),
          f"n={len(pages)}")
    s_build = js.get("session_id") or ""
    cp_b = read_json(AGENT_DIR / s_build / "checkpoints" / "cp-01.json")
    backup = cp_b.get("before", {}).get("backup") or {}
    check("重建报告：检查点备份 reports/*.html + eval.json + iterations.json + raw/instances_*.jsonl（≥12 个）",
          len(backup) >= 12 and {"reports/eval.json", "reports/iterations.json", "reports/index.html"} <= set(backup),
          f"{len(backup)} 个文件")
    cp_files = AGENT_DIR / s_build / "checkpoints" / "cp-01" / "files"
    check("重建报告：检查点备份副本 sha256 与记录一致（执行前快照可校验）",
          cp_files.exists() and all(sha(cp_files / rel) == h for rel, h in backup.items()),
          f"{len(backup)} 个副本")
    changed = [rel for rel, h in backup.items() if sha(ROOT / rel) != h]
    check("重建报告：构建确实按最新 run 改写了报告（当前文件 ≠ 检查点快照，至少含 runs/index 页）",
          len(changed) >= 1, f"{len(changed)} 个文件变化：{changed[:4]}")

    # ------------------------------------------------------------------ I --restore（最新会话 / 文件回灌）
    b_sha = backup["reports/eval.json"]
    eval_path = REPORTS / "eval.json"
    orig_text = eval_path.read_text(encoding="utf-8")
    eval_path.write_text(orig_text + "\n/* TAMPER */\n", encoding="utf-8")
    tr_before = count_lines(AGENT_DIR / s_build / "transcript.jsonl")
    r = run_agent(["--restore", "cp-01", "--json"])
    js = r["js"] or {}
    check("Restore：无 --session 时同 id 多会话取最新（本轮 build 会话）",
          r["rc"] == 0 and js.get("ok") is True and js.get("session_id") == s_build
          and js.get("tool") == "build_reports" and js.get("other_matches", 0) >= 1,
          f"rc={r['rc']} sid={js.get('session_id')} other={js.get('other_matches')}")
    restored = js.get("restored_files") or []
    check("Restore：回灌 reports/*.html、eval.json、iterations.json、raw 实例（≥12）",
          "reports/eval.json" in restored and "reports/index.html" in restored
          and len(restored) == len(backup),
          f"{len(restored)} 个")
    check("Restore：eval.json 回灌后 sha256 与检查点一致，篡改内容消失",
          sha(eval_path) == b_sha and "TAMPER" not in eval_path.read_text(encoding="utf-8"))
    st_b = read_json(AGENT_DIR / s_build / "state.json")
    check("Restore：state 记录 last_restored=cp-01，current_run_id 回到 before 指针",
          st_b.get("last_restored") == "cp-01"
          and st_b.get("current_run_id") == cp_b["before"]["current_run_id"],
          f"ptr={st_b.get('current_run_id')}")
    tr_b = transcript(s_build)
    check("Restore：transcript 只追加（原事件保留，末条为 checkpoint_restored）",
          count_lines(AGENT_DIR / s_build / "transcript.jsonl") == tr_before + 1
          and tr_b[0].get("event") == "agent_session_started"
          and tr_b[-1].get("event") == "checkpoint_restored"
          and tr_b[-1].get("cp_id") == "cp-01" and "reports/eval.json" in (tr_b[-1].get("restored_files") or []),
          f"lines={len(tr_b)} last={tr_b[-1].get('event')}")

    # ------------------------------------------------------------------ J --restore（--session 精确指定 / 指针回拨 / 日志与工单保留）
    tr_run_before = transcript(s_run)
    r = run_agent(["--restore", "cp-01", "--session", s_run, "--json"])
    js = r["js"] or {}
    check("Restore(--session)：定位到 run 会话的 cp-01（submit_run），无文件需回灌",
          r["rc"] == 0 and js.get("session_id") == s_run and js.get("tool") == "submit_run"
          and js.get("restored_files") == [],
          f"rc={r['rc']} sid={js.get('session_id')} files={js.get('restored_files')}")
    check("Restore(--session)：run 指针回拨（previous=新 run → current=执行前旧指针）",
          js.get("previous_run_id") == run_id and js.get("current_run_id") == prev_ptr,
          f"{js.get('previous_run_id')} -> {js.get('current_run_id')}")
    st_r = read_json(AGENT_DIR / s_run / "state.json")
    check("Restore(--session)：state.current_run_id 与返回一致，last_restored=cp-01",
          st_r.get("current_run_id") == prev_ptr and st_r.get("last_restored") == "cp-01",
          f"ptr={st_r.get('current_run_id')}")
    tr_run_after = transcript(s_run)
    check("Restore(--session)：transcript 原事件全部保留，仅追加 1 条 checkpoint_restored",
          len(tr_run_after) == len(tr_run_before) + 1
          and events(tr_run_after)[:-1] == events(tr_run_before)
          and tr_run_after[-1].get("event") == "checkpoint_restored"
          and tr_run_after[-1].get("current_run_id") == prev_ptr,
          f"{len(tr_run_before)} -> {len(tr_run_after)}")
    check("Restore：日志与工单只追加不回滚（新 run 目录与索引记录仍在）",
          (RUNS_DIR / run_id / "run.json").exists()
          and run_id in INDEX.read_text(encoding="utf-8", errors="replace"))

    # ------------------------------------------------------------------ K 错误路径
    r = run_agent(["--restore", "cp-99", "--json"])
    js = r["js"] or {}
    check("错误路径：不存在的检查点 → exit 5 CHECKPOINT_NOT_FOUND",
          r["rc"] == 5 and js.get("ok") is False and js.get("error_code") == "CHECKPOINT_NOT_FOUND",
          f"rc={r['rc']} code={js.get('error_code')}")
    r = run_agent(["--restore", "cp-01", "--session", "no-such-session", "--json"])
    js = r["js"] or {}
    check("错误路径：--session 不匹配 → exit 5 CHECKPOINT_NOT_FOUND",
          r["rc"] == 5 and js.get("error_code") == "CHECKPOINT_NOT_FOUND", f"rc={r['rc']}")
    r = run_agent(["--json"])
    js = r["js"] or {}
    check("错误路径：缺少 --goal → exit 2 USAGE", r["rc"] == 2 and js.get("error_code") == "USAGE",
          f"rc={r['rc']} code={js.get('error_code')}")
    r = run_agent(["--goal", "跑一次缺陷检测", "--params", "{bad", "--json"])
    js = r["js"] or {}
    check("错误路径：--params 非法 JSON → exit 2 USAGE", r["rc"] == 2 and js.get("error_code") == "USAGE",
          f"rc={r['rc']} code={js.get('error_code')}")

    # ------------------------------------------------------------------ L transcript / telemetry 规范
    all_sids = sorted(set(created_sids))
    tr_ok = True
    tr_detail = []
    for sid in all_sids:
        rows = transcript(sid)
        if not rows or rows[0].get("event") != "agent_session_started":
            tr_ok = False
            tr_detail.append(sid)
        if any("ts" not in x or "session_id" not in x for x in rows):
            tr_ok = False
            tr_detail.append(sid + "(missing field)")
    check(f"transcript：{len(all_sids)} 个会话均有日志且首事件 agent_session_started、字段齐全",
          tr_ok and len(all_sids) >= 8, f"bad={tr_detail[:3]}")

    tele = read_lines(TELEMETRY)
    new_tele = tele[tele_base:]
    agent_tele = [e for e in new_tele if str(e.get("session_id", "")).startswith("agent-")]
    types = set(e.get("event") for e in agent_tele)
    check("telemetry：5 类 Agent 事件齐全（session_started/approval_shown/approved/rejected/checkpoint_restored）",
          REQUIRED_TELEMETRY <= types, f"missing={sorted(REQUIRED_TELEMETRY - types)}")
    check("telemetry：每条事件含 ts/event/version=1.3.0/user_id/session_id",
          len(agent_tele) >= 10
          and all(e.get("ts") and e.get("event") and e.get("version") == "1.3.0"
                  and e.get("user_id") and e.get("session_id") for e in agent_tele),
          f"{len(agent_tele)} 条")
    check("telemetry：每个本次会话都落了 agent_session_started",
          all(any(e.get("event") == "agent_session_started" and e.get("session_id") == sid
                  for e in agent_tele) for sid in all_sids),
          f"{len(all_sids)} 个会话")
    raw_agent = "\n".join(json.dumps(e, ensure_ascii=False) for e in agent_tele)
    check("telemetry：不含绝对路径 / samples/ 路径（§11 埋点规范）",
          str(ROOT) not in raw_agent and "E:\\\\" not in raw_agent and "E:/" not in raw_agent
          and "samples/" not in raw_agent and "samples\\\\" not in raw_agent,
          "路径检查")
    restored_ev = [e for e in agent_tele if e.get("event") == "checkpoint_restored"]
    check("telemetry：checkpoint_restored 不少于 2 条（build 回灌 + run 指针回拨）",
          len(restored_ev) >= 2 and all(e.get("cp_id") for e in restored_ev),
          f"{len(restored_ev)} 条")
    ap_ev = [e for e in agent_tele if e.get("event") in ("approval_approved", "approval_rejected")]
    check("telemetry：审批事件带 tool/step_id/how 字段",
          len(ap_ev) >= 3 and all(e.get("tool") and e.get("how") and e.get("step_id") for e in ap_ev),
          f"{len(ap_ev)} 条：{[e.get('how') for e in ap_ev]}")

    # ------------------------------------------------------------------ 汇总
    n_pass = sum(1 for _, ok, _ in results if ok)
    n_fail = len(results) - n_pass
    print(f"\nSELFTEST {n_pass} PASS {n_fail} FAIL")
    if n_fail:
        for name, ok, detail in results:
            if not ok:
                print(f"  FAILED: {name} — {detail}")
    return 0 if n_fail == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
