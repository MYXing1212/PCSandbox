# -*- coding: utf-8 -*-
"""文档生成引擎：HTML 模板、Graphviz UML 图、自绘顺序图 SVG。"""

from __future__ import annotations

import html
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DOCS = ROOT / "docs"
DIAG_DIR = DOCS / "assets" / "diagrams"
SHOT_DIR = DOCS / "assets" / "screenshots"
DOT_EXE = r"C:\Program Files\Graphviz\bin\dot"

FONT = "Microsoft YaHei"
C_TEXT = "#dbe4f0"
C_MUTED = "#a9bbd6"
C_BORDER = "#4a5a78"
C_FILL = "#182133"
C_HEAD = "#23304a"
C_ACCENT = "#7fb6ff"

# slug, 标题, 一句话职责, 标签
MODULES = [
    dict(
        slug="data-io",
        title="数据管理与文件导入导出",
        short="数据管理 / IO",
        summary="点云与深度图的导入、解析、场景实体管理、数据树同步、属性展示与结果导出。",
        tags=["FilePageController", "io/*", "SceneDocument", "DBTree", "PropertiesPanel"],
    ),
    dict(
        slug="viewport-render",
        title="三维视口与渲染引擎",
        short="视口与渲染",
        summary="基于 OpenGL 4.3 的自研点云渲染：八叉树 LOD、VBO/SSBO 分块上传、相机、着色、色标、深度图叠加与多视口布局。",
        tags=["RenderEngine", "OctreeLod", "PointBufferPool", "Camera", "ViewportLayoutWidget"],
    ),
    dict(
        slug="denoise",
        title="点云去噪",
        short="点云去噪",
        summary="pcdv_denoise.dll 的 5 个去噪 / 上采样算法与去噪页签控制器：输入准备、参数表单、前后对比、指标评估。",
        tags=["pcdv_denoise", "DenoisePageController", "DMR-Denoise", "SOR", "ROR"],
    ),
    dict(
        slug="register",
        title="点云配准",
        short="点云配准",
        summary="pcdv_register.dll 的 3 个配准算法与配准页签控制器：源/目标指定、变换叠加、4×4 矩阵导出与质量评估。",
        tags=["pcdv_register", "RegisterPageController", "GeoTransformer+ICP", "ICP"],
    ),
    dict(
        slug="defect",
        title="缺陷检测",
        short="缺陷检测",
        summary="pcdv_defect.dll 的 7 个分割 / 异常 / 实例 / 多模态 / 文本提示算法与缺陷页签：类别着色、高亮、计数与主动学习回流。",
        tags=["pcdv_defect", "DefectPageController", "PointNet++", "回流训练样本"],
    ),
    dict(
        slug="measure",
        title="点云测量",
        short="点云测量",
        summary="pcdv_measure.dll 的尺寸测量与基元分割算法，以及测量页签的 JSON 报告导出。",
        tags=["pcdv_measure", "MeasurePageController", "尺寸测量", "基元分割"],
    ),
    dict(
        slug="inference",
        title="推理后端与模型仓库",
        short="推理后端",
        summary="ONNX Runtime / LibTorch / TensorRT / Open3D-ML 四后端抽象、固定回退链、模型清单扫描与后端状态灯。",
        tags=["IInferenceBackend", "InferenceManager", "ModelRegistry", "BackendSelector"],
    ),
    dict(
        slug="algo-sdk",
        title="算法 SDK 与插件体系",
        short="算法 SDK",
        summary="7 个 C ABI 导出、POD 请求/输出契约、DLL 插件加载与注册表、公共校验 / 输出 / 指标工具和 selftest 握手。",
        tags=["PcdvAlgoApi", "ProviderRegistry", "algo_common", "C ABI"],
    ),
    dict(
        slug="app-shell",
        title="主界面工作台与智能交互",
        short="主界面工作台",
        summary="MainWindow 四区布局、Ribbon 五个页签、主题令牌、参数表单、指标面板、后台任务执行器、自然语言指令与快捷键。",
        tags=["MainWindow", "RibbonSetup", "AlgoJobRunner", "MetricsPanel", "CommandIntent"],
    ),
]

CSS = r"""
:root {
  --bg: #0d121c;
  --bg-soft: #111827;
  --panel: #161f2e;
  --panel-2: #1b2638;
  --border: #26344b;
  --text: #dbe4f0;
  --muted: #93a4bd;
  --accent: #4f9cf9;
  --accent-2: #2fb8a6;
  --warn: #e5a83b;
  --danger: #e5604f;
  --mono: "Cascadia Code", Consolas, "Courier New", monospace;
}
* { box-sizing: border-box; }
html { scroll-behavior: smooth; }
body {
  margin: 0;
  background: var(--bg);
  color: var(--text);
  font-family: "Microsoft YaHei", "Segoe UI", system-ui, sans-serif;
  font-size: 15px;
  line-height: 1.75;
}
a { color: var(--accent); text-decoration: none; }
a:hover { text-decoration: underline; }
code, pre, .mono { font-family: var(--mono); }
code {
  background: rgba(79,156,249,.12);
  color: #a8cdff;
  padding: 1px 6px;
  border-radius: 4px;
  font-size: .9em;
}
pre {
  background: #0b1220;
  border: 1px solid var(--border);
  border-radius: 8px;
  padding: 14px 16px;
  overflow-x: auto;
  line-height: 1.55;
  font-size: 13px;
  color: #c9d8ee;
}
pre code { background: none; padding: 0; color: inherit; }

/* ---------- 布局 ---------- */
.layout { display: flex; min-height: 100vh; }
.sidebar {
  width: 272px;
  flex: 0 0 272px;
  background: #0a0f18;
  border-right: 1px solid var(--border);
  padding: 22px 0 40px;
  position: sticky;
  top: 0;
  align-self: flex-start;
  height: 100vh;
  overflow-y: auto;
}
.brand {
  padding: 0 20px 16px;
  border-bottom: 1px solid var(--border);
  margin-bottom: 12px;
}
.brand .logo {
  display: flex; align-items: center; gap: 10px;
  font-weight: 700; font-size: 16px; color: #eaf1fb;
}
.brand .logo span.dot {
  width: 10px; height: 10px; border-radius: 50%;
  background: linear-gradient(135deg, #4f9cf9, #2fb8a6);
  box-shadow: 0 0 10px rgba(79,156,249,.7);
}
.brand small { display:block; color: var(--muted); font-size: 12px; margin-top: 4px; letter-spacing: .02em; }
.nav-group { margin: 14px 0 4px; padding: 0 20px; font-size: 11.5px; letter-spacing: .12em; color: #6f829e; text-transform: uppercase; }
.sidebar a {
  display: flex; justify-content: space-between; align-items: center; gap: 8px;
  padding: 7px 20px;
  color: #b6c5db; font-size: 13.5px; border-left: 3px solid transparent;
}
.sidebar a:hover { background: #121b2b; color: #fff; text-decoration: none; }
.sidebar a.active { background: #15254a; color: #fff; border-left-color: var(--accent); }
.sidebar a .sub { font-size: 11px; color: #6f829e; }
.sidebar .mod-links { display: flex; gap: 0; padding-left: 20px; margin-bottom: 6px; }
.sidebar .mod-links a { padding: 2px 8px; font-size: 11.5px; border: 1px solid var(--border); border-left: 1px solid var(--border); border-radius: 4px; margin-right: 6px; color: var(--muted); }
.sidebar .mod-links a.active { background: #15254a; color: #fff; border-color: var(--accent); }
.sidebar .mod-title { padding: 8px 20px 2px; font-size: 13px; color: #d6e2f5; }
.sidebar .mod-title .idx { color: #6f829e; font-family: var(--mono); font-size: 12px; }

.main { flex: 1; min-width: 0; padding: 36px 56px 80px; max-width: 1240px; }
.crumbs { color: var(--muted); font-size: 12.5px; margin-bottom: 14px; }
.crumbs a { color: var(--muted); }
.crumbs a:hover { color: var(--accent); }
.crumbs span.sep { margin: 0 8px; color: #44546f; }

.page-head { border-bottom: 1px solid var(--border); padding-bottom: 22px; margin-bottom: 12px; }
.eyebrow { display: inline-block; font-size: 12px; letter-spacing: .08em; color: var(--accent-2); border: 1px solid rgba(47,184,166,.4); background: rgba(47,184,166,.08); padding: 2px 10px; border-radius: 999px; margin-bottom: 12px; }
.eyebrow.design { color: #8fc1ff; border-color: rgba(79,156,249,.45); background: rgba(79,156,249,.1); }
.eyebrow.guide { color: #7fe0cf; }
.eyebrow.arch { color: #f0c674; border-color: rgba(240,198,116,.4); background: rgba(240,198,116,.08); }
.page-head h1 { margin: 0 0 8px; font-size: 30px; line-height: 1.3; letter-spacing: .01em; }
.page-head .lede { color: var(--muted); font-size: 14.5px; margin: 0; max-width: 900px; }
.tags { display: flex; flex-wrap: wrap; gap: 8px; margin-top: 14px; }
.tag { font-size: 11.5px; color: #a9bbd6; background: #172133; border: 1px solid var(--border); padding: 2px 9px; border-radius: 999px; font-family: var(--mono); }

h2 { font-size: 21px; margin: 42px 0 12px; padding-bottom: 8px; border-bottom: 1px solid #1f2b3e; color: #eaf1fb; scroll-margin-top: 20px; }
h2 .num { color: var(--accent); font-family: var(--mono); font-size: 16px; margin-right: 8px; }
h3 { font-size: 16.5px; margin: 26px 0 8px; color: #d7e5fa; }
h4 { font-size: 14.5px; margin: 18px 0 6px; color: #c2d4ee; }
p { margin: 8px 0; }
ul, ol { margin: 8px 0; padding-left: 24px; }
li { margin: 4px 0; }
strong { color: #f1f6ff; }
.dim { color: var(--muted); }

/* ---------- 表格 ---------- */
table { width: 100%; border-collapse: collapse; margin: 14px 0 18px; font-size: 13.5px; }
th, td { border: 1px solid var(--border); padding: 8px 12px; text-align: left; vertical-align: top; }
th { background: #1a2538; color: #dbe6f8; font-weight: 600; white-space: nowrap; }
tr:nth-child(even) td { background: rgba(255,255,255,.015); }
td code { white-space: nowrap; }

/* ---------- 提示块 ---------- */
.callout { border-left: 4px solid var(--accent); background: rgba(79,156,249,.07); border-radius: 0 8px 8px 0; padding: 12px 16px; margin: 16px 0; font-size: 14px; }
.callout .title { font-weight: 700; margin-bottom: 4px; color: #cfe2fd; }
.callout.warn { border-left-color: var(--warn); background: rgba(229,168,59,.07); }
.callout.warn .title { color: #f3d08a; }
.callout.danger { border-left-color: var(--danger); background: rgba(229,96,79,.08); }
.callout.danger .title { color: #f4a196; }
.callout.ok { border-left-color: var(--accent-2); background: rgba(47,184,166,.07); }
.callout.ok .title { color: #9be8da; }
.callout p:first-of-type { margin-top: 0; }
.callout p:last-child { margin-bottom: 0; }

/* ---------- 图与截图 ---------- */
figure { margin: 20px 0 26px; padding: 0; }
figcaption { color: var(--muted); font-size: 13px; margin-top: 8px; text-align: center; }
figcaption b { color: #c9d8ee; font-weight: 600; }
.diagram { background: #0f1624; border: 1px solid var(--border); border-radius: 10px; padding: 14px; text-align: center; overflow-x: auto; }
.diagram img { max-width: 100%; height: auto; display: block; margin: 0 auto; }
.diagram.wide { text-align: left; }
.diagram.wide img { max-width: none; width: auto; margin: 0; }
.shot { border: 1px solid var(--border); border-radius: 10px; padding: 8px; background: #0f1624; }
.shot img { display: block; width: 100%; height: auto; border-radius: 6px; cursor: zoom-in; }
.shot a { display: block; }
figure.diagram { display: block; }
.diagram-grid { display: grid; grid-template-columns: 1fr; gap: 4px; }

/* ---------- 卡片 ---------- */
.cards { display: grid; grid-template-columns: repeat(auto-fill, minmax(300px, 1fr)); gap: 16px; margin: 18px 0; }
.card { background: var(--panel); border: 1px solid var(--border); border-radius: 10px; padding: 16px 18px; transition: border-color .15s; }
.card:hover { border-color: #3f5e8f; }
.card h3 { margin: 0 0 6px; font-size: 15.5px; }
.card p { color: var(--muted); font-size: 13px; margin: 0 0 12px; }
.card .links { display: flex; gap: 14px; font-size: 13px; }
.card .num { font-family: var(--mono); font-size: 12px; color: var(--accent); margin-right: 6px; }
.kpi-row { display: grid; grid-template-columns: repeat(auto-fit, minmax(150px, 1fr)); gap: 12px; margin: 16px 0; }
.kpi { background: var(--panel); border: 1px solid var(--border); border-radius: 8px; padding: 12px 14px; }
.kpi .v { font-size: 22px; font-weight: 700; color: #eaf1fb; font-family: var(--mono); }
.kpi .k { font-size: 12px; color: var(--muted); margin-top: 2px; }

/* ---------- 图例 ---------- */
.legend { display: flex; flex-wrap: wrap; gap: 16px; font-size: 12.5px; color: var(--muted); margin: 10px 0 0; justify-content: center; }
.legend span::before { content: ""; display: inline-block; width: 26px; height: 0; vertical-align: middle; margin-right: 6px; border-top: 2px solid #8ea3c4; }
.legend .gen::before { border-top: 2px solid #8ea3c4; }
.legend .comp::before { border-top: 2px solid var(--accent); }
.legend .dep::before { border-top: 2px dashed #8ea3c4; }

.steps { counter-reset: step; list-style: none; padding-left: 0; }
.steps > li { counter-increment: step; position: relative; padding-left: 40px; margin: 12px 0; }
.steps > li::before {
  content: counter(step);
  position: absolute; left: 0; top: 2px;
  width: 26px; height: 26px; border-radius: 50%;
  background: #1b3158; border: 1px solid #3d6cb0; color: #cfe2fd;
  font-family: var(--mono); font-size: 12.5px; display: flex; align-items: center; justify-content: center;
}
.steps.tight > li { margin: 6px 0; }

footer.docfoot { margin-top: 60px; padding-top: 18px; border-top: 1px solid var(--border); color: #6f829e; font-size: 12.5px; display: flex; justify-content: space-between; gap: 16px; flex-wrap: wrap; }

@media (max-width: 980px) {
  .sidebar { display: none; }
  .main { padding: 24px 18px 60px; }
  .page-head h1 { font-size: 24px; }
}
@media print {
  .sidebar { display: none; }
  .main { padding: 0; max-width: none; }
  body { background: #fff; color: #111; }
}
"""


def esc(s: str) -> str:
    return html.escape(str(s), quote=False)


# ---------------------------------------------------------------------------
# Graphviz
# ---------------------------------------------------------------------------

def run_dot(name: str, src: str) -> str:
    DIAG_DIR.mkdir(parents=True, exist_ok=True)
    out = DIAG_DIR / f"{name}.svg"
    proc = subprocess.run(
        [DOT_EXE, "-Tsvg", "-o", str(out)],
        input=src.encode("utf-8"),
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    if proc.returncode != 0:
        bad = DIAG_DIR / f"{name}.invalid.dot"
        bad.write_text(src, encoding="utf-8")
        raise RuntimeError(f"dot failed for {name}: {proc.stderr.decode('utf-8', 'replace').strip()} (source: {bad})")
    return out.name


def _node_id(name: str) -> str:
    return re.sub(r"[^A-Za-z0-9_]", "_", name)


def class_diagram(name: str, title: str, classes: list, relations: list,
                  notes: list | None = None, rankdir: str = "TB") -> str:
    """classes: [{name, stereotype?, attrs[], methods[], abstract?}]"""
    lines = [
        "digraph G {",
        f'  graph [rankdir={rankdir}, bgcolor="transparent", fontname="{FONT}", fontsize="12", '
        'nodesep="0.45", ranksep="0.65", pad="0.25", splines="spline"];',
        f'  node [shape=plaintext, fontname="{FONT}", fontsize="12", fontcolor="{C_TEXT}"];',
        f'  edge [fontname="{FONT}", fontsize="11", fontcolor="{C_MUTED}", color="#8ea3c4", arrowsize="0.9"];',
    ]
    for c in classes:
        name_attr = c["name"]
        nid = _node_id(name_attr)
        cname = f"<I>{esc(name_attr)}</I>" if c.get("abstract") else f"<B>{esc(name_attr)}</B>"
        rows = [f'<TR><TD BGCOLOR="{C_HEAD}"><FONT POINT-SIZE="13" COLOR="#eaf1fb">{cname}</FONT></TD></TR>']
        if c.get("stereotype"):
            rows.append(f'<TR><TD><FONT COLOR="#8fb3e6" POINT-SIZE="11">«{esc(c["stereotype"])}»</FONT></TD></TR>')
        attrs = c.get("attrs") or []
        methods = c.get("methods") or []
        attr_html = "<BR ALIGN=\"LEFT\"/>".join(esc(a) for a in attrs) if attrs else "&#160;"
        meth_html = "<BR ALIGN=\"LEFT\"/>".join(esc(m) for m in methods) if methods else "&#160;"
        rows.append(f'<TR><TD ALIGN="LEFT" BALIGN="LEFT"><FONT COLOR="#c8d7ee">{attr_html}</FONT></TD></TR>')
        rows.append(f'<TR><TD ALIGN="LEFT" BALIGN="LEFT"><FONT COLOR="#b9cbe6">{meth_html}</FONT></TD></TR>')
        label = f'<<TABLE BORDER="0" CELLBORDER="1" CELLSPACING="0" CELLPADDING="7" COLOR="{C_BORDER}" BGCOLOR="{C_FILL}">' + "".join(rows) + "</TABLE>>"
        lines.append(f'  "{nid}" [label={label}];')
    for nt in notes or []:
        nid = "note_" + _node_id(nt["name"])
        lbl = esc(nt["text"]).replace("\n", '<BR ALIGN="LEFT"/>')
        lines.append(
            f'  "{nid}" [shape=note, style="filled", fillcolor="#1c2a22", color="#3d6b55", '
            f'fontcolor="#bfe3d4", fontsize="11", label=<<FONT POINT-SIZE="11">{lbl}</FONT>>];'
        )
        if nt.get("attach"):
            lines.append(f'  "{nid}" -> "{_node_id(nt["attach"])}" [style=dashed, arrowhead=none, color="#3d6b55"];')
    for r in relations:
        a, b = _node_id(r["a"]), _node_id(r["b"])
        kind = r.get("kind", "association")
        label = r.get("label", "")
        attrs = ['fontname="Microsoft YaHei"']
        if kind == "generalization":
            attrs += ["arrowhead=onormal", "arrowsize=1.1", "color=\"#8ea3c4\""]
            pair = (a, b)
        elif kind == "realization":
            attrs += ["arrowhead=onormal", "style=dashed", "arrowsize=1.1", "color=\"#8ea3c4\""]
            pair = (a, b)
        elif kind == "composition":
            attrs += ["dir=both", "arrowtail=diamond", "arrowhead=none", "color=\"#7fb6ff\""]
            pair = (a, b)
        elif kind == "aggregation":
            attrs += ["dir=both", "arrowtail=odiamond", "arrowhead=none", "color=\"#7fb6ff\""]
            pair = (a, b)
        elif kind == "dependency":
            attrs += ["style=dashed", "arrowhead=vee", "color=\"#8ea3c4\""]
            pair = (a, b)
        elif kind == "association":
            attrs += ["arrowhead=vee", "color=\"#8ea3c4\""]
            pair = (r.get("from", r["a"]), r.get("to", r["b"]))
            if r.get("to"):
                pair = (r["from"], r["to"])
        else:
            pair = (a, b)
        if label:
            attrs.append(f'label="{label}"')
        if r.get("m1") or r.get("m2"):
            attrs.append('labeldistance="1.6"')
        if r.get("m1"):
            attrs.append(f'taillabel="{r["m1"]}"')
        if r.get("m2"):
            attrs.append(f'headlabel="{r["m2"]}"')
        lines.append(f'  "{pair[0]}" -> "{pair[1]}" [{", ".join(attrs)}];')
    lines.append("}")
    return run_dot(name, "\n".join(lines))


def activity_diagram(name: str, title: str, nodes: list, edges: list, rankdir: str = "TB") -> str:
    """nodes: [{id, label, kind}] kind in start/end/action/decision/note/bar"""
    lines = [
        "digraph G {",
        f'  graph [rankdir={rankdir}, bgcolor="transparent", fontname="{FONT}", fontsize="12", '
        'nodesep="0.35", ranksep="0.42", pad="0.25"];',
        f'  node [fontname="{FONT}", fontsize="12", fontcolor="{C_TEXT}"];',
        f'  edge [fontname="{FONT}", fontsize="11", fontcolor="{C_MUTED}", color="#8ea3c4", arrowsize="0.8"];',
    ]
    for n in nodes:
        nid = n["id"]
        kind = n.get("kind", "action")
        label = n["label"]
        if kind == "start":
            lines.append(f'  "{nid}" [shape=circle, style=filled, fillcolor="#8fc1ff", color="#8fc1ff", width=0.26, label=""];')
        elif kind == "end":
            lines.append(f'  "{nid}" [shape=doublecircle, style=filled, fillcolor="#2b3b55", color="#8ea3c4", width=0.32, label=""];')
        elif kind == "decision":
            lines.append(
                f'  "{nid}" [shape=diamond, style="filled", fillcolor="#1f2f45", color="#5878a8", '
                f'label=<<FONT POINT-SIZE="11">{esc(label)}</FONT>>, margin="0.08,0.04"];'
            )
        elif kind == "note":
            lbl = esc(label).replace("\n", '<BR ALIGN="LEFT"/>')
            lines.append(
                f'  "{nid}" [shape=note, style="filled", fillcolor="#1c2a22", color="#3d6b55", '
                f'fontcolor="#bfe3d4", label=<{lbl}>];'
            )
        elif kind == "bar":
            lines.append(f'  "{nid}" [shape=box, style=filled, fillcolor="#3a4d6c", color="#3a4d6c", width=2.6, height=0.08, label=""];')
        else:
            lbl = esc(label).replace("\n", "<BR/>")
            lines.append(
                f'  "{nid}" [shape=box, style="rounded,filled", fillcolor="{C_FILL}", color="#4f6a94", '
                f'label=<<FONT POINT-SIZE="12">{lbl}</FONT>>, margin="0.16,0.08"];'
            )
    for e in edges:
        frm, to = e[0], e[1]
        label = e[2] if len(e) > 2 else ""
        style = e[3] if len(e) > 3 else ""
        attrs = []
        if label:
            attrs.append(f'label=" {label} "')
        if style == "dashed":
            attrs.append("style=dashed")
        if style == "bold":
            attrs.append('color="#7fb6ff", penwidth=1.4')
        lines.append(f'  "{frm}" -> "{to}" [{", ".join(attrs)}];')
    lines.append("}")
    return run_dot(name, "\n".join(lines))


def state_diagram(name: str, title: str, states: list, transitions: list) -> str:
    """states: [{id, label, kind?}] kind in state/start/end/choice; transitions: [from,to,label]"""
    lines = [
        "digraph G {",
        f'  graph [rankdir=LR, bgcolor="transparent", fontname="{FONT}", fontsize="12", nodesep="0.4", ranksep="0.55", pad="0.25"];',
        f'  node [shape=box, style="rounded,filled", fillcolor="{C_FILL}", color="#5878a8", fontcolor="#dbe4f0", fontname="{FONT}", fontsize="12"];',
        f'  edge [fontname="{FONT}", fontsize="11", fontcolor="{C_MUTED}", color="#8ea3c4", arrowsize="0.8"];',
    ]
    for s in states:
        nid, label, kind = s["id"], s["label"], s.get("kind", "state")
        if kind == "start":
            lines.append(f'  "{nid}" [shape=circle, style=filled, fillcolor="#8fc1ff", color="#8fc1ff", width=0.24, label=""];')
        elif kind == "end":
            lines.append(f'  "{nid}" [shape=doublecircle, style=filled, fillcolor="#2b3b55", color="#8ea3c4", width=0.3, label=""];')
        elif kind == "choice":
            lines.append(f'  "{nid}" [shape=diamond, style="filled", fillcolor="#1f2f45", color="#5878a8", label=<<FONT POINT-SIZE="11">{esc(label)}</FONT>>];')
        else:
            lbl = esc(label).replace("\n", "<BR/>")
            lines.append(f'  "{nid}" [label=<<FONT POINT-SIZE="12">{lbl}</FONT>>, margin="0.14,0.07"];')
    for t in transitions:
        frm, to = t[0], t[1]
        label = t[2] if len(t) > 2 else ""
        attrs = [f'label="{label}"'] if label else []
        lines.append(f'  "{frm}" -> "{to}" [{", ".join(attrs)}];')
    lines.append("}")
    return run_dot(name, "\n".join(lines))


def component_diagram(name: str, title: str, components: list, links: list, rankdir: str = "TB",
                      clusters: list | None = None) -> str:
    """components: [{id, label, stereotype?, kind?}] kind in component/box/database/actor/external
    clusters: [{title, nodes:[id], color?}]"""
    lines = [
        "digraph G {",
        f'  graph [rankdir={rankdir}, bgcolor="transparent", fontname="{FONT}", fontsize="12", '
        'nodesep="0.42", ranksep="0.55", pad="0.25"];',
        f'  node [fontname="{FONT}", fontsize="12", fontcolor="{C_TEXT}"];',
        f'  edge [fontname="{FONT}", fontsize="10.5", fontcolor="{C_MUTED}", color="#8ea3c4", arrowsize="0.8"];',
    ]
    node_decl = []
    for c in components:
        nid = c["id"]
        kind = c.get("kind", "component")
        label = c["label"]
        stereo = c.get("stereotype")
        if kind == "component":
            lbl = (f'«{stereo}»<BR/>' if stereo else "") + label
            node_decl.append(
                f'  "{nid}" [shape=component, style="filled", fillcolor="{C_FILL}", color="#5878a8", '
                f'label=<<FONT POINT-SIZE="11">{lbl}</FONT>>];'
            )
        elif kind == "database":
            node_decl.append(
                f'  "{nid}" [shape=cylinder, style="filled", fillcolor="#1d2a3d", color="#5878a8", '
                f'label=<<FONT POINT-SIZE="11">{esc(label)}</FONT>>];'
            )
        elif kind == "external":
            lbl = (f'«{stereo}»<BR/>' if stereo else "") + label
            node_decl.append(
                f'  "{nid}" [shape=box, style="rounded,dashed,filled", fillcolor="#131c2b", color="#5b6f8f", '
                f'label=<<FONT POINT-SIZE="11">{lbl}</FONT>>];'
            )
        elif kind == "actor":
            node_decl.append(
                f'  "{nid}" [shape=box, style="rounded,filled", fillcolor="#22314c", color="#7fb6ff", '
                f'label=<<FONT POINT-SIZE="11">«actor»<BR/>{esc(label)}</FONT>>];'
            )
        else:
            lbl = (f'«{stereo}»<BR/>' if stereo else "") + label
            node_decl.append(
                f'  "{nid}" [shape=box, style="rounded,filled", fillcolor="{C_FILL}", color="#5878a8", '
                f'label=<<FONT POINT-SIZE="11">{lbl}</FONT>>];'
            )
    if clusters:
        used = set()
        for i, cl in enumerate(clusters):
            used.update(cl["nodes"])
            color = cl.get("color", "#3a4d6c")
            lines.append(f'  subgraph cluster_{i} {{')
            lines.append(f'    label=<<FONT POINT-SIZE="11" COLOR="#8fb3e6">{esc(cl["title"])}</FONT>>;')
            lines.append(f'    style="rounded,filled"; fillcolor="{cl.get("fill", "#10192a")}"; color="{color}"; '
                         'fontname="Microsoft YaHei"; margin=10;')
            for nid in cl["nodes"]:
                decl = next((d for d in node_decl if d.strip().startswith(f'"{nid}"')), None)
                if decl:
                    lines.append("  " + decl.strip())
            lines.append("  }")
        for d in node_decl:
            nid = d.strip().split('"')[1]
            if nid not in used:
                lines.append(d)
    else:
        lines.extend(node_decl)
    for l in links:
        frm, to = l[0], l[1]
        label = l[2] if len(l) > 2 else ""
        style = l[3] if len(l) > 3 else ""
        attrs = []
        if label:
            attrs.append(f'label="{label}"')
        if style == "dashed":
            attrs.append("style=dashed")
        if style == "both":
            attrs.append("dir=both")
        if style == "none":
            attrs.append("arrowhead=none")
        lines.append(f'  "{frm}" -> "{to}" [{", ".join(attrs)}];')
    lines.append("}")
    return run_dot(name, "\n".join(lines))


# ---------------------------------------------------------------------------
# 顺序图（自绘 SVG）
# ---------------------------------------------------------------------------

def sequence_diagram(name: str, title: str, participants: list, steps: list) -> str:
    """
    participants: [{"id","label","kind"?}] kind: object / actor / boundary / database / component
    steps:
      ("msg", src, dst, label, "sync"|"async"|"reply"|"create")
      ("self", id, label)
      ("activate", id) / ("deactivate", id)
      ("frag_start", kind, guard)  kind: alt / opt / loop / par / critical
      ("frag_else", guard)
      ("frag_end",)
      ("note", id, text)
    """
    idx = {p["id"]: i for i, p in enumerate(participants)}
    n = len(participants)
    margin = 44
    col_w = 178
    W = max(900, margin * 2 + col_w * max(n - 1, 1) + 40)
    xs = {p["id"]: (margin + 44 + i * ((W - 2 * margin - 88) / max(n - 1, 1)) if n > 1 else W / 2)
          for i, p in enumerate(participants)}
    head_top = 16
    head_h = 50
    y = head_top + head_h + 34

    # 预计算行位置
    rows = []
    frag_stack = []
    frags = []
    active = {p["id"]: [] for p in participants}
    bar_w = 9

    def push_bar(pid, yy):
        active[pid].append([yy, None])

    def pop_bar(pid, yy):
        if active[pid]:
            bar = active[pid][-1]
            if bar[1] is None:
                bar[1] = yy

    for st in steps:
        kind = st[0]
        if kind == "activate":
            push_bar(st[1], y)
            rows.append(("bar", y))
        elif kind == "deactivate":
            pop_bar(st[1], y)
        elif kind == "frag_start":
            frag_stack.append([st[1], st[2], y, []])
            rows.append(("frag_start", y))
            y += 34
        elif kind == "frag_else":
            if frag_stack:
                frag_stack[-1][3].append(y)
            rows.append(("frag_else", y))
            y += 30
        elif kind == "frag_end":
            if frag_stack:
                f = frag_stack.pop()
                frags.append((f[0], f[1], f[2], y + 6, f[3]))
            rows.append(("frag_end", y))
            y += 12
        elif kind == "msg":
            _, src, dst, label, style = st
            if src != dst:
                if style in ("sync", "create"):
                    push_bar(dst, y + 6)
                elif style == "reply":
                    pop_bar(src, y + 6)
            rows.append((kind, y, st))
            y += 40 if src != dst else 56
        elif kind == "self":
            push_bar(st[1], y + 4)
            rows.append((kind, y, st))
            y += 58
            pop_bar(st[1], y - 22)
        elif kind == "note":
            rows.append((kind, y, st))
            y += 46
        else:
            rows.append((kind, y, st))
            y += 40
    bottom = y + 22
    for pid in active:
        pop_bar(pid, bottom)
    for f in frags:
        pass

    H = bottom + 30
    parts = []
    parts.append(
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{int(W)}" height="{int(H)}" viewBox="0 0 {int(W)} {int(H)}" '
        f'role="img" aria-label="{html.escape(title)}">'
    )
    parts.append(f'''<defs>
  <marker id="arr-sync" viewBox="0 0 12 12" refX="11" refY="6" markerWidth="11" markerHeight="11" orient="auto-start-reverse">
    <path d="M1,1 L11,6 L1,11 z" fill="#8fc1ff"/>
  </marker>
  <marker id="arr-open" viewBox="0 0 12 12" refX="11" refY="6" markerWidth="12" markerHeight="12" orient="auto-start-reverse">
    <path d="M1,1 L11,6 L1,11" fill="none" stroke="#9fb2cf" stroke-width="1.6"/>
  </marker>
  <marker id="arr-reply" viewBox="0 0 12 12" refX="11" refY="6" markerWidth="12" markerHeight="12" orient="auto-start-reverse">
    <path d="M1,1 L11,6 L1,11" fill="none" stroke="#a9bbd6" stroke-width="1.6"/>
  </marker>
</defs>''')
    parts.append(f'<rect x="0" y="0" width="{int(W)}" height="{int(H)}" fill="transparent"/>')
    style_txt = f'font-family="{FONT}, Segoe UI, sans-serif"'

    # 片段框（先画，衬底）
    for (fk, guard, fy0, fy1, elses) in frags:
        x0, x1 = margin - 8, W - margin + 8
        parts.append(
            f'<rect x="{x0:.1f}" y="{fy0:.1f}" width="{x1-x0:.1f}" height="{fy1-fy0:.1f}" '
            f'fill="rgba(79,156,249,0.035)" stroke="#4f6a94" stroke-width="1"/>'
        )
        tw = 52
        parts.append(
            f'<path d="M{x0:.1f},{fy0:.1f} h{tw} v10 l-8,9 h-{tw-8} z" fill="#22314c" stroke="#4f6a94" stroke-width="1"/>'
        )
        parts.append(
            f'<text x="{x0+8:.1f}" y="{fy0+14:.1f}" fill="#a8cdff" font-size="11" font-weight="700" {style_txt}>{html.escape(fk)}</text>'
        )
        if guard:
            parts.append(
                f'<text x="{x0+tw+8:.1f}" y="{fy0+15:.1f}" fill="#b9cbe6" font-size="11.5" {style_txt}>{html.escape(guard)}</text>'
            )
        for ey in elses:
            parts.append(
                f'<line x1="{x0:.1f}" y1="{ey:.1f}" x2="{x1:.1f}" y2="{ey:.1f}" stroke="#4f6a94" stroke-width="1" stroke-dasharray="5 4"/>'
            )
            parts.append(
                f'<text x="{x0+8:.1f}" y="{ey+14:.1f}" fill="#a8cdff" font-size="11" font-style="italic" {style_txt}>[else]</text>'
            )

    # 参与者头与生命线
    for p in participants:
        pid = p["id"]
        x = xs[pid]
        kind = p.get("kind", "object")
        label = p["label"]
        if kind == "actor":
            # 小人
            cy = head_top + 10
            parts.append(f'<circle cx="{x:.1f}" cy="{cy+4:.1f}" r="7" fill="none" stroke="#8fc1ff" stroke-width="1.6"/>')
            parts.append(f'<line x1="{x:.1f}" y1="{cy+11:.1f}" x2="{x:.1f}" y2="{cy+24:.1f}" stroke="#8fc1ff" stroke-width="1.6"/>')
            parts.append(f'<line x1="{x-9:.1f}" y1="{cy+16:.1f}" x2="{x+9:.1f}" y2="{cy+16:.1f}" stroke="#8fc1ff" stroke-width="1.6"/>')
            parts.append(f'<line x1="{x:.1f}" y1="{cy+24:.1f}" x2="{x-8:.1f}" y2="{cy+35:.1f}" stroke="#8fc1ff" stroke-width="1.6"/>')
            parts.append(f'<line x1="{x:.1f}" y1="{cy+24:.1f}" x2="{x+8:.1f}" y2="{cy+35:.1f}" stroke="#8fc1ff" stroke-width="1.6"/>')
            parts.append(
                f'<text x="{x:.1f}" y="{cy+50:.1f}" text-anchor="middle" fill="#eaf1fb" font-size="12.5" font-weight="600" {style_txt}>{html.escape(label)}</text>'
            )
        else:
            bw = min(col_w - 14, 172)
            bx = x - bw / 2
            stereotype = {"boundary": "boundary", "database": "database", "component": "component"}.get(kind)
            parts.append(
                f'<rect x="{bx:.1f}" y="{head_top}" width="{bw:.1f}" height="{head_h}" rx="6" '
                f'fill="#1b2940" stroke="#5878a8" stroke-width="1.2"/>'
            )
            if stereotype:
                parts.append(
                    f'<text x="{x:.1f}" y="{head_top+15}" text-anchor="middle" fill="#8fb3e6" font-size="10.5" {style_txt}>«{stereotype}»</text>'
                )
            shown = label
            # 对象名加下划线
            ty = head_top + (32 if stereotype else 30)
            weight = "700" if kind == "object" and ":" in label else "600"
            parts.append(
                f'<text x="{x:.1f}" y="{ty}" text-anchor="middle" fill="#eaf1fb" font-size="12.5" font-weight="{weight}" {style_txt}>{html.escape(shown)}</text>'
            )
            if kind == "object" or ":" in label:
                tw = max(24, len(re.sub(r"[^\x00-\x7f]", "中", shown)) * 7.0)
                parts.append(
                    f'<line x1="{x-tw/2:.1f}" y1="{ty+3}" x2="{x+tw/2:.1f}" y2="{ty+3}" stroke="#eaf1fb" stroke-width="1"/>'
                )
        parts.append(
            f'<line x1="{x:.1f}" y1="{head_top+head_h+6}" x2="{x:.1f}" y2="{bottom}" stroke="#52688c" stroke-width="1.2" stroke-dasharray="6 5"/>'
        )

    # 激活条
    for pid, bars in active.items():
        x = xs[pid]
        for (b0, b1) in bars:
            if b1 is None:
                b1 = bottom
            parts.append(
                f'<rect x="{x-bar_w/2:.1f}" y="{b0:.1f}" width="{bar_w}" height="{max(12, b1-b0):.1f}" fill="#2c4a78" stroke="#8fc1ff" stroke-width="1"/>'
            )

    # 消息
    for row in rows:
        kind = row[0]
        if kind in ("bar", "frag_start", "frag_else", "frag_end"):
            continue
        yy = row[1]
        st = row[2]
        if kind == "msg":
            _, src, dst, label, style = st
            x1, x2 = xs[src], xs[dst]
            y_line = yy + 22
            if src == dst:
                # 自消息
                x = x1 + bar_w / 2
                parts.append(
                    f'<path d="M{x:.1f},{y_line:.1f} h38 v20 h-36" fill="none" stroke="#8fc1ff" stroke-width="1.4" marker-end="url(#arr-sync)"/>'
                )
                parts.append(
                    f'<text x="{x+46:.1f}" y="{y_line+10:.1f}" fill="#dbe4f0" font-size="12" {style_txt}>{html.escape(label)}</text>'
                )
                continue
            direction = 1 if x2 > x1 else -1
            start_x = x1 + direction * (bar_w / 2 + 1)
            end_x = x2 - direction * (bar_w / 2 + 1)
            if style == "reply":
                stroke, dash, marker = "#a9bbd6", ' stroke-dasharray="6 4"', "arr-reply"
            elif style == "async":
                stroke, dash, marker = "#8ea3c4", "", "arr-open"
            else:
                stroke, dash, marker = "#8fc1ff", "", "arr-sync"
            parts.append(
                f'<line x1="{start_x:.1f}" y1="{y_line:.1f}" x2="{end_x:.1f}" y2="{y_line:.1f}" stroke="{stroke}" stroke-width="1.5"{dash} marker-end="url(#{marker})"/>'
            )
            mx = (start_x + end_x) / 2
            parts.append(
                f'<text x="{mx:.1f}" y="{y_line-7:.1f}" text-anchor="middle" fill="#dbe4f0" font-size="12" {style_txt}>{html.escape(label)}</text>'
            )
        elif kind == "self":
            _, pid, label = st
            x = xs[pid] + bar_w / 2
            y_line = yy + 22
            parts.append(
                f'<path d="M{x:.1f},{y_line:.1f} h36 v18 h-34" fill="none" stroke="#7fb6ff" stroke-width="1.4" marker-end="url(#arr-sync)"/>'
            )
            parts.append(
                f'<text x="{x+44:.1f}" y="{y_line+10:.1f}" fill="#dbe4f0" font-size="12" {style_txt}>{html.escape(label)}</text>'
            )
        elif kind == "note":
            _, pid, text = st
            x = xs[pid] + 14
            tw = max(120, len(text) * 11)
            parts.append(
                f'<rect x="{x:.1f}" y="{yy+2:.1f}" width="{tw:.1f}" height="30" rx="4" fill="#1c2a22" stroke="#3d6b55"/>'
            )
            parts.append(
                f'<text x="{x+10:.1f}" y="{yy+21:.1f}" fill="#bfe3d4" font-size="11.5" {style_txt}>{html.escape(text)}</text>'
            )
    parts.append("</svg>")
    DIAG_DIR.mkdir(parents=True, exist_ok=True)
    out = DIAG_DIR / f"{name}.svg"
    out.write_text("".join(parts), encoding="utf-8")
    return out.name


# ---------------------------------------------------------------------------
# HTML 片段助手
# ---------------------------------------------------------------------------

def h2(num, title: str, anchor: str = "") -> str:
    aid = anchor or f"s{num}"
    return f'<h2 id="{aid}"><span class="num">{num}</span>{esc(title)}</h2>'


def h3(title: str) -> str:
    return f"<h3>{esc(title)}</h3>"


def p(text: str) -> str:
    return f"<p>{text}</p>"


def ul(items: list) -> str:
    return "<ul>" + "".join(f"<li>{i}</li>" for i in items) + "</ul>"


def ol(items: list, cls: str = "") -> str:
    c = f' class="{cls}"' if cls else ""
    return f"<ol{c}>" + "".join(f"<li>{i}</li>" for i in items) + "</ol>"


def table(headers: list, rows: list) -> str:
    head = "".join(f"<th>{h}</th>" for h in headers)
    body = ""
    for r in rows:
        body += "<tr>" + "".join(f"<td>{c}</td>" for c in r) + "</tr>"
    return f"<table><thead><tr>{head}</tr></thead><tbody>{body}</tbody></table>"


def callout(title: str, body_html: str, kind: str = "") -> str:
    cls = f"callout {kind}".strip()
    return f'<div class="{cls}"><div class="title">{title}</div>{body_html}</div>'


def code(text: str) -> str:
    return f"<pre><code>{esc(text)}</code></pre>"


def fig_diagram(prefix: str, fname: str, num: str, caption: str, legend: str = "") -> str:
    leg = f'<div class="legend">{legend}</div>' if legend else ""
    wide = ""
    svg = DIAG_DIR / fname
    if svg.exists():
        m = re.search(r'<svg[^>]*\bwidth="([\d.]+)', svg.read_text(encoding="utf-8")[:400])
        if m and float(m.group(1)) > 1220:
            wide = " wide"
    hint = "（图较宽，可横向滚动查看，点击图片在新标签页查看原始尺寸）" if wide else "（点击图片在新标签页查看原始尺寸）"
    src = f"{prefix}assets/diagrams/{fname}"
    return (
        f'<figure><div class="diagram{wide}"><a href="{src}" target="_blank">'
        f'<img src="{src}" alt="{esc(caption)}"></a></div>'
        f'<figcaption><b>图 {num}</b>　{esc(caption)}{hint}</figcaption>{leg}</figure>'
    )


def fig_shot(prefix: str, filename: str, num: str, caption: str) -> str:
    return (
        f'<figure><div class="shot"><a href="{prefix}assets/screenshots/{filename}" target="_blank">'
        f'<img src="{prefix}assets/screenshots/{filename}" alt="{esc(caption)}" loading="lazy"></a></div>'
        f'<figcaption><b>图 {num}</b>　{esc(caption)}（点击图片查看原始分辨率）</figcaption></figure>'
    )


UML_LEGEND_CLASS = (
    '<span>关联</span><span class="gen">泛化 / 实现（空心三角）</span>'
    '<span class="comp">组合（实心菱形）/ 聚合（空心菱形）</span><span class="dep">依赖（虚线箭头）</span>'
)


def shell(page: dict, body: str, prefix: str, css_href: str, base: str) -> str:
    """page: {title, kind ('design'|'guide'|'arch'|'index'), module_slug?, lede, eyebrow, tags?}"""
    slug = page.get("module_slug")
    kind = page["kind"]
    nav = []
    nav.append(
        f'<div class="nav-group">总览</div>'
        f'<a href="{base}index.html" class="{"active" if kind == "index" else ""}">文档中心</a>'
        f'<a href="{base}architecture.html" class="{"active" if kind == "arch" else ""}">整体软件架构设计</a>'
        f'<div class="nav-group">功能模块（设计 / 使用）</div>'
    )
    for i, m in enumerate(MODULES, 1):
        d_act = "active" if (kind == "design" and slug == m["slug"]) else ""
        g_act = "active" if (kind == "guide" and slug == m["slug"]) else ""
        nav.append(f'<div class="mod-title"><span class="idx">{i:02d}</span>　{esc(m["short"])}</div>')
        nav.append(
            f'<div class="mod-links">'
            f'<a class="{d_act}" href="{base}modules/{m["slug"]}/design.html">设计文档</a>'
            f'<a class="{g_act}" href="{base}modules/{m["slug"]}/guide.html">使用文档</a>'
            f'</div>'
        )
    tags = ""
    if page.get("tags"):
        tags = '<div class="tags">' + "".join(f'<span class="tag">{esc(t)}</span>' for t in page["tags"]) + "</div>"
    eyebrow = page.get("eyebrow", "")
    eyebrow_cls = eyebrow
    eyebrow_show = {"design": "设计文档 · DESIGN", "guide": "使用与交互 · GUIDE", "arch": "架构总览 · ARCHITECTURE", "index": "文档中心 · INDEX"}.get(eyebrow, eyebrow)
    return f"""<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{esc(page["title"])} · 鉴云 CloudSentry</title>
<link rel="stylesheet" href="{css_href}">
</head>
<body>
<div class="layout">
  <aside class="sidebar">
    <div class="brand">
      <div class="logo"><span class="dot"></span>鉴云 CloudSentry</div>
      <small>PCDV 点云算法验证平台 · 开发文档</small>
    </div>
    {''.join(nav)}
  </aside>
  <main class="main">
    {page.get("crumbs", "")}
    <header class="page-head">
      <span class="eyebrow {eyebrow_cls}">{eyebrow_show}</span>
      <h1>{esc(page["title"])}</h1>
      <p class="lede">{page.get("lede", "")}</p>
      {tags}
    </header>
    {body}
    <footer class="docfoot">
      <span>鉴云 CloudSentry（PCDV）文档 · 随功能迭代同步维护，不保留历史修改记录。</span>
      <span>生成自仓库源码与真实运行截图</span>
    </footer>
  </main>
</div>
</body>
</html>
"""


def crumbs(prefix: str, *items) -> str:
    """items: (label, href) tuples; href None = 当前页"""
    out = []
    for label, href in items:
        if href:
            out.append(f'<a href="{prefix}{href}">{esc(label)}</a>')
        else:
            out.append(f"<span>{esc(label)}</span>")
    return '<nav class="crumbs">' + '<span class="sep">/</span>'.join(out) + "</nav>"


def write_page(rel_path: str, html_text: str) -> Path:
    out = DOCS / rel_path
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(html_text, encoding="utf-8")
    return out


def module_page(slug: str, kind: str, lede: str, tags: list, body: str) -> str:
    mod = next(m for m in MODULES if m["slug"] == slug)
    if kind == "design":
        title = f"{mod['title']} · 设计文档"
        eyebrow = "design"
        last = "设计文档"
    else:
        title = f"{mod['title']} · 使用与交互指南"
        eyebrow = "guide"
        last = "使用与交互指南"
    page = dict(
        title=title, kind=kind, module_slug=slug, eyebrow=eyebrow, lede=lede, tags=tags,
        crumbs=crumbs("", ("文档中心", "../../index.html"), (mod["title"], None), (last, None)),
    )
    return shell(page, body, prefix="../../", css_href="../../assets/doc.css", base="../../")


def write_css() -> Path:
    out = DOCS / "assets" / "doc.css"
    out.write_text(CSS.strip() + "\n", encoding="utf-8")
    return out
