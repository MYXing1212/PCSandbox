# -*- coding: utf-8 -*-
"""report.py — AI 测试报告：自包含 HTML、主题/语言切换、内嵌实测截图。

参考 MossFlow `create_report` / `read_report`：
  - 把实际运行结论与数据生成 HTML 报告（reports/ai_report_<时间戳>.html）；
  - 内嵌实测图像（Base64，最多 6 张）—— 本机取视口截图或指定截图；
  - 语言齐备才开放切换：中文 / English / 한국어（未提供的语言按钮禁用并注明）；
  - 自带亮色/暗色主题切换；可在「运行记录」或浏览器直接打开。
"""
from __future__ import annotations

import base64
import datetime as _dt
import html
import json
import re
from pathlib import Path

from . import AI_VERSION
from .aiconfig import repo_root
from .runs import ToolError, explain_run
from .workspace import load_context, workspace_text

IMAGE_EXT = {".png", ".jpg", ".jpeg"}
MAX_IMAGES = 6
MAX_IMAGE_BYTES = 2_500_000

LANG_LABELS = {"zh": "中文", "en": "English", "ko": "한국어"}

# 界面/章节标签（三种语言）
T = {
    "zh": {
        "report": "AI 测试报告", "overview": "结论概述", "runs": "运行数据",
        "run_id": "运行 ID", "algo": "算法", "verdict": "判定", "status": "状态",
        "backend": "后端", "duration": "耗时 (ms)", "source": "来源", "created": "时间",
        "metrics": "关键指标", "digest": "指纹 (digest)", "baseline": "与基线对比",
        "workspace": "工作区快照", "images": "实测截图", "conclusion": "判定与结论",
        "meta": "生成信息", "tool": "生成工具", "version": "版本", "time": "生成时间",
        "theme": "切换主题", "lang": "语言", "no_runs": "本次报告未关联运行记录。",
        "no_images": "未附截图（可用 ui_capture_view 采集视口后重新生成）。",
        "missing_lang": "未提供该语言译文，按钮已禁用。",
    },
    "en": {
        "report": "AI Test Report", "overview": "Overview", "runs": "Run Data",
        "run_id": "Run ID", "algo": "Algorithm", "verdict": "Verdict", "status": "Status",
        "backend": "Backend", "duration": "Duration (ms)", "source": "Source", "created": "Time",
        "metrics": "Key Metrics", "digest": "Digest", "baseline": "Baseline Comparison",
        "workspace": "Workspace Snapshot", "images": "Captured Evidence", "conclusion": "Verdict & Notes",
        "meta": "Report Meta", "tool": "Tool", "version": "Version", "time": "Generated",
        "theme": "Toggle theme", "lang": "Language", "no_runs": "No runs are linked to this report.",
        "no_images": "No screenshots attached.",
        "missing_lang": "Translation not provided; language disabled.",
    },
    "ko": {
        "report": "AI 테스트 보고서", "overview": "요약", "runs": "실행 데이터",
        "run_id": "실행 ID", "algo": "알고리즘", "verdict": "판정", "status": "상태",
        "backend": "백엔드", "duration": "소요 시간 (ms)", "source": "출처", "created": "시간",
        "metrics": "핵심 지표", "digest": "다이제스트", "baseline": "기준 대비",
        "workspace": "작업 공간 스냅샷", "images": "실측 스크린샷", "conclusion": "판정 및 결론",
        "meta": "생성 정보", "tool": "도구", "version": "버전", "time": "생성 시간",
        "theme": "테마 전환", "lang": "언어", "no_runs": "연결된 실행 기록이 없습니다.",
        "no_images": "첨부된 스크린샷이 없습니다.",
        "missing_lang": "번역이 제공되지 않아 비활성화되었습니다.",
    },
}


def _now() -> str:
    return _dt.datetime.now().strftime("%Y-%m-%dT%H:%M:%S")


def _eseq(s) -> str:
    return html.escape(str(s if s is not None else ""), quote=True)


def _fmt(v) -> str:
    if isinstance(v, bool):
        return "是" if v else "否"
    if isinstance(v, float):
        return f"{v:.4g}"
    return str(v)


def _strip_html(text: str) -> str:
    text = re.sub(r"(?is)<(script|style).*?</\1>", " ", text)
    text = re.sub(r"(?s)<[^>]+>", " ", text)
    text = html.unescape(text)
    text = re.sub(r"[ \t\r\f\v]+", " ", text)
    text = re.sub(r"\n\s*\n+", "\n", text)
    return text.strip()


def _resolve_images(root, images) -> list[dict]:
    r = repo_root(root)
    out = []
    for raw in (images or [])[:MAX_IMAGES]:
        p = Path(raw)
        if not p.is_absolute():
            p = r / p
        try:
            p = p.resolve()
            p.relative_to(r)
        except (OSError, ValueError):
            raise ToolError({"ok": False, "error_code": "IMAGE_PATH_DENIED",
                             "error": f"截图路径必须位于仓库内：{raw}"})
        if not p.exists():
            raise ToolError({"ok": False, "error_code": "IMAGE_NOT_FOUND", "error": f"截图不存在：{raw}"})
        if p.suffix.lower() not in IMAGE_EXT:
            raise ToolError({"ok": False, "error_code": "IMAGE_TYPE_INVALID",
                             "error": f"只支持 PNG/JPG 截图：{raw}"})
        data = p.read_bytes()
        if len(data) > MAX_IMAGE_BYTES:
            raise ToolError({"ok": False, "error_code": "IMAGE_TOO_LARGE",
                             "error": f"截图超过 {MAX_IMAGE_BYTES} 字节：{raw}"})
        mime = "image/png" if p.suffix.lower() == ".png" else "image/jpeg"
        out.append({"name": p.name, "rel": p.relative_to(r).as_posix(),
                    "data_url": f"data:{mime};base64," + base64.b64encode(data).decode("ascii"),
                    "bytes": len(data)})
    return out


def _tr(lang: str, key: str, fallback_text: str | None = None) -> str:
    """取标签；对于标题/摘要等正文文案，若该语言未提供则回落中文原文并标注。"""
    if fallback_text:
        return fallback_text
    return T.get(lang, T["zh"]).get(key, key)


def create_report(root, title: str, summary: str, title_en: str = "", summary_en: str = "",
                  title_ko: str = "", summary_ko: str = "", body: str = "", body_en: str = "",
                  run_ids: list | None = None, images: list | None = None) -> dict:
    if not (title or "").strip() or not (summary or "").strip():
        raise ToolError({"ok": False, "error_code": "PARAM_MISSING", "error": "title 与 summary 不能为空"})
    r = repo_root(root)
    runs = []
    ids = list(run_ids or [])
    if not ids:
        try:
            ex = explain_run({"run_id": None}, r)
            ids = [ex["run_id"]]
        except ToolError:
            ids = []
    for rid in ids[:3]:
        try:
            runs.append(explain_run({"run_id": rid}, r))
        except ToolError as exc:
            raise ToolError({"ok": False, "error_code": "RUN_NOT_FOUND",
                             "error": f"无法读取运行 {rid}：{exc}", "run_id": rid})
    imgs = _resolve_images(r, images)
    ctx = load_context(r)
    ws_text = workspace_text(ctx) if ctx else ""

    langs = ["zh"]
    if (title_en or "").strip() and (summary_en or "").strip():
        langs.append("en")
    if (title_ko or "").strip() and (summary_ko or "").strip():
        langs.append("ko")

    texts = {
        "zh": {"title": title.strip(), "summary": summary.strip(), "body": (body or "").strip()},
        "en": {"title": (title_en or title).strip(), "summary": (summary_en or summary).strip(),
               "body": (body_en or "").strip(), "fallback": not (title_en or "").strip()},
        "ko": {"title": (title_ko or title).strip(), "summary": (summary_ko or summary).strip(),
               "body": "", "fallback": not (title_ko or "").strip()},
    }

    # 运行表格
    run_rows, metric_blocks, baseline_blocks = [], [], []
    for ex in runs:
        v = ex.get("verdict") or {}
        run_rows.append(
            f"<tr><td><code>{_eseq(ex['run_id'])}</code></td><td>{_eseq(ex.get('algo_id'))}</td>"
            f"<td><span class='badge v-{_eseq(v.get('result', 'unknown'))}'>{_eseq(v.get('word', ''))}</span></td>"
            f"<td>{_eseq(ex.get('status'))}</td><td>{_eseq(ex.get('backend'))}</td>"
            f"<td>{_eseq(ex.get('duration_ms'))}</td><td>{_eseq(ex.get('source'))}</td>"
            f"<td>{_eseq(ex.get('created_at'))}</td></tr>")
        rows = "".join(
            f"<tr><td>{_eseq(m['key'])}</td><td class='num'>{_eseq(_fmt(m['value']))}</td>"
            f"<td>{_eseq(m.get('unit') or '—')}</td><td>{_eseq('偏高' if m.get('direction') == 'higher' else '偏低')}</td></tr>"
            for m in ex.get("key_metrics") or [])
        metric_blocks.append(
            f"<h3>{_eseq(ex['run_id'])} · {_eseq(ex.get('algo_id'))}</h3>"
            f"<table><thead><tr><th>{T['zh']['metrics']}</th><th>值</th><th>单位</th><th>方向</th></tr></thead>"
            f"<tbody>{rows}</tbody></table>"
            f"<p class='muted'>digest: <code>{_eseq((ex.get('digest') or {}).get('digest', ''))}</code>"
            f" · strict={str((ex.get('digest') or {}).get('strict')).lower()}</p>"
            f"<p>{_eseq(ex.get('summary_zh', ''))}</p>")
        bl = ex.get("baseline")
        if bl:
            parts = [f"{_eseq(bl.get('run_id'))}：{_eseq(bl.get('equivalence_word'))}"]
            for c in (bl.get("param_changes") or [])[:8]:
                parts.append(f"参数 {_eseq(c.get('key'))} {_eseq(_fmt(c.get('from')))} → {_eseq(_fmt(c.get('to')))}")
            for c in (bl.get("metric_changes") or [])[:8]:
                parts.append(f"指标 {_eseq(c.get('key'))} {_eseq(_fmt(c.get('from')))} → {_eseq(_fmt(c.get('to')))}")
            baseline_blocks.append("<li>" + "；".join(parts) + "</li>")

    imgs_html = "".join(
        f"<figure><img src='{img['data_url']}' alt='{_eseq(img['name'])}'/>"
        f"<figcaption>{_eseq(img['name'])} · {img['bytes']} 字节 · {_eseq(img['rel'])}</figcaption></figure>"
        for img in imgs)
    if not imgs_html:
        imgs_html = f"<p class='muted' data-i18n='no_images'>{T['zh']['no_images']}</p>"

    runs_html = (
        "<table><thead><tr>"
        f"<th data-i18n='run_id'>{T['zh']['run_id']}</th><th data-i18n='algo'>{T['zh']['algo']}</th>"
        f"<th data-i18n='verdict'>{T['zh']['verdict']}</th><th data-i18n='status'>{T['zh']['status']}</th>"
        f"<th data-i18n='backend'>{T['zh']['backend']}</th><th data-i18n='duration'>{T['zh']['duration']}</th>"
        f"<th data-i18n='source'>{T['zh']['source']}</th><th data-i18n='created'>{T['zh']['created']}</th>"
        "</tr></thead><tbody>" + "".join(run_rows) + "</tbody></table>"
        if run_rows else f"<p class='muted'>{T['zh']['no_runs']}</p>")

    meta_rows = (
        f"<tr><td>{T['zh']['tool']}</td><td>CloudSentry AI（pcdv_ai）</td></tr>"
        f"<tr><td>{T['zh']['version']}</td><td>{_eseq(AI_VERSION)}</td></tr>"
        f"<tr><td>{T['zh']['time']}</td><td>{_eseq(_now())}</td></tr>"
        f"<tr><td>{T['zh']['lang']}</td><td>{_eseq(' / '.join(LANG_LABELS[l] for l in langs))}</td></tr>")

    blocks = {
        l: ""
        for l in ("zh", "en", "ko")
    }
    for l in langs:
        tx = texts[l]
        blocks[l] = (
            f"<section class='card hero' data-lang='{l}'><h1>{_eseq(tx['title'])}</h1>"
            f"<p class='lead'>{_eseq(tx['summary'])}</p>"
            + (f"<p>{_eseq(tx['body'])}</p>" if tx.get("body") else "")
            + "</section>"
        )

    lang_buttons = []
    for l in ("zh", "en", "ko"):
        disabled = "" if l in langs else " disabled title='missing'"
        lang_buttons.append(f"<button type='button' data-set-lang='{l}'{disabled}>{LANG_LABELS[l]}</button>")

    doc = f"""<!doctype html>
<html lang="zh-CN" data-theme="light">
<head>
<meta charset="utf-8"/>
<meta name="viewport" content="width=device-width, initial-scale=1"/>
<title>{_eseq(title)}</title>
<style>
:root {{
  --bg: #f4f6f8; --panel: #ffffff; --fg: #17212b; --muted: #5b6876; --line: #d9e0e7;
  --accent: #0f6e8c; --accent-soft: #e3f1f5; --ok: #1c7c46; --bad: #b3261e; --warn: #8a5a00;
}}
html[data-theme="dark"] {{
  --bg: #0f1418; --panel: #171e24; --fg: #e6edf3; --muted: #93a1af; --line: #2a353f;
  --accent: #4fb6d4; --accent-soft: #12303a; --ok: #55c98a; --bad: #ff7b72; --warn: #e3b341;
}}
* {{ box-sizing: border-box; }}
body {{ margin: 0; background: var(--bg); color: var(--fg);
  font-family: "Segoe UI", "Microsoft YaHei", "Noto Sans SC", system-ui, sans-serif; line-height: 1.6; }}
header.bar {{ position: sticky; top: 0; z-index: 5; display: flex; gap: 12px; align-items: center;
  justify-content: space-between; padding: 12px 24px; background: var(--panel); border-bottom: 1px solid var(--line); }}
header.bar .brand {{ font-weight: 600; letter-spacing: .02em; }}
header.bar .actions {{ display: flex; gap: 8px; flex-wrap: wrap; }}
button {{ font: inherit; font-size: 13px; padding: 6px 10px; border-radius: 6px; cursor: pointer;
  background: var(--panel); color: var(--fg); border: 1px solid var(--line); }}
button:hover:not([disabled]) {{ border-color: var(--accent); color: var(--accent); }}
button[aria-pressed="true"] {{ background: var(--accent-soft); border-color: var(--accent); color: var(--accent); }}
button[disabled] {{ opacity: .4; cursor: not-allowed; }}
main {{ max-width: 1080px; margin: 0 auto; padding: 24px; }}
h2 {{ margin: 28px 0 12px; font-size: 18px; border-left: 3px solid var(--accent); padding-left: 10px; }}
h3 {{ margin: 18px 0 8px; font-size: 14px; color: var(--muted); font-weight: 600; }}
.card {{ background: var(--panel); border: 1px solid var(--line); border-radius: 8px; padding: 18px 20px; }}
.hero h1 {{ margin: 0 0 8px; font-size: 24px; }}
.hero .lead {{ margin: 0; font-size: 15px; color: var(--muted); }}
table {{ width: 100%; border-collapse: collapse; margin: 10px 0 14px; background: var(--panel);
  border: 1px solid var(--line); border-radius: 6px; overflow: hidden; font-size: 13px; }}
th, td {{ text-align: left; padding: 8px 10px; border-bottom: 1px solid var(--line); vertical-align: top; }}
th {{ background: var(--accent-soft); font-weight: 600; }}
td.num {{ text-align: right; font-variant-numeric: tabular-nums; }}
code, pre {{ font-family: Consolas, "Cascadia Mono", monospace; font-size: 12px; }}
pre {{ background: var(--panel); border: 1px solid var(--line); border-radius: 6px; padding: 12px;
  overflow: auto; white-space: pre-wrap; }}
.muted {{ color: var(--muted); font-size: 12px; }}
.badge {{ display: inline-block; padding: 1px 8px; border-radius: 999px; font-size: 12px; border: 1px solid var(--line); }}
.v-pass {{ color: var(--ok); border-color: var(--ok); }}
.v-fail {{ color: var(--bad); border-color: var(--bad); }}
.v-unknown {{ color: var(--warn); border-color: var(--warn); }}
figure {{ margin: 0 0 16px; }}
figure img {{ max-width: 100%; border: 1px solid var(--line); border-radius: 6px; display: block; }}
figcaption {{ color: var(--muted); font-size: 12px; margin-top: 6px; }}
td.i18n {{ display: none; }}
</style>
</head>
<body>
<header class="bar">
  <div class="brand">CloudSentry · {T['zh']['report']}</div>
  <div class="actions">
    <button type="button" id="themeBtn">{T['zh']['theme']}</button>
    {"".join(lang_buttons)}
  </div>
</header>
<main>
  <div id="heroHost"></div>
  <section data-lang-block="zh" style="display:none">{blocks['zh']}</section>
  <section data-lang-block="en" style="display:none">{blocks['en']}</section>
  <section data-lang-block="ko" style="display:none">{blocks['ko']}</section>

  <h2 data-i18n="runs">{T['zh']['runs']}</h2>
  {runs_html}
  {('<h2 data-i18n="metrics">' + T['zh']['metrics'] + '</h2>' + ''.join(metric_blocks)) if metric_blocks else ''}
  {('<h2 data-i18n="baseline">' + T['zh']['baseline'] + '</h2><ul>' + ''.join(baseline_blocks) + '</ul>') if baseline_blocks else ''}
  {('<h2 data-i18n="workspace">' + T['zh']['workspace'] + '</h2><pre>' + _eseq(ws_text) + '</pre>') if ws_text else ''}

  <h2 data-i18n="images">{T['zh']['images']}</h2>
  {imgs_html}

  <h2 data-i18n="conclusion">{T['zh']['conclusion']}</h2>
  <section class="card">
    <div id="summaryHost"></div>
  </section>

  <h2 data-i18n="meta">{T['zh']['meta']}</h2>
  <table>{meta_rows}</table>
</main>
<script>
const LABELS = {json.dumps(T, ensure_ascii=False)};
const TEXTS = {json.dumps(texts, ensure_ascii=False)};
const LANGS = {json.dumps(langs)};
let lang = "zh";
function applyLang(l) {{
  if (!LANGS.includes(l)) return;
  lang = l;
  document.querySelectorAll("[data-lang-block]").forEach(el => {{
    el.style.display = el.getAttribute("data-lang-block") === l ? "" : "none";
  }});
  document.querySelectorAll("[data-set-lang]").forEach(btn => {{
    btn.setAttribute("aria-pressed", btn.getAttribute("data-set-lang") === l ? "true" : "false");
  }});
  const map = LABELS[l] || LABELS.zh;
  document.querySelectorAll("[data-i18n]").forEach(el => {{
    const k = el.getAttribute("data-i18n");
    if (map[k]) el.textContent = map[k];
  }});
  const tx = TEXTS[l] || TEXTS.zh;
  const notProvided = tx.fallback ? " " + (map.missing_lang || "") : "";
  document.getElementById("summaryHost").innerHTML =
    "<p><strong>" + (tx.title || "") + "</strong></p><p>" + (tx.summary || "") + notProvided + "</p>";
  document.documentElement.lang = l === "zh" ? "zh-CN" : (l === "ko" ? "ko" : "en");
}}
document.querySelectorAll("[data-set-lang]").forEach(btn => {{
  btn.addEventListener("click", () => applyLang(btn.getAttribute("data-set-lang")));
}});
document.getElementById("themeBtn").addEventListener("click", () => {{
  const root = document.documentElement;
  root.setAttribute("data-theme", root.getAttribute("data-theme") === "dark" ? "light" : "dark");
}});
applyLang(LANGS[0] || "zh");
</script>
</body>
</html>
"""

    out_dir = r / "reports"
    out_dir.mkdir(parents=True, exist_ok=True)
    ts = _dt.datetime.now().strftime("%Y%m%d_%H%M%S")
    page = f"ai_report_{ts}.html"
    path = out_dir / page
    n = 1
    while path.exists():
        page = f"ai_report_{ts}_{n}.html"
        path = out_dir / page
        n += 1
    path.write_text(doc, encoding="utf-8")
    return {"ok": True, "page": page, "path": f"reports/{page}", "title": title.strip(),
            "bytes": len(doc.encode("utf-8")), "images": len(imgs), "languages": langs,
            "runs": [x["run_id"] for x in runs], "summary": summary.strip()}


def read_report(root, page: str | None = None, query: str | None = None, max_chars: int = 4000) -> dict:
    r = repo_root(root)
    reports = r / "reports"
    if page:
        if "/" in page or "\\" in page or ".." in page or not page.endswith(".html"):
            raise ToolError({"ok": False, "error_code": "PAGE_INVALID", "error": f"页面名非法：{page}"})
        p = reports / page
    else:
        cands = sorted(reports.glob("ai_report_*.html"), key=lambda x: x.stat().st_mtime)
        if not cands:
            raise ToolError({"ok": False, "error_code": "PAGE_NOT_FOUND", "error": "尚无 AI 报告（reports/ai_report_*.html）"})
        p = cands[-1]
    if not p.exists():
        raise ToolError({"ok": False, "error_code": "PAGE_NOT_FOUND", "error": f"报告不存在：{p.name}"})
    raw = p.read_text(encoding="utf-8", errors="replace")
    text = _strip_html(raw)
    if query:
        q = str(query).lower()
        lines = [ln.strip() for ln in text.splitlines() if q in ln.lower()]
        text = "\n".join(lines[:40]) if lines else f"（未检索到包含「{query}」的行）"
    truncated = len(text) > max_chars
    return {"ok": True, "page": p.name, "path": f"reports/{p.name}", "chars": len(text),
            "truncated": truncated, "text": text[:max_chars], "query": query}
