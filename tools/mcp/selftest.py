#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""tools/mcp/selftest.py — 通过真实 stdio 管道对 pcdv_mcp.py 做端到端自检。

覆盖（对应 PRD §8F 验收与审计/埋点/权限要求）：
  initialize / tools/list（≤10 工具、风险注解、query 过滤）/ 只读工具全部可用 /
  submit_run 立即返回 job_id / 单飞行锁 -32011 BUSY / job poll 到 succeeded / cancel /
  full_hash → hash_mode=full / 工单 source=mcp 且 session_id=mcp-* /
  get_run digest 与 pcdv_cli 交叉核对 / compare_runs 三态 / 路径白名单 -32013 /
  只读模式写工具 -32012 且不产生 run 目录 / 审计 JSONL（无绝对路径）与埋点事件 /
  兼容别名 run_algorithm / build_reports / 非法 JSON -32700 / 通知不回包。

用法：python tools/mcp/selftest.py
退出码：0 全绿；1 存在 FAIL。
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SERVER = HERE / "pcdv_mcp.py"
sys.path.insert(0, str(HERE))
import pcdv_mcp  # noqa: E402  （复用 cli_env 做 CLI 交叉核对）

CLI = ROOT / "out" / "bin" / ("pcdv_cli.exe" if os.name == "nt" else "pcdv_cli")
AUDIT = ROOT / "out" / "audit" / "mcp-audit.jsonl"
TELEMETRY = ROOT / "out" / "telemetry" / "events.jsonl"
RUNS_DIR = ROOT / "out" / "runs"
JOBS_DIR = ROOT / "out" / "mcp_jobs"

EXPECTED_TOOLS = [
    "list_algorithms", "get_algorithm", "list_runs", "get_run", "compare_runs",
    "list_reports", "read_report", "submit_run", "job", "build_reports",
]


def count_lines(path: Path) -> int:
    if not path.exists():
        return 0
    try:
        return sum(1 for ln in path.read_text(encoding="utf-8").splitlines() if ln.strip())
    except OSError:
        return 0


def read_new_lines(path: Path, base: int):
    if not path.exists():
        return []
    lines = [ln for ln in path.read_text(encoding="utf-8").splitlines() if ln.strip()][base:]
    out = []
    for ln in lines:
        try:
            out.append(json.loads(ln))
        except ValueError:
            continue
    return out


def count_dirs(pattern_dir: Path, prefix: str) -> int:
    if not pattern_dir.exists():
        return 0
    return sum(1 for p in pattern_dir.iterdir() if p.is_dir() and p.name.startswith(prefix))


class Client:
    def __init__(self, extra_args=None):
        cmd = [sys.executable, str(SERVER), "--root", str(ROOT), "--caller", "mcp-selftest"] + list(extra_args or [])
        self.p = subprocess.Popen(cmd, cwd=str(ROOT), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE)
        self.n = 0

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
            obj = json.loads(line.decode("utf-8"))
            if obj.get("id") == self.n:
                return obj

    def notify(self, method: str, params=None):
        msg = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            msg["params"] = params
        self.p.stdin.write((json.dumps(msg, ensure_ascii=False) + "\n").encode("utf-8"))
        self.p.stdin.flush()

    def call(self, name: str, args=None) -> dict:
        r = self.request("tools/call", {"name": name, "arguments": args or {}})
        if "error" in r:
            return {"rpc_error": r["error"]}
        res = r.get("result") or {}
        txt = ""
        try:
            txt = res["content"][0]["text"]
            payload = json.loads(txt)
        except (KeyError, IndexError, ValueError, TypeError):
            payload = {"raw": txt}
        return {"is_error": bool(res.get("isError")), "payload": payload}

    def close(self) -> str:
        stderr = ""
        try:
            if self.p.stdin:
                self.p.stdin.close()
            self.p.wait(timeout=5)
        except Exception:
            try:
                self.p.kill()
            except Exception:
                pass
        try:
            stderr = self.p.stderr.read().decode("utf-8", errors="replace")
        except Exception:
            pass
        return stderr


def cli_runs(limit: int = 1) -> dict:
    proc = subprocess.run([str(CLI), "runs", "--limit", str(limit), "--json"], cwd=str(ROOT),
                          env=pcdv_mcp.cli_env(ROOT), capture_output=True, timeout=60)
    text = proc.stdout.decode("utf-8", errors="replace").strip()
    return json.loads(text.splitlines()[-1])


def main() -> int:
    results = []

    def check(name: str, cond: bool, detail: str = ""):
        results.append((name, bool(cond), detail))
        print(("[PASS] " if cond else "[FAIL] ") + name + ((" — " + str(detail)) if detail else ""), flush=True)

    audit_base = count_lines(AUDIT)
    tele_base = count_lines(TELEMETRY)
    runs_base = count_dirs(RUNS_DIR, "r-")

    # ------------------------------------------------------------------ 主 server（可写）
    c = Client()
    try:
        r = c.request("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                     "clientInfo": {"name": "pcdv-selftest", "version": "0"}})
        info = (r.get("result") or {}).get("serverInfo") or {}
        caps = (r.get("result") or {}).get("capabilities") or {}
        check("initialize 握手（serverInfo/capabilities）",
              info.get("name") == "pcdv-data" and "tools" in caps and bool(r["result"].get("protocolVersion")),
              f"{info.get('name')} {info.get('version')} proto={r['result'].get('protocolVersion')}")

        r = c.request("tools/list", {})
        tools = (r.get("result") or {}).get("tools") or []
        names = [t.get("name") for t in tools]
        check("tools/list 返回 10 个工具且名称符合契约", len(tools) == 10 and names == EXPECTED_TOOLS,
              f"{len(tools)} tools")
        check("每个工具带 risk 注解与 readOnlyHint",
              all(isinstance(t.get("annotations"), dict)
                  and t["annotations"].get("risk") in ("read", "write")
                  and isinstance(t["annotations"].get("readOnlyHint"), bool) for t in tools))
        n_read = sum(1 for t in tools if t["annotations"]["readOnlyHint"])
        n_write = sum(1 for t in tools if t["annotations"]["risk"] == "write")
        check("只读 7 个 / 写 3 个（submit_run / job / build_reports）", n_read == 7 and n_write == 3,
              f"read={n_read} write={n_write}")
        meta = (r.get("result") or {}).get("_meta") or {}
        chars = meta.get("chars")
        check("工具清单开销（10 工具 < 5000 字符）", isinstance(chars, int) and chars < 5000,
              f"chars={chars}")
        r2 = c.request("tools/list", {"query": "report"})
        qnames = [t.get("name") for t in ((r2.get("result") or {}).get("tools") or [])]
        check("tools/list query 关键词过滤", 0 < len(qnames) <= 10 and "read_report" in qnames,
              f"{qnames}")

        la = c.call("list_algorithms", {})
        algs = (la.get("payload") or {}).get("algorithms") or []
        check("list_algorithms 列出 18 个算法", not la.get("is_error") and len(algs) == 18,
              f"{len(algs)} 个")
        la2 = c.call("list_algorithms", {"query": "去噪"})
        algs2 = (la2.get("payload") or {}).get("algorithms") or []
        check("list_algorithms query 过滤（去噪）", 0 < len(algs2) < 18,
              ",".join(a["id"] for a in algs2[:4]))

        ga = c.call("get_algorithm", {"algo_id": "defect.surface-residual"})
        gp = ga.get("payload") or {}
        params = ((gp.get("params_schema") or {}).get("params") or [])
        check("get_algorithm 返回 manifest + 参数 schema（11 个参数）",
              not ga.get("is_error") and len(params) == 11
              and (gp.get("algorithm") or {}).get("acceptance", {}).get("family") == "defect",
              f"params={len(params)} params_error={gp.get('params_error')}")
        gbad = c.call("get_algorithm", {"algo_id": "defect.nope"})
        check("get_algorithm 未知算法 → ALGO_NOT_FOUND",
              gbad.get("is_error") and (gbad.get("payload") or {}).get("error_code") == "ALGO_NOT_FOUND")

        lr = c.call("list_runs", {"limit": 3})
        lp = lr.get("payload") or {}
        check("list_runs 返回最新 3 条（含 verdict_word）",
              not lr.get("is_error") and lp.get("returned") == 3
              and all(x.get("verdict_word") for x in lp.get("runs", [])),
              f"total={lp.get('total_in_index')}")
        lrf = c.call("list_runs", {"limit": 50, "algo_id": "measure.dimensions"})
        lrfp = lrf.get("payload") or {}
        check("list_runs 按 algo_id 过滤",
              all(x.get("algo_id") == "measure.dimensions" for x in lrfp.get("runs", []))
              and lrfp.get("returned", 0) >= 1, f"{lrfp.get('returned')} 条")
        allruns = (c.call("list_runs", {"limit": 100}).get("payload") or {}).get("runs") or []
        if not allruns:
            jj = c.call("submit_run", {"algo_id": "measure.dimensions",
                                       "input": "samples/industrial/sheet_bracket.ply", "wait_ms": 20000})
            allruns = (c.call("list_runs", {"limit": 100}).get("payload") or {}).get("runs") or []
            check("预置：首次运行生成 run 记录", bool(allruns), jj.get("payload", {}).get("run_id"))

        latest_id = allruns[0]["run_id"]
        gr = c.call("get_run", {"run_id": latest_id})
        gp_run = gr.get("payload") or {}
        py_dig = (gp_run.get("digest") or {}).get("digest", "")
        check("get_run 返回 run.json + digest(64 hex)",
              not gr.get("is_error") and len(py_dig) == 64 and (gp_run.get("run") or {}).get("run_id") == latest_id,
              f"{latest_id}")
        try:
            cpp = cli_runs(1)["runs"][0]
            check("get_run digest 与 pcdv_cli canonicalDigest 一致",
                  cpp.get("run_id") == latest_id and cpp.get("digest") == py_dig
                  and cpp.get("strict") == (gp_run.get("digest") or {}).get("strict"),
                  f"py={py_dig[:12]} cpp={str(cpp.get('digest'))[:12]}")
        except Exception as exc:  # pragma: no cover
            check("get_run digest 与 pcdv_cli canonicalDigest 一致", False, f"CLI 交叉核对失败：{exc}")

        gbadid = c.call("get_run", {"run_id": "../etc"})
        check("get_run 非法 run_id → RUN_ID_INVALID",
              gbadid.get("is_error") and (gbadid.get("payload") or {}).get("error_code") == "RUN_ID_INVALID")
        gmiss = c.call("get_run", {"run_id": "r-20200101-000000-abcd"})
        check("get_run 不存在 → RUN_NOT_FOUND",
              gmiss.get("is_error") and (gmiss.get("payload") or {}).get("error_code") == "RUN_NOT_FOUND")

        self_cmp = c.call("compare_runs", {"run_id_a": latest_id, "run_id_b": latest_id})
        scp = self_cmp.get("payload") or {}
        expect_eq = "strict" if (gp_run.get("digest") or {}).get("strict") else "sampled"
        check(f"compare_runs 同 run 自比 → {expect_eq}（指标差异为 0）",
              scp.get("equivalence") == expect_eq and (scp.get("diff") or {}).get("metrics_changed") == [],
              scp.get("summary"))
        pair = None
        for a in allruns:
            for b in allruns:
                if a["algo_id"] != b["algo_id"]:
                    pair = (a["run_id"], b["run_id"])
                    break
            if pair:
                break
        if pair:
            diff_cmp = c.call("compare_runs", {"run_id_a": pair[0], "run_id_b": pair[1]})
            dcp = diff_cmp.get("payload") or {}
            check("compare_runs 不同算法 → different + 差异明细",
                  dcp.get("equivalence") == "different" and (dcp.get("diff") or {}).get("algo_changed") is True
                  and dcp.get("equivalence_word") == "不同",
                  f"{pair[0]} vs {pair[1]}")
        else:
            check("compare_runs 不同算法 → different + 差异明细", False, "样本不足")

        lrep = c.call("list_reports", {})
        rp = lrep.get("payload") or {}
        pages = [x.get("page") for x in rp.get("reports", [])]
        check("list_reports 列出报告页（含 index/eval/runs）",
              not lrep.get("is_error") and {"index.html", "eval.html", "runs.html"} <= set(pages)
              and bool((rp.get("summary") or {}).get("probe")),
              f"{len(pages)} 页 probe={((rp.get('summary') or {}).get('probe') or {}).get('pass')}")
        rr = c.call("read_report", {"page": "runs.html", "query": "canonicalDigest"})
        rrp = rr.get("payload") or {}
        check("read_report 去标签 + query 检索命中", not rr.get("is_error") and rrp.get("hit_count", 0) >= 1,
              f"hits={rrp.get('hit_count')} title={rrp.get('title')}")
        rbad = c.call("read_report", {"page": "../run.json"})
        check("read_report 非法 page → PAGE_INVALID",
              rbad.get("is_error") and (rbad.get("payload") or {}).get("error_code") == "PAGE_INVALID")

        # ---- 异步提交 + 单飞行锁 ----
        sub = c.call("submit_run", {"algo_id": "defect.surface-residual",
                                    "input": "samples/industrial/flange_pipe.xyz"})
        sp = sub.get("payload") or {}
        job_id = sp.get("job_id")
        check("submit_run 立即返回 job_id（不等推理完成）",
              not sub.get("is_error") and str(job_id or "").startswith("j-") and sp.get("terminal") is False,
              f"{job_id} state={sp.get('state')}")
        sub2 = c.call("submit_run", {"algo_id": "measure.dimensions",
                                     "input": "samples/industrial/sheet_bracket.ply"})
        err2 = sub2.get("rpc_error") or {}
        check("单飞行锁：已有任务时再次 submit_run → -32011 BUSY",
              err2.get("code") == -32011 and (err2.get("data") or {}).get("reason") == "busy",
              err2.get("message", "")[:60])

        st = {}
        deadline = time.time() + 90
        while time.time() < deadline:
            time.sleep(0.3)
            st = (c.call("job", {"job_id": job_id, "action": "poll"}).get("payload") or {})
            if st.get("terminal"):
                break
        check("job(action=poll) 到 succeeded 并给出 run_id",
              st.get("state") == "succeeded" and bool(st.get("run_id")) and st.get("verdict_word") in ("合格", "不合格", "已出结果"),
              f"state={st.get('state')} run={st.get('run_id')} verdict={st.get('verdict')}")
        mrun = (c.call("get_run", {"run_id": st.get("run_id")}).get("payload") or {}).get("run") or {}
        check("MCP 提交的 run 记录：source=mcp / session_id=mcp-*",
              mrun.get("source") == "mcp" and str(mrun.get("session_id", "")).startswith("mcp-"),
              f"{mrun.get('source')} {mrun.get('session_id')}")

        # ---- full_hash 逃生门 ----
        fh = c.call("submit_run", {"algo_id": "measure.dimensions", "full_hash": True,
                                   "input": "samples/industrial/sheet_bracket.ply", "wait_ms": 20000})
        fhp = fh.get("payload") or {}
        modes = []
        if fhp.get("run_id"):
            modes = ((c.call("get_run", {"run_id": fhp["run_id"]}).get("payload") or {}).get("digest") or {}).get("hash_modes") or []
        check("submit_run(full_hash=true) → inputs[].hash_mode=full",
              fhp.get("state") == "succeeded" and bool(modes) and modes[0] == "full",
              f"{fhp.get('run_id')} modes={modes}")

        # ---- 取消 ----
        cancel_ok = False
        last_cancel = {}
        for _ in range(3):
            jc = c.call("submit_run", {"algo_id": "defect.surface-residual",
                                       "input": "samples/industrial/flange_pipe.xyz"})
            jcid = (jc.get("payload") or {}).get("job_id")
            if not jcid:
                continue
            last_cancel = (c.call("job", {"job_id": jcid, "action": "cancel"}).get("payload") or {})
            if last_cancel.get("cancelled") is True:
                cancel_ok = True
                break
        check("job(action=cancel) 终止运行中任务（不产生 run 工单）",
              cancel_ok and last_cancel.get("state") == "cancelled",
              f"state={last_cancel.get('state')} error={last_cancel.get('error')}")

        # ---- 路径白名单 / 未知工具 / 别名 ----
        pd = c.call("submit_run", {"algo_id": "measure.dimensions", "input": "../../Windows/win.ini"})
        perr = pd.get("rpc_error") or {}
        check("路径白名单：仓外路径 → -32013 PATH_DENIED",
              perr.get("code") == -32013 and (perr.get("data") or {}).get("reason") == "path_denied",
              perr.get("message", "")[:50])
        ut = c.call("no_such_tool", {})
        check("未知工具 → -32602", (ut.get("rpc_error") or {}).get("code") == -32602)
        alias = c.call("run_algorithm", {"algo_id": "measure.dimensions", "wait_ms": 20000,
                                         "input": "samples/industrial/sheet_bracket.ply"})
        check("兼容别名 run_algorithm → submit_run 成功",
              (alias.get("payload") or {}).get("state") == "succeeded",
              (alias.get("payload") or {}).get("run_id"))

        # ---- 协议健壮性：非法 JSON / 通知 ----
        c.p.stdin.write(b"{not-json\n")
        c.p.stdin.flush()
        raw = c.p.stdout.readline()
        try:
            perr_obj = json.loads(raw.decode("utf-8"))
        except Exception:
            perr_obj = {}
        check("非法 JSON → -32700 Parse error",
              (perr_obj.get("error") or {}).get("code") == -32700, str(perr_obj)[:60])
        c.notify("notifications/initialized")
        pong = c.request("ping", {})
        check("notification 不回包 + ping 正常", pong.get("id") == c.n and "result" in pong)

        # ---- build_reports ----
        br = c.call("build_reports", {})
        bp = br.get("payload") or {}
        ev_sum = (bp.get("summary") or {}).get("eval") or {}
        check("build_reports 重建报告（含 eval.html / runs.html）",
              not br.get("is_error") and {"eval.html", "runs.html"} <= set(bp.get("pages") or [])
              and ev_sum.get("cross_check_ok") is True,
              f"pages={len(bp.get('pages') or [])} eval_ok={ev_sum.get('cross_check_ok')}")
    finally:
        c.close()

    # ------------------------------------------------------------------ 审计 / 埋点核对
    new_audit = read_new_lines(AUDIT, audit_base)
    tools_audited = {a.get("tool") for a in new_audit}
    check("审计 JSONL：全部调用留痕（9 个工具 + 别名）",
          {"list_algorithms", "get_algorithm", "list_runs", "get_run", "compare_runs", "list_reports",
           "read_report", "submit_run", "job", "build_reports"} <= tools_audited,
          f"{len(new_audit)} 行 / {len(tools_audited)} 工具")
    check("审计字段齐全（ts/caller/session_id/tool/risk/args/result/duration_ms）",
          all(all(k in a for k in ("ts", "caller", "session_id", "tool", "risk", "args", "result", "duration_ms"))
              for a in new_audit))
    raw_audit = AUDIT.read_text(encoding="utf-8").splitlines()[audit_base:] if AUDIT.exists() else []
    leaked = [ln for ln in raw_audit
              if "samples/industrial" in ln or "samples\\\\industrial" in ln
              or "E:\\\\" in ln or "E:/" in ln or "/e/Hexagon" in ln]
    check("审计不含绝对路径 / 仓内相对路径（只记文件名）", not leaked, f"泄漏 {len(leaked)} 条")
    check("审计：BUSY 与 PATH_DENIED 以 error 留痕",
          any(a.get("error_code") == "BUSY" for a in new_audit)
          and any(a.get("error_code") == "PATH_DENIED" for a in new_audit))

    new_tele = read_new_lines(TELEMETRY, tele_base)
    called = [e for e in new_tele if e.get("event") == "mcp_tool_called"]
    denied = [e for e in new_tele if e.get("event") == "mcp_tool_denied"]
    check("埋点 mcp_tool_called：tool/ok/duration_ms/risk + base 字段",
          len(called) >= 10 and all(all(k in e for k in ("ts", "version", "user_id", "session_id", "tool",
                                                         "ok", "duration_ms", "risk")) for e in called),
          f"{len(called)} 条")
    check("埋点 mcp_tool_denied：记录 path_denied",
          any(e.get("reason") == "path_denied" for e in denied), f"{len(denied)} 条 denied")

    # ------------------------------------------------------------------ 只读 server
    ro_audit_base = count_lines(AUDIT)
    ro_tele_base = count_lines(TELEMETRY)
    runs_before = count_dirs(RUNS_DIR, "r-")
    jobs_before = count_dirs(JOBS_DIR, "j-")
    ro = Client(["--read-only", "--caller", "mcp-selftest-ro"])
    try:
        ro.request("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                  "clientInfo": {"name": "pcdv-selftest", "version": "0"}})
        r1 = ro.call("submit_run", {"algo_id": "measure.dimensions",
                                    "input": "samples/industrial/sheet_bracket.ply"})
        e1 = r1.get("rpc_error") or {}
        check("只读模式：submit_run → -32012 READ_ONLY",
              e1.get("code") == -32012 and (e1.get("data") or {}).get("reason") == "read_only",
              e1.get("message", "")[:50])
        r2 = ro.call("build_reports", {})
        check("只读模式：build_reports → -32012",
              (r2.get("rpc_error") or {}).get("code") == -32012)
        r3 = ro.call("job", {"job_id": "j-20200101-000000-0000", "action": "cancel"})
        check("只读模式：job(action=cancel) → -32012",
              (r3.get("rpc_error") or {}).get("code") == -32012)
        r4 = ro.call("list_runs", {"limit": 1})
        check("只读模式：读工具 list_runs 正常",
              not r4.get("is_error") and (r4.get("payload") or {}).get("returned") == 1)
        r5 = ro.call("read_report", {"page": "eval.html", "query": "PR 曲线"})
        check("只读模式：read_report 正常（query 命中）",
              not r5.get("is_error") and (r5.get("payload") or {}).get("hit_count", 0) >= 1,
              f"hits={(r5.get('payload') or {}).get('hit_count')}")
        r6 = ro.call("list_algorithms", {"query": "配准"})
        check("只读模式：list_algorithms 正常",
              not r6.get("is_error") and (r6.get("payload") or {}).get("total", 0) >= 1)
    finally:
        ro.close()
    runs_after = count_dirs(RUNS_DIR, "r-")
    jobs_after = count_dirs(JOBS_DIR, "j-")
    check("只读拒绝不产生新 run 目录 / 作业目录", runs_after == runs_before and jobs_after == jobs_before,
          f"runs {runs_before}->{runs_after}, jobs {jobs_before}->{jobs_after}")

    ro_audit = read_new_lines(AUDIT, ro_audit_base)
    ro_denied = [a for a in ro_audit if a.get("result") == "denied" and a.get("read_only") is True]
    check("只读拒绝写入审计（result=denied / error_code=READ_ONLY / read_only=true）",
          len(ro_denied) >= 3 and all(a.get("error_code") == "READ_ONLY" for a in ro_denied),
          f"{len(ro_denied)} 条 denied")
    ro_tele = read_new_lines(TELEMETRY, ro_tele_base)
    check("埋点 mcp_tool_denied：reason=read_only",
          any(e.get("event") == "mcp_tool_denied" and e.get("reason") == "read_only" for e in ro_tele))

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
