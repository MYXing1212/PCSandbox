# -*- coding: utf-8 -*-
"""selftest.py — AI 子系统自检（配置 / 会话 / 快照 / 技能 / 报告 / 工具循环 / 桥）。

用法：
  python tools/ai/selftest.py            # 全量（约 5–10 秒，不访问外网）
  python tools/ai/selftest.py --keep     # 保留临时目录（调试用）
预期最后一行：`SELFTEST N PASS 0 FAIL`
"""
from __future__ import annotations

import base64
import http.server
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
_SELF_DIR = str(Path(__file__).resolve().parent)
sys.path = [p for p in sys.path if Path(p or ".").resolve() != Path(_SELF_DIR)]

from tools.ai import aiconfig, agent, llm, report as report_mod, sessions, skills as skills_mod, snapshots as snap_mod  # noqa: E402
from tools.ai.tools import REGISTRY, ToolContext, execute, tool_defs  # noqa: E402
from tools.ai.workspace import workspace_text  # noqa: E402

PASS = 0
FAIL = 0
FAILS: list[str] = []


def check(ok, name: str, detail: str = "") -> None:
    global PASS, FAIL
    if ok:
        PASS += 1
        print(f"[PASS] {name}")
    else:
        FAIL += 1
        FAILS.append(name)
        print(f"[FAIL] {name}" + (f" :: {detail}" if detail else ""))


def _free_port() -> int:
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


class MockLLMServer:
    """本地 OpenAI 兼容端点：按队列响应，记录请求；供 test_connection / chat / 重试测试。"""

    def __init__(self, script):
        self.script = list(script)
        self.requests = []
        outer = self

        class H(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def do_POST(self):
                n = int(self.headers.get("Content-Length", "0"))
                raw = self.rfile.read(n)
                outer.requests.append({"path": self.path, "auth": self.headers.get("Authorization", ""),
                                       "body": json.loads(raw.decode("utf-8"))})
                if not outer.script:
                    item = {"status": 500, "body": {"error": "script exhausted"}}
                else:
                    item = outer.script.pop(0)
                status = int(item.get("status", 200))
                body = json.dumps(item.get("body", {})).encode("utf-8")
                self.send_response(status)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
        self.port = self.httpd.server_address[1]
        self.thread = threading.Thread(target=self.httpd.serve_forever, daemon=True)
        self.thread.start()

    def url(self) -> str:
        return f"http://127.0.0.1:{self.port}/v1"

    def close(self):
        self.httpd.shutdown()


def _ok_chat(text="pong"):
    return {"status": 200, "body": {
        "id": "mock", "object": "chat.completion",
        "choices": [{"index": 0, "message": {"role": "assistant", "content": text}, "finish_reason": "stop"}],
        "usage": {"prompt_tokens": 3, "completion_tokens": 1, "total_tokens": 4}}}


def _clean_env():
    for k in (aiconfig.ENV_KEY, aiconfig.ENV_BASE, aiconfig.ENV_MODEL, aiconfig.ENV_VISION,
              "PCDV_AI_MOCK_FILE", "PCDV_AI_MOCK_STATE", "PCDV_ROOT"):
        os.environ.pop(k, None)


def _write(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


# ---------------------------------------------------------------------------
def test_config(tmp: Path) -> None:
    _clean_env()
    cfg = aiconfig.load_config(tmp)
    check(cfg["base_url"] == aiconfig.DEFAULT_BASE_URL and cfg["model"] == aiconfig.DEFAULT_MODEL
          and cfg["key_source"] == "none", "配置 默认值（deepseek-flash / 官方端点 / 无密钥）")
    check(aiconfig.mask_key("sk-1234567890abcdef") == "sk-****cdef" and aiconfig.mask_key("") == "未配置"
          and aiconfig.mask_key("short") == "****", "配置 密钥掩码只露首3末4")
    pub = aiconfig.save_config(tmp, base_url="http://127.0.0.1:9/v1", model="my-model",
                               api_key="sk-test-1234567890", vision=False)
    check(pub["key_masked"] == "sk-****7890" and pub["key_source"] == "file" and pub["has_key"]
          and "sk-test" not in json.dumps(pub), "配置 保存后回传只含掩码不含完整密钥")
    cfg = aiconfig.load_config(tmp)
    check(cfg["api_key"] == "sk-test-1234567890" and cfg["model"] == "my-model", "配置 保存后读回")
    os.environ[aiconfig.ENV_KEY] = "sk-env-abcdefghijkl"
    os.environ[aiconfig.ENV_MODEL] = "env-model"
    cfg = aiconfig.load_config(tmp)
    pub = aiconfig.public_config(cfg)
    check(cfg["api_key"] == "sk-env-abcdefghijkl" and pub["key_source"] == "env"
          and pub["model"] == "env-model" and pub["key_masked"] == "sk-****ijkl", "配置 env 覆盖文件且显示 env 来源")
    pub = aiconfig.reset_key(tmp)
    check(pub["has_key"] and pub["key_source"] == "env", "配置 重置文件密钥后 env 仍生效")
    os.environ.pop(aiconfig.ENV_KEY)
    os.environ.pop(aiconfig.ENV_MODEL)
    pub = aiconfig.reset_key(tmp)
    check(not pub["has_key"] and pub["key_source"] == "none", "配置 重置后回到未配置")

    # 连接验证（真实 HTTP 到本地 mock）
    srv = MockLLMServer([_ok_chat()])
    _clean_env()
    aiconfig.save_config(tmp, base_url=srv.url(), model="mock-model", api_key="sk-conn-123456789")
    r = aiconfig.test_connection(aiconfig.load_config(tmp))
    check(r.get("ok") and r.get("model") == "mock-model" and srv.requests
          and srv.requests[0]["path"] == "/v1/chat/completions"
          and srv.requests[0]["auth"] == "Bearer sk-conn-123456789"
          and srv.requests[0]["body"]["messages"][0]["content"] == "ping", "配置 测试连接 真实请求 + 鉴权头")
    srv.close()

    srv = MockLLMServer([{"status": 401, "body": {"error": {"message": "invalid key"}}}])
    aiconfig.save_config(tmp, base_url=srv.url(), api_key="sk-bad-123456789999")
    r = aiconfig.test_connection(aiconfig.load_config(tmp))
    check((not r.get("ok")) and r.get("error_code") == "AUTH_FAILED" and "sk-bad" not in json.dumps(r),
          "配置 测试连接 401 → AUTH_FAILED 且不回显密钥")
    srv.close()

    pub = aiconfig.reset_key(tmp)
    r = aiconfig.test_connection(aiconfig.load_config(tmp))
    check(not r.get("ok") and r.get("error_code") == "NO_API_KEY", "配置 无密钥测试连接 → NO_API_KEY")


def test_llm_http(tmp: Path) -> None:
    _clean_env()
    srv = MockLLMServer([
        {"status": 503, "body": {"error": "busy"}},
        _ok_chat("重试成功"),
    ])
    cfg = {"base_url": srv.url(), "model": "m", "api_key": "sk-1234567890abc", "vision": False}
    msg = llm.chat(cfg, [{"role": "user", "content": "hi"}], timeout=5)
    check(msg.get("content") == "重试成功" and len(srv.requests) == 2, "llm 503 临时错误重试一次后成功")
    srv.close()

    srv = MockLLMServer([{"status": 503, "body": {}}, {"status": 503, "body": {}}])
    try:
        llm.chat(cfg | {"base_url": srv.url()}, [{"role": "user", "content": "hi"}], timeout=5)
        check(False, "llm 连续两次 503 应抛错")
    except llm.LlmError as exc:
        check(exc.code == "HTTP_503" and len(srv.requests) == 2, "llm 重试仅一次（共 2 次请求）后抛 HTTP_503")
    srv.close()

    tool_resp = {"status": 200, "body": {"choices": [{"message": {
        "role": "assistant", "content": None,
        "tool_calls": [{"id": "call_x", "type": "function",
                        "function": {"name": "list_runs", "arguments": "{\"limit\": 2}"}}]}}]}}
    srv = MockLLMServer([tool_resp])
    payload_tools = llm.tools_payload(tool_defs()[:3])
    msg = llm.chat(cfg | {"base_url": srv.url()}, [{"role": "user", "content": "x"}], tools=payload_tools, timeout=5)
    calls = llm.parse_tool_calls(msg)
    check(calls == [{"id": "call_x", "name": "list_runs", "arguments": {"limit": 2}}]
          and srv.requests[0]["body"].get("tools") and srv.requests[0]["body"].get("tool_choice") == "auto",
          "llm tool_calls 解析与 tools 请求体")
    srv.close()

    img_url = llm.build_user_content("看图", ["nope.png"], vision=True)
    check(isinstance(img_url, list) and img_url[1]["type"] == "text"
          and "（截图读取失败" in img_url[1]["text"], "llm 视觉附件：读取失败时以文本占位不崩溃")
    txt = llm.build_user_content("看图", ["x.png"], vision=False)
    check(isinstance(txt, str) and "未开启视觉" in txt, "llm 视觉关闭时降级为文本提示")


def test_sessions(tmp: Path) -> None:
    _clean_env()
    s = sessions.create_session(tmp, model="m")
    check(s["session_id"].startswith("ai-") and sessions.load_session(tmp, s["session_id"]) is not None,
          "会话 创建与读回")
    sessions.append_transcript(s, "user", "解释最近一次运行")
    sessions.append_transcript(s, "assistant", "结论……")
    sessions.append_message(s, {"role": "user", "content": "解释最近一次运行"})
    sessions.save_session(s, tmp)
    rows = sessions.list_sessions(tmp)
    check(len(rows) == 1 and rows[0]["title"] == "解释最近一次运行" and rows[0]["turns"] == 1,
          "会话 列表摘要与标题取首条用户消息")
    check(sessions.load_session(tmp, "../evil") is None, "会话 路径穿越 ID 返回 None")
    sessions.delete_session(tmp, s["session_id"])
    check(len(sessions.list_sessions(tmp)) == 0, "会话 删除")


def test_workspace(tmp: Path) -> None:
    ctx = {"schema": "pcdv.ai.workspace/1", "updated_at": "2026-12-27T10:00:00",
           "tab": {"index": 4, "id": "measure", "title": "点云测量"},
           "backend": {"id": "ort", "label": "ONNX Runtime", "status": "ready"},
           "entities": [{"id": "e1", "name": "flange_pipe.xyz", "kind": "pointcloud", "points": 37180}],
           "selected_entity": "e1",
           "algorithm": {"algo_id": "measure.feature-extract", "params": {"max_planes": 4, "use_dl": True},
                         "input_entity": "e1"},
           "views": {"layout": "single", "shading": "intensity", "color_map": "viridis",
                     "point_size": 2.0, "rgb_gain": 1.0, "lod_budget_millions": 8},
           "features": {"entity_id": "e2", "count": 11, "summary": "特征 11（平面 3 · 圆孔 6）"}}
    _write(tmp / "out" / "ai" / "context.json", json.dumps(ctx, ensure_ascii=False))
    text = workspace_text(ctx)
    check("点云测量" in text and "ONNX Runtime" in text and "flange_pipe.xyz" in text and "37180 点" in text
          and "measure.feature-extract" in text and "max_planes=4" in text and "特征 11" in text,
          "工作区上下文 紧凑文本包含页签/实体/算法/特征")
    check("不可用" in workspace_text(None), "工作区上下文 缺失时给出可执行提示")


def _prep_runs(tmp: Path) -> tuple[str, str]:
    """拷入仓库最近两条同算法运行，供解释/对比/报告使用。"""
    src_index = ROOT / "out" / "runs" / "index.jsonl"
    rows = [json.loads(l) for l in src_index.read_text(encoding="utf-8").splitlines() if l.strip()]
    algos = {}
    picked = []
    for r in reversed(rows):
        a = r.get("algo_id")
        if a not in algos:
            algos[a] = True
            picked.append(r)
        if len(picked) >= 3:
            break
    picked = list(reversed(picked))
    dst_index = tmp / "out" / "runs" / "index.jsonl"
    dst_index.parent.mkdir(parents=True, exist_ok=True)
    with dst_index.open("w", encoding="utf-8") as fh:
        for r in picked:
            fh.write(json.dumps(r, ensure_ascii=False) + "\n")
            rid = r["run_id"]
            shutil.copytree(ROOT / "out" / "runs" / rid, tmp / "out" / "runs" / rid)
    return picked[-1]["run_id"], picked[0]["run_id"]


def test_runs_and_tools(tmp: Path) -> None:
    _clean_env()
    latest_id, earliest_id = _prep_runs(tmp)

    def call(name, args):
        try:
            return execute(name, args, ctx)
        except Exception as exc:
            return getattr(exc, "payload", {"ok": False, "error": str(exc)})

    # 只读工具直接读仓库根（manifest + pcdv_cli param-schema 在仓库里；不产生任何写入）
    ctx = ToolContext(root=ROOT, session_id="ai-selftest")
    res = call("list_runs", {"limit": 5})
    check(res.get("ok") and len(res.get("runs") or []) >= 1 and res["runs"][0]["run_id"] == latest_id,
          "工具 list_runs 复用 MCP 口径（最新在前）")
    ex = call("explain_run", {})
    check(ex.get("ok") and ex["run_id"] == latest_id and ex.get("summary_zh")
          and ex["verdict"]["result"] in ("pass", "fail", "unknown") and ex.get("digest", {}).get("digest"),
          "工具 explain_run 省略 run_id 取最新并给摘要/判定/digest")
    check("判定" in ex["summary_zh"] and ("基线" in ex["summary_zh"] or "相比" in ex["summary_zh"]
                                         or ex.get("baseline") is None), "explain_run 摘要含判定与基线信息")
    cmp = call("compare_runs", {"run_id_a": earliest_id, "run_id_b": latest_id})
    check(cmp.get("ok") and cmp.get("equivalence") in ("strict", "sampled", "different"),
          "工具 compare_runs 返回三态")
    algos = call("list_algorithms", {"family": "measure"})
    check(algos.get("ok") and len(algos.get("algorithms") or []) >= 2, "工具 list_algorithms 家族过滤")
    sch = call("get_algorithm", {"algo_id": "measure.feature-extract"})
    check(sch.get("ok") and (sch.get("algorithm") or {}).get("id") == "measure.feature-extract"
          and isinstance((sch.get("params_schema") or {}).get("params"), list),
          "工具 get_algorithm 返回 manifest + 参数 schema")
    bad = call("get_algorithm", {"algo_id": "no.such-algo"})
    check(bad.get("ok") is False and bad.get("error_code") == "ALGO_NOT_FOUND", "工具 get_algorithm 未知算法 → ALGO_NOT_FOUND")
    ui = call("ui_action", {"key": "view.iso"})
    check(ui.get("ok") is False and ui.get("error_code") == "UI_UNAVAILABLE", "工具 ui_action 无桌面端 → UI_UNAVAILABLE")
    denied = call("ui_action", {"key": "file.delete"})
    check(denied.get("ok") is False and denied.get("error_code") in ("UI_UNAVAILABLE", "UI_ACTION_DENIED"),
          "工具 ui_action 非法键被拒")
    reg = call("update_skill", {"name": "no-such-skill", "expected_sha256": "0"})
    check(reg.get("ok") is False and reg.get("error_code") == "SKILL_NOT_FOUND", "工具 update_skill 未知技能 → SKILL_NOT_FOUND")
    reg2 = call("update_skill", {"name": "x", "expected_sha256": "0"})
    check(reg2.get("ok") is False and reg2.get("error_code") == "SKILL_NAME_INVALID", "工具 update_skill 非法技能名 → SKILL_NAME_INVALID")
    check(len(REGISTRY) >= 26 and any(t["needs_approval"] for t in tool_defs()),
          f"工具注册表 {len(REGISTRY)} 个，含需审批写操作")


def test_snapshots(tmp: Path) -> None:
    _clean_env()
    algo = "measure.feature-extract"
    a = snap_mod.snapshot_params(tmp, algo, {"max_planes": 4, "distance": 0.05}, "初版")
    b = snap_mod.snapshot_params(tmp, algo, {"max_planes": 5, "distance": 0.03}, "调参")
    check(a["snapshot_id"] == "s-0001" and b["snapshot_id"] == "s-0002" and b["count"] == 2,
          "快照 追加两版并编号")
    diff = snap_mod.diff_snapshots(tmp, algo)
    check(diff["a"] == "s-0001" and diff["b"] == "s-0002" and not diff["identical"]
          and diff["changed"]["max_planes"] == {"from": 4, "to": 5} and "max_planes" in diff["summary"],
          "快照 diff 识别参数变化")
    res = snap_mod.restore_snapshot(tmp, algo, "s-0001")
    check(res["params"]["max_planes"] == 4 and res["previous_active"] == "s-0002", "快照 恢复到 s-0001")
    u = snap_mod.undo_snapshot(tmp, algo)
    check(u["ok"] and u["snapshot_id"] == "s-0002", "快照 undo 回到上一版 s-0002")
    try:
        snap_mod.undo_snapshot(tmp, "no.such")
        check(False, "快照 无记录应报错")
    except Exception as exc:
        check(getattr(exc, "payload", {}).get("error_code") == "SNAPSHOT_NOT_FOUND", "快照 无记录 → SNAPSHOT_NOT_FOUND")
    snap_mod.snapshot_params(tmp, "other.algo", {"k": 1})
    ls = snap_mod.list_snapshots(tmp)
    check(ls["algo_count"] == 2 and any(x["algo_id"] == algo and x["count"] == 2 for x in ls["algorithms"]),
          "快照 list 汇总多个算法")


def test_skills(tmp: Path) -> None:
    _clean_env()
    shutil.copytree(ROOT / "skills", tmp / "skills")
    _write(tmp / "README.md", "see skills/defect-eval for usage\n")
    _write(tmp / "docs" / "x.md", "技能见 skills/defect-eval/\n")
    ls = skills_mod.list_skills(tmp)
    check(ls["count"] == 3 and any(s["name"] == "defect-eval" for s in ls["skills"]), "技能 列出现有 3 个")
    rd = skills_mod.read_skill(tmp, "defect-eval")
    refs = rd["references"]
    check(len(rd["sha256"]) == 64 and "references" in rd and "README.md" in refs and "docs/x.md" in refs,
          "技能 read 返回 SHA-256 与引用影响面")
    try:
        skills_mod.update_skill(tmp, "defect-eval", "0" * 64, append="\n补充\n")
        check(False, "技能 错误哈希应拒绝")
    except Exception as exc:
        check(getattr(exc, "payload", {}).get("error_code") == "SKILL_HASH_MISMATCH", "技能 哈希不匹配 → SKILL_HASH_MISMATCH")
    try:
        skills_mod.update_skill(tmp, "defect-eval", rd["sha256"], append="\n补充一条\n")
        check(False, "技能 被引用未确认应拒绝")
    except Exception as exc:
        p = getattr(exc, "payload", {})
        check(p.get("error_code") == "SKILL_IMPACT_UNCONFIRMED" and "README.md" in (p.get("references") or []),
              "技能 被引用未确认 → SKILL_IMPACT_UNCONFIRMED 并列出影响文件")
    up = skills_mod.update_skill(tmp, "defect-eval", rd["sha256"], append="\n## 补充\n- 追加行\n",
                                 confirmed_impact=True)
    check(up["ok"] and up["sha256_before"] == rd["sha256"] and up["sha256_after"] != rd["sha256"]
          and "追加行" in skills_mod.read_skill(tmp, "defect-eval")["content"], "技能 确认后追加成功并更新哈希")
    h = skills_mod.skill_help()
    check("module" not in h["template"] and "skills/<name>/SKILL.md" in " ".join(h["rules"]), "技能 skill_help 模板与约束")
    cr = skills_mod.create_skill(tmp, "gap-check", "检测轮廓缺口并输出最大宽度", tools=["list_runs", "explain_run"])
    content = skills_mod.read_skill(tmp, "gap-check")["content"]
    check(cr["ok"] and "name: gap-check" in content and "## 适用场景" in content and "## 禁止事项" in content,
          "技能 create 生成带 frontmatter 与四章节的骨架")
    try:
        skills_mod.create_skill(tmp, "gap-check", "重复创建")
        check(False, "技能 重名应拒绝")
    except Exception as exc:
        check(getattr(exc, "payload", {}).get("error_code") == "SKILL_EXISTS", "技能 重名 → SKILL_EXISTS")
    try:
        skills_mod.create_skill(tmp, "Bad Name!", "x")
        check(False, "技能 非法名应拒绝")
    except Exception as exc:
        check(getattr(exc, "payload", {}).get("error_code") == "SKILL_NAME_INVALID", "技能 非法名 → SKILL_NAME_INVALID")
    try:
        skills_mod.update_skill(tmp, "gap-check", cr["sha256"], content="no frontmatter")
        check(False, "技能 破坏格式应拒绝")
    except Exception as exc:
        check(getattr(exc, "payload", {}).get("error_code") in ("SKILL_FRONTMATTER_INVALID",),
              "技能 破坏 frontmatter → SKILL_FRONTMATTER_INVALID")
    check("## 适用场景" in skills_mod.read_skill(tmp, "gap-check")["content"], "技能 校验失败不改动原文件")


def _tiny_png(path: Path) -> None:
    # 1x1 PNG
    data = base64.b64decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg==")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def test_report(tmp: Path) -> None:
    _clean_env()
    _prep_runs(tmp)
    _tiny_png(tmp / "out" / "ai" / "shots" / "view_a.png")
    _tiny_png(tmp / "out" / "ai" / "shots" / "view_b.png")
    res = report_mod.create_report(
        tmp, "特征抽取验证报告", "在法兰管件上运行特性抽取，11 个特征、覆盖率 79.5%。",
        title_en="Feature Extraction Report", summary_en="11 features extracted on flange pipe.",
        run_ids=None, images=["out/ai/shots/view_a.png", "out/ai/shots/view_b.png"])
    p = tmp / res["path"]
    html = p.read_text(encoding="utf-8")
    check(res["ok"] and p.exists() and res["path"].startswith("reports/ai_report_")
          and res["languages"] == ["zh", "en"] and res["images"] == 2, "报告 生成文件与语言/图片计数")
    check("data:image/png;base64," in html and "data-theme" in html and "themeBtn" in html
          and "data-set-lang" in html and "view_a.png" in html, "报告 自包含：Base64 截图 + 主题/语言切换")
    check(html.count("data:image/png;base64,") == 2 and "purple" not in html.lower() and "linear-gradient" not in html,
          "报告 图片内嵌 2 张且无紫粉渐变")
    rd = report_mod.read_report(tmp)
    check(rd["ok"] and rd["page"] == res["page"] and "特征抽取验证报告" in rd["text"], "报告 read 最新页纯文本含标题")
    rd2 = report_mod.read_report(tmp, query="11 features")
    check("11 features" in rd2["text"], "报告 read 支持 query 检索")
    res2 = report_mod.create_report(tmp, "仅中文报告", "未提供英文译文，English 按钮应禁用。")
    check(res2["languages"] == ["zh"] and "data-set-lang='en' disabled" in (tmp / res2["path"]).read_text(encoding="utf-8"),
          "报告 缺译文语言按钮禁用")
    try:
        report_mod.create_report(tmp, "t", "s", images=["../outside.png"])
        check(False, "报告 越界图片路径应拒绝")
    except Exception as exc:
        check(getattr(exc, "payload", {}).get("error_code") in ("IMAGE_PATH_DENIED", "IMAGE_NOT_FOUND"),
              "报告 越界截图路径被拒")


def test_agent_mock(tmp: Path) -> None:
    _clean_env()
    _prep_runs(tmp)
    _write(tmp / "out" / "ai" / "context.json", json.dumps({
        "updated_at": "2026-12-27T10:00:00", "tab": {"index": 4, "id": "measure", "title": "点云测量"},
        "algorithm": {"algo_id": "measure.feature-extract", "params": {"max_planes": 4}}}))
    mock_file = tmp / "mock1.json"
    _write(mock_file, json.dumps([
        {"role": "assistant", "content": "", "tool_calls": [
            {"id": "c1", "name": "workspace_text", "arguments": {}},
            {"id": "c2", "name": "list_runs", "arguments": {"limit": 2}}]},
        {"role": "assistant", "content": "当前在点云测量页签，最近有运行记录。"},
    ], ensure_ascii=False))
    os.environ["PCDV_AI_MOCK_FILE"] = str(mock_file)
    s = sessions.create_session(tmp)
    events = []
    ctx = ToolContext(root=tmp, session_id=s["session_id"], emit=lambda k, **kw: events.append({"kind": k, **kw}))
    res = agent.run_turn(tmp, s, "现在是什么状态？", ctx)
    kinds = [e["kind"] for e in events]
    check(res["ok"] and res["mode"] == "mock" and res["tool_calls"] == 2
          and "点云测量页签" in res["message"], "Agent mock：两个工具调用后给出最终回答")
    check("tool_call" in kinds and kinds.count("tool_call") == 2 and kinds.count("tool_result") == 2
          and "assistant_message" in kinds and kinds[-1] == "state", "Agent 事件序列：tool_call×2 → tool_result×2 → assistant_message → idle")
    saved = sessions.load_session(tmp, s["session_id"])
    roles = [t["role"] for t in saved["transcript"]]
    check(roles[:1] == ["user"] and "tool" in roles and roles[-1] == "assistant"
          and any(m.get("role") == "tool" for m in saved["messages"]), "Agent 会话落盘：transcript 与 messages 含工具结果")
    audit = tmp / "out" / "ai" / "audit.jsonl"
    audit_text = audit.read_text(encoding="utf-8") if audit.exists() else ""
    check(audit.exists() and '"tool": "list_runs"' in audit_text and '"tool": "workspace_text"' in audit_text,
          "Agent 审计：工具调用写入 out/ai/audit.jsonl")
    os.environ.pop("PCDV_AI_MOCK_FILE")

    # 审批拒绝：写操作必须被拦下
    s2 = sessions.create_session(tmp)
    target = tmp / "skills" / "rejected-skill"
    mock2 = tmp / "mock2.json"
    _write(mock2, json.dumps([
        {"role": "assistant", "content": "", "tool_calls": [
            {"id": "w1", "name": "create_skill", "arguments": {"name": "rejected-skill", "description": "不应创建"}}]},
        {"role": "assistant", "content": "已取消，未创建技能。"},
    ], ensure_ascii=False))
    os.environ["PCDV_AI_MOCK_FILE"] = str(mock2)
    seen = []

    def deny(name, args, impact):
        seen.append((name, impact))
        return False

    ctx2 = ToolContext(root=tmp, session_id=s2["session_id"], approve=deny)
    res2 = agent.run_turn(tmp, s2, "建一个技能", ctx2)
    check(res2["ok"] and not target.exists() and seen and "skills/rejected-skill" in seen[0][1]
          and "已取消" in res2["message"], "Agent 审批拒绝：写操作不落盘并回填 USER_REJECTED")
    tool_msgs = [m for m in sessions.load_session(tmp, s2["session_id"])["messages"] if m.get("role") == "tool"]
    check(tool_msgs and "USER_REJECTED" in tool_msgs[0]["content"], "Agent 拒绝结果写回 messages 供模型续答")
    os.environ.pop("PCDV_AI_MOCK_FILE")

    # 审批通过 + 瞬时错误重试（mock __transient__）
    s3 = sessions.create_session(tmp)
    mock3 = tmp / "mock3.json"
    _write(mock3, json.dumps([
        {"__transient__": True},
        {"role": "assistant", "content": "", "tool_calls": [
            {"id": "w2", "name": "create_skill", "arguments": {"name": "approved-skill", "description": "经审批创建"}}]},
        {"role": "assistant", "content": "已创建技能 approved-skill。"},
    ], ensure_ascii=False))
    os.environ["PCDV_AI_MOCK_FILE"] = str(mock3)
    ctx3 = ToolContext(root=tmp, session_id=s3["session_id"], approve=lambda n, a, i: True)
    res3 = agent.run_turn(tmp, s3, "新建一个技能", ctx3)
    check(res3["ok"] and (tmp / "skills" / "approved-skill" / "SKILL.md").exists(),
          "Agent 审批通过：create_skill 落盘（mock 首条 __transient__ 被跳过）")
    os.environ.pop("PCDV_AI_MOCK_FILE")

    # 离线路由
    s4 = sessions.create_session(tmp)
    ctx4 = ToolContext(root=tmp, session_id=s4["session_id"])
    res4 = agent.run_turn(tmp, s4, "解释最近一次运行", ctx4)
    check(res4["ok"] and res4["mode"] == "offline" and "判定" in res4["message"], "离线路由：解释最近一次运行")
    res5 = agent.run_turn(tmp, s4, "四视口", ctx4)
    check(res5["ok"] and res5["tool_calls"] == 1 and "UI_UNAVAILABLE" in res5["message"], "离线路由：界面动作在无桌面端时明确提示")


def test_bridge(tmp: Path) -> None:
    _clean_env()
    _write(tmp / "out" / "ai" / "context.json", json.dumps({
        "updated_at": "2026-12-27T10:00:00", "tab": {"index": 0, "id": "file", "title": "文件"},
        "entities": [], "algorithm": {}}))
    mock_file = tmp / "mock_bridge.json"
    _write(mock_file, json.dumps([
        {"role": "assistant", "content": "", "tool_calls": [
            {"id": "b1", "name": "create_skill", "arguments": {"name": "bridge-skill", "description": "桥接测试"}}]},
        {"role": "assistant", "content": "技能已创建。"},
        {"role": "assistant", "content": "", "tool_calls": [
            {"id": "b2", "name": "ui_action", "arguments": {"key": "view.iso"}}]},
        {"role": "assistant", "content": "已切到等轴测视图。"},
    ], ensure_ascii=False))
    env = os.environ.copy()
    env["PCDV_AI_MOCK_FILE"] = str(mock_file)
    env["PYTHONIOENCODING"] = "utf-8"
    proc = subprocess.Popen([sys.executable, str(ROOT / "tools" / "ai" / "pcdv_ai.py"), "--bridge", "--root", str(tmp)],
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env,
                            cwd=str(ROOT))
    import queue
    q: "queue.Queue[dict]" = queue.Queue()
    msgs: list[dict] = []

    def reader():
        for line in proc.stdout:
            line = line.strip()
            if not line:
                continue
            try:
                q.put(json.loads(line.decode("utf-8")))
            except ValueError:
                q.put({"type": "bad_line", "raw": line.decode("utf-8", "replace")})

    threading.Thread(target=reader, daemon=True).start()

    def send(obj):
        proc.stdin.write((json.dumps(obj, ensure_ascii=False) + "\n").encode("utf-8"))
        proc.stdin.flush()

    def read_until(pred, timeout=20):
        end = time.time() + timeout
        while time.time() < end:
            try:
                m = q.get(timeout=max(0.05, end - time.time()))
            except queue.Empty:
                break
            msgs.append(m)
            if pred(m):
                return m
        return None

    send({"type": "hello", "context": {"tab": {"id": "file"}}})
    ready = read_until(lambda m: m.get("type") == "ready")
    check(ready and ready.get("ui") is True and ready.get("tools") == len(REGISTRY)
          and ready.get("mode") == "mock" and ready.get("config", {}).get("key_masked") is not None,
          "桥 hello → ready（工具数 / 模式 / 掩码配置）")
    send({"type": "config_set", "base_url": "http://127.0.0.1:9/v1", "model": "bridge-model", "api_key": "sk-bridge-12345678"})
    cfg_msg = read_until(lambda m: m.get("type") == "config")
    check(cfg_msg and cfg_msg["config"]["key_masked"] == "sk-****5678" and cfg_msg["config"]["model"] == "bridge-model"
          and "sk-bridge-1234" not in json.dumps(cfg_msg), "桥 配置保存回传掩码")
    send({"type": "chat", "id": "u1", "text": "建一个技能"})
    ap = read_until(lambda m: m.get("type") == "event" and m.get("kind") == "need_approval")
    check(ap and ap["tool"] == "create_skill" and "skills/bridge-skill" in ap.get("impact", ""), "桥 need_approval 事件含工具与影响面")
    send({"type": "approval", "request_id": ap["request_id"], "allow": True})
    done = read_until(lambda m: m.get("type") == "turn_done")
    check(done and done.get("ok") and (tmp / "skills" / "bridge-skill" / "SKILL.md").exists(),
          "桥 审批通过后工具落盘并 turn_done")
    send({"type": "chat", "id": "u2", "text": "等轴测"})
    ui_req = read_until(lambda m: m.get("type") == "ui_request")
    check(ui_req and ui_req["tool"] == "ui_action" and ui_req["args"].get("key") == "view.iso", "桥 ui_request 发给桌面端")
    send({"type": "ui_result", "request_id": ui_req["request_id"], "ok": True,
          "data": {"ok": True, "key": "view.iso", "summary": "已切换到等轴测"}})
    done2 = read_until(lambda m: m.get("type") == "turn_done")
    check(done2 and done2.get("ok") and "等轴测" in done2.get("message", ""), "桥 ui_result 回填后完成本轮")
    send({"type": "list_sessions"})
    sl = read_until(lambda m: m.get("type") == "sessions")
    check(sl and len(sl["sessions"]) >= 1 and sl["sessions"][0]["turns"] >= 2, "桥 会话列表含本轮记录")
    send({"type": "shutdown"})
    try:
        proc.wait(timeout=10)
    except subprocess.TimeoutExpired:
        proc.kill()
    check(proc.returncode == 0, "桥 shutdown 正常退出")


def main() -> int:
    keep = "--keep" in sys.argv
    tmp = Path(tempfile.mkdtemp(prefix="pcdv_ai_selftest_"))
    only = None
    for a in sys.argv[1:]:
        if a.startswith("--only="):
            only = a.split("=", 1)[1]
    tests = {
        "config": test_config, "llm": test_llm_http, "sessions": test_sessions, "workspace": test_workspace,
        "tools": test_runs_and_tools, "snapshots": test_snapshots, "skills": test_skills,
        "report": test_report, "agent": test_agent_mock, "bridge": test_bridge,
    }
    try:
        for name, fn in tests.items():
            if only and name != only:
                continue
            sub = tmp / name
            sub.mkdir(parents=True, exist_ok=True)
            try:
                fn(sub)
            except Exception as exc:  # 单个模块异常也算失败，不中断后续
                import traceback
                traceback.print_exc()
                check(False, f"{name} 模块未捕获异常", str(exc))
    finally:
        if not keep:
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print("临时目录保留：", tmp)
    print(f"SELFTEST {PASS} PASS {FAIL} FAIL")
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
