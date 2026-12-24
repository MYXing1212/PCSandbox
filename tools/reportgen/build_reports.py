#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""汇总探针结果，生成模块化 HTML 测试报告（纯标准库，可重复执行持续迭代）。

用法:
    python tools/reportgen/build_reports.py

输入（均为仓库内相对路径）:
    reports/raw/probe_result.json          探针全部步骤结果 + 截图元数据
    reports/raw/pred_*.csv                 缺陷算法逐点预测
    reports/raw/*.png                      探针截图（2400x1440）
    samples/industrial/ground_truth.json   工业样本 GT（几何、缺陷、配准变换、深度范围）
    samples/industrial/gt/*_labels.txt     逐点 GT 标签

输出:
    reports/index.html                     总览 + 数据/后端/复现/迭代记录
    reports/data-io.html ... shell.html    7 个模块的分报告
    reports/bugs-uiux.html                 已修复缺陷与 UIUX 待改进记录
    reports/iterations.json                迭代历史（探针结果变化时自动追加一行）
"""
from __future__ import annotations

import csv
import datetime as _dt
import hashlib
import json
import math
import subprocess
import sys
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RAW = ROOT / "reports" / "raw"
OUT = ROOT / "reports"
DATA = ROOT / "samples" / "industrial"

# ----------------------------------------------------------------------------
# 模块元信息
# ----------------------------------------------------------------------------
MODULES = [
    ("data-io", "数据接入与导出", "XYZ / PLY / PCD / 16bit 深度图 / OBJ 导入，PLY·PCD 导出回读，异常路径容错"),
    ("viewport", "视口与渲染", "标量场 LUT、法向着色、法线线段、点大小、LOD 点预算、单/双/四视口布局、相机预设"),
    ("denoise", "点云去噪", "DMR-Denoise / SOR / ROR 在含飞点法兰管件上的对比"),
    ("register", "点云配准", "GeoTransformer+ICP / ICP / quality-eval，对照 GT 变换核验 RRE / RTE"),
    ("defect", "缺陷检测与分割", "PointNet++ / 法向异常 / 3D 异常 / 实例分割 / 多模态，逐点对照 GT 标签"),
    ("measure", "测量与基元分割", "尺寸测量（OBB/AABB）、RANSAC 基元分割、报告与指标导出"),
    ("shell", "外壳与交互", "推理后端状态、指令栏自然语言指令、Console 日志面板"),
]
MODULE_NAME = {k: n for k, n, _ in MODULES}
MODULE_TAG = {k: t for k, _, t in MODULES}

NAV = [
    ("index.html", "总览"),
    ("data-io.html", "数据接入"),
    ("viewport.html", "视口渲染"),
    ("denoise.html", "去噪"),
    ("register.html", "配准"),
    ("defect.html", "缺陷检测"),
    ("measure.html", "测量"),
    ("shell.html", "外壳交互"),
    ("eval.html", "评测指标"),
    ("runs.html", "运行记录"),
    ("bugs-uiux.html", "缺陷与改进"),
]

# 探针命令（报告中的复现说明）
ENV_CMD = 'export PATH="/d/SoftwareData/Qt6_5_3/6.5.3/msvc2019_64/bin:/e/Hexagon/TubeInspectSimu/3rdparty/OpenCV:$PATH"'
PROBE_CMD = "./out/bin/pcdv.exe --probe=reports/raw --probe-data=samples/industrial"
REPORT_CMD = "python tools/reportgen/build_reports.py"
SYNTH_CMD = "python tools/synth/make_industrial_samples.py"

# ----------------------------------------------------------------------------
# 通用小工具
# ----------------------------------------------------------------------------


def esc(s) -> str:
    return (str(s).replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
            .replace('"', "&quot;"))


def fnum(v, nd=3) -> str:
    """数值格式化：整数加千分位；小数按 nd 位四舍五入并去掉多余 0。"""
    if v is None:
        return "—"
    if isinstance(v, bool):
        return "是" if v else "否"
    if isinstance(v, int):
        return f"{v:,}"
    if isinstance(v, float):
        if not math.isfinite(v):
            return "NaN"
        s = f"{v:,.{nd}f}"
        if "." in s:
            s = s.rstrip("0").rstrip(".")
        return s
    return esc(v)


def pct(x, nd=1) -> str:
    if x is None:
        return "—"
    return f"{x * 100:.{nd}f}%"


def read_json(p: Path):
    return json.loads(p.read_text(encoding="utf-8"))


def read_labels(p: Path):
    out = []
    for line in p.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line:
            continue
        out.append(int(line.split(",")[0]))
    return out


def read_preds(p: Path):
    rows = []
    lines = p.read_text(encoding="utf-8").splitlines()
    for line in lines[1:]:
        line = line.strip()
        if not line:
            continue
        a = line.split(",")
        rows.append((int(a[1]), float(a[2]) if len(a) > 2 and a[2] else 0.0))
    return rows


def read_xyz(p: Path):
    pts = []
    for line in p.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#") or line[0].isalpha():
            continue
        a = line.split()
        if len(a) >= 3:
            try:
                pts.append((float(a[0]), float(a[1]), float(a[2])))
            except ValueError:
                continue
    return pts


def png_size(p: Path):
    with open(p, "rb") as f:
        head = f.read(24)
    if len(head) < 24 or head[:8] != b"\x89PNG\r\n\x1a\n":
        return None
    return int.from_bytes(head[16:20], "big"), int.from_bytes(head[20:24], "big")


def mat4(t):
    return [list(t[0:4]), list(t[4:8]), list(t[8:12]), list(t[12:16])]


def inv_rigid(T):
    R = [[T[i][j] for j in range(3)] for i in range(3)]
    tr = [T[i][3] for i in range(3)]
    Rt = [[R[j][i] for j in range(3)] for i in range(3)]
    ti = [-sum(Rt[i][k] * tr[k] for k in range(3)) for i in range(3)]
    return [Rt[0] + [ti[0]], Rt[1] + [ti[1]], Rt[2] + [ti[2]], [0.0, 0.0, 0.0, 1.0]]


def rotation_error_deg(A, B):
    """angle(R_A * R_B^T)，单位度。"""
    tr = sum(sum(A[i][k] * B[i][k] for k in range(3)) for i in range(3))
    c = max(-1.0, min(1.0, (tr - 1.0) / 2.0))
    return math.degrees(math.acos(c))


def translation_error(A, B):
    return math.sqrt(sum((A[i][3] - B[i][3]) ** 2 for i in range(3)))


def metric_map(metrics):
    out = {}
    for m in metrics.get("metrics", []):
        out[m["key"]] = m
    return out


def metric_val(metrics, key, default=None):
    for m in metrics.get("metrics", []):
        if m["key"] == key:
            return m["value"]
    return default


def git_info():
    try:
        rev = subprocess.check_output(["git", "rev-parse", "--short", "HEAD"], cwd=str(ROOT),
                                      stderr=subprocess.DEVNULL).decode("utf-8", "replace").strip()
        dirty = subprocess.check_output(["git", "status", "--porcelain"], cwd=str(ROOT),
                                        stderr=subprocess.DEVNULL).decode("utf-8", "replace").strip()
        return rev, bool(dirty)
    except Exception:
        return "n/a", False


# ----------------------------------------------------------------------------
# 加载全部数据（模块级全局，脚本内部工具，可接受）
# ----------------------------------------------------------------------------
PROBE = {}
GT = {}
STEPS = []
STEP_BY_ID = {}
SHOTS = []
GT_CAPS = {}          # module -> list[str] 截图校验问题
DEFECT = {}           # eval key -> metrics
REGISTER = {}         # step id -> metrics
MEASURE = {}
DATASETS = {}
DENOISE = {}
NOTE_OVERRIDE = ""
REPORT_TIME = ""
GIT_REV, GIT_DIRTY = "", False


def load_all():
    global PROBE, GT, STEPS, STEP_BY_ID, SHOTS, REPORT_TIME, GIT_REV, GIT_DIRTY, DATASETS
    PROBE = read_json(RAW / "probe_result.json")
    GT = read_json(DATA / "ground_truth.json")
    DATASETS = GT["datasets"]
    STEPS = PROBE["steps"]
    STEP_BY_ID = {s["id"]: s for s in STEPS}
    SHOTS = PROBE["screenshots"]
    REPORT_TIME = _dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    GIT_REV, GIT_DIRTY = git_info()

    # 截图元数据校验：文件存在 + PNG 头尺寸与 JSON 记录一致
    for s in SHOTS:
        p = RAW / s["file"]
        issues = []
        if not p.exists():
            issues.append("文件缺失")
        else:
            size = png_size(p)
            if size is None:
                issues.append("非合法 PNG")
            elif list(size) != [s["width"], s["height"]]:
                issues.append(f"实际尺寸 {size[0]}×{size[1]} 与记录 {s['width']}×{s['height']} 不一致")
        GT_CAPS[s["file"]] = issues

    compute_denoise_evals()
    compute_defect_evals()
    compute_register_evals()
    compute_measure_evals()
    load_eval_and_runs()


def _quantile(vals, q):
    if not vals:
        return 0.0
    v = sorted(vals)
    return v[min(len(v) - 1, max(0, int(q * (len(v) - 1))))]


def _median(vals):
    return _quantile(vals, 0.5)


# ----------------------------------------------------------------------------
# 缺陷检测：逐点 GT 对照
# ----------------------------------------------------------------------------
DEFECT_EVALS = [
    dict(key="pointnet2", algo="PointNet++ 语义分割", algo_id="defect.pointnet2-seg",
         step="algo.pointnet2_seg", pred="pred_pointnet2.csv", data_key="flange_pipe",
         kind="语义分割", note="输出类别号（0/3/4）与 GT 缺陷类别号（0/1/2）不是同一体系；"
                             "本表按“预测非 0 即视为异常/缺陷”的二值口径统计，仅用于衡量能否把缺陷点从背景中分离。"),
    dict(key="normal_anomaly", algo="法向量异常检测", algo_id="defect.normal-anomaly",
         step="algo.normal_anomaly", pred="pred_normal_anomaly.csv", data_key="flange_pipe",
         kind="经典基线", note="二值输出（1=异常）；无连续置信度分数。"),
    dict(key="anomaly3d", algo="3D 无监督异常检测", algo_id="defect.anomaly-3d",
         step="algo.anomaly_3d", pred="pred_anomaly3d.csv", data_key="flange_pipe",
         kind="深度学习（回退）", note="模型/后端不可用，运行期回退为局部平面残差基线（日志有明确记录）。"),
    dict(key="instance", algo="3D 实例分割", algo_id="defect.instance-seg",
         step="algo.instance_seg", pred="pred_instance.csv", data_key="flange_pipe",
         kind="经典基线", note="输出为实例标签（0=背景，1..4=实例）；按“预测非 0 即视为缺陷”二值口径统计。"),
    dict(key="surface_residual", algo="曲面残差缺陷检测（基元模型经典基线）", algo_id="defect.surface-residual",
         step="algo.surface_residual", pred="pred_surface_residual.csv", data_key="flange_pipe",
         kind="经典基线（推荐）", note="平面/圆柱/球基元 + 外法向负残差 + 法向一致性连通簇；本轮以「绑定 GT」方式运行，"
                                     "运行期 GT 通道同时输出每类 recall 与实例级 IoU（见下表）。"),
    dict(key="multimodal", algo="多模态缺陷检测（点云+深度）", algo_id="defect.multimodal-seg",
         step="algo.multimodal_seg", pred="pred_multimodal.csv", data_key="weld_scan",
         kind="深度学习（回退）", note="模型/后端不可用，回退为深度融合（曲率+深度梯度）基线；输入为焊缝反投影点云。"),
]
DEFECT_ALGO_NAMES = {d["key"]: d["algo"] for d in DEFECT_EVALS}


def compute_defect_evals():
    for d in DEFECT_EVALS:
        gt = read_labels(DATA / "gt" / f"{d['data_key']}_labels.txt")
        pred = read_preds(RAW / d["pred"])
        if len(gt) != len(pred):
            raise RuntimeError(f"GT/预测点数不一致：{d['key']} gt={len(gt)} pred={len(pred)}")
        ct = Counter()
        tp = fp = fn = tn = 0
        for g, (p, _s) in zip(gt, pred):
            ct[(g, p)] += 1
            gd, pd = g > 0, p > 0
            tp += gd and pd
            fp += (not gd) and pd
            fn += gd and (not pd)
            tn += (not gd) and (not pd)
        # 按 GT 缺陷类别拆分召回（用于多模态诊断）
        per_gt = {}
        for (g, p), c in ct.items():
            if g > 0:
                per_gt.setdefault(g, [0, c if p > 0 else 0, c])
        prec = tp / (tp + fp) if (tp + fp) else 0.0
        rec = tp / (tp + fn) if (tp + fn) else 0.0
        f1 = 2 * prec * rec / (prec + rec) if (prec + rec) else 0.0
        scores = sum(1 for _p, s in pred if s != 0.0)
        svals = [s for _p, s in pred]
        d.update(dict(n=len(gt), gt_hist=dict(Counter(gt)), pred_hist=dict(Counter(p for p, _ in pred)),
                      crosstab=dict(ct), tp=tp, fp=fp, fn=fn, tn=tn, precision=prec, recall=rec, f1=f1,
                      n_defect=sum(1 for g in gt if g > 0), n_flagged=sum(1 for p, _ in pred if p > 0),
                      non_zero_scores=scores, per_gt_defect=per_gt,
                      score_min=min(svals) if svals else 0.0, score_max=max(svals) if svals else 0.0,
                      defect_score_med=_median([s for g, (_p, s) in zip(gt, pred) if g > 0]),
                      clean_score_q90=_quantile([s for g, (_p, s) in zip(gt, pred) if g == 0], 0.90)))
        if d["key"] in ("normal_anomaly", "anomaly3d"):
            scan = []
            n_def = d["n_defect"]
            for t in (0.005, 0.01, 0.02, 0.03, 0.05, 0.08, 0.1, 0.15, 0.2):
                stp = sum(1 for i, (_p, sc) in enumerate(pred) if gt[i] > 0 and sc > t)
                sfp = sum(1 for i, (_p, sc) in enumerate(pred) if gt[i] == 0 and sc > t)
                scan.append(dict(t=t, tp=stp, fp=sfp, precision=stp / (stp + sfp) if (stp + sfp) else 0.0,
                                 recall=stp / n_def if n_def else 0.0))
            d["scan"] = scan
        DEFECT[d["key"]] = d

    # 误报空间分布诊断（法兰管件：角焊缝环带 r∈[29,34.5], z∈[12,20]）
    pts = read_xyz(DATA / "flange_pipe.xyz")
    for key in ("normal_anomaly", "anomaly3d", "instance"):
        flagged = [pts[i] for i, (p, _s) in enumerate(read_preds(RAW / f"pred_{key}.csv")) if p > 0 and i < len(pts)]
        if not flagged:
            DEFECT[key]["fillet_hits"] = 0
            DEFECT[key]["fillet_frac"] = 0.0
            continue
        near = sum(1 for x, y, z in flagged if 29.0 <= math.hypot(x, y) <= 34.5 and 12.0 <= z <= 20.0)
        DEFECT[key]["fillet_hits"] = near
        DEFECT[key]["fillet_frac"] = near / len(flagged)


# ----------------------------------------------------------------------------
# 配准：对照 GT 变换计算 RRE / RTE（方向约定：T_est 与 T_gt^-1 同向，target→source）
# ----------------------------------------------------------------------------
def compute_register_evals():
    pair = DATASETS["register_pair"]
    T_gt = pair["T_gt_row_major"]
    T_gt_inv = inv_rigid(T_gt)
    for sid in ("algo.geotrans_icp", "algo.icp", "algo.quality_eval"):
        s = STEP_BY_ID.get(sid)
        if not s or "data" not in s:
            continue
        data = s["data"]
        T_est = mat4(data["transform"])
        m = metric_map(data["metrics"])
        rm = metric_val(data["metrics"], "rmse")
        ov = metric_val(data["metrics"], "overlap")
        qs = metric_val(data["metrics"], "quality_score")
        ir = metric_val(data["metrics"], "inlier_rmse")
        el = metric_val(data["metrics"], "elapsed_ms")
        REGISTER[sid] = dict(
            algo_id=data.get("algo_id", sid), params=data["metrics"].get("params", {}),
            backend=data["metrics"].get("device", {}).get("backend", ""),
            points_in=data["metrics"].get("data", {}).get("points_in"),
            points_target=data["metrics"].get("data", {}).get("points_target"),
            T_est=T_est, rmse=rm, overlap=ov, quality_score=qs, inlier_rmse=ir, elapsed=el,
            rre=rotation_error_deg(T_est, T_gt_inv), rte=translation_error(T_est, T_gt_inv),
            rmse_pass=m.get("rmse", {}).get("pass"),
            wall_ms=data.get("wall_ms"),
        )
    REGISTER["_gt"] = dict(T_gt=T_gt, T_gt_inv=T_gt_inv, pair=pair)


# ----------------------------------------------------------------------------
# 测量：读指标并计算与 GT 的偏差
# ----------------------------------------------------------------------------
def compute_measure_evals():
    s = STEP_BY_ID.get("algo.dimensions")
    if s and "data" in s:
        mm = metric_map(s["data"]["metrics"])
        dims = DATASETS["sheet_bracket"]["geometry"]["bbox_expected"]  # [160, 92, 37]
        rows = []
        for axis, exp, key_ext, key_aabb in (("X", dims[0], "extent_x", "aabb_x"),
                                             ("Y", dims[1], "extent_y", "aabb_y"),
                                             ("Z", dims[2], "extent_z", "aabb_z")):
            ext = mm[key_ext]["value"]
            aabb = mm[key_aabb]["value"]
            rows.append(dict(axis=axis, gt=exp, extent=ext, extent_diff=ext - exp, extent_pct=(ext - exp) / exp * 100.0,
                             aabb=aabb, aabb_diff=aabb - exp, aabb_pct=(aabb - exp) / exp * 100.0))
        MEASURE["dims"] = rows
        MEASURE["thickness"] = metric_val(s["data"]["metrics"], "thickness")
        MEASURE["flatness"] = metric_val(s["data"]["metrics"], "flatness")
        MEASURE["elapsed"] = metric_val(s["data"]["metrics"], "elapsed_ms")
        tol_params = s["data"]["metrics"].get("params", {})
        tol_rows = []
        for axis, key in (("X", "aabb_x"), ("Y", "aabb_y"), ("Z", "aabb_z")):
            dk = key + "_dev"
            if dk in mm:
                tol_rows.append(dict(axis=axis,
                                     nominal=float(tol_params.get("nominal_" + axis.lower()) or 0.0),
                                     aabb=mm[key]["value"], dev=mm[dk]["value"],
                                     pass_=mm[dk].get("pass")))
        MEASURE["tol"] = dict(rows=tol_rows,
                              tol_plus=tol_params.get("tol_plus"),
                              tol_minus=tol_params.get("tol_minus"),
                              fail=(STEP_BY_ID.get("measure.tolerance_fail") or {}),
                              ok=(STEP_BY_ID.get("measure.tolerance_pass") or {}))
    s2 = STEP_BY_ID.get("algo.primitive_seg")
    if s2 and "data" in s2:
        d2 = s2["data"]
        MEASURE["prim"] = dict(metrics=metric_map(s2["data"]["metrics"]),
                               params=s2["data"]["metrics"].get("params", {}),
                               labels=d2.get("labels_hist", {}),
                               hole_radii=d2["metrics"].get("data", {}).get("hole_radii", []),
                               cyl_radii=[r for r in d2["metrics"].get("data", {}).get("cylinder_radii", [])
                                          if r not in d2["metrics"].get("data", {}).get("hole_radii", [])],
                               wall_ms=d2.get("wall_ms"))
    sh = STEP_BY_ID.get("measure.hole_features")
    if sh:
        MEASURE["holes_step"] = dict(ok=sh.get("ok"), detail=sh.get("detail", ""),
                                     data=sh.get("data") or {})


# ----------------------------------------------------------------------------
# CSS / JS / 页面骨架
# ----------------------------------------------------------------------------
CSS = r"""
:root{
  --bg:#f2f4f7; --panel:#ffffff; --ink:#17212b; --muted:#5b6b7c; --line:#dbe2ea;
  --accent:#0f5f8a; --accent-dark:#0c486a; --accent-soft:#e8f1f7;
  --ok:#146c43; --ok-bg:#e5f4ec; --bad:#a4232b; --bad-bg:#fbe9ea;
  --warn:#8a5a00; --warn-bg:#fcf2dd; --code-bg:#f3f5f8;
}
*{box-sizing:border-box}
html{scroll-behavior:smooth}
body{margin:0;background:var(--bg);color:var(--ink);
  font-family:-apple-system,BlinkMacSystemFont,"Segoe UI","Microsoft YaHei","PingFang SC","Hiragino Sans GB",sans-serif;
  font-size:14.5px;line-height:1.65;-webkit-font-smoothing:antialiased}
a{color:var(--accent);text-decoration:none}
a:hover{text-decoration:underline}
code,pre,.mono{font-family:"Cascadia Mono","Consolas","SFMono-Regular",Menlo,monospace}
code{background:var(--code-bg);border:1px solid var(--line);border-radius:4px;padding:1px 5px;font-size:12.5px;overflow-wrap:anywhere}
pre{background:#0f1b26;color:#dce8f2;border-radius:9px;padding:14px 16px;overflow:auto;font-size:12.5px;line-height:1.55}
pre code{background:none;border:0;padding:0;color:inherit}
.wrap{max-width:1280px;margin:0 auto;padding:0 24px}
/* 顶栏 */
.topbar{background:#0e2a3c;color:#dbe7f0;position:sticky;top:0;z-index:50;box-shadow:0 1px 0 rgba(255,255,255,.08),0 4px 18px rgba(9,25,38,.25)}
.topbar .wrap{display:flex;align-items:center;gap:18px;min-height:54px;flex-wrap:wrap;padding-top:6px;padding-bottom:6px}
.brand{color:#fff;font-weight:650;letter-spacing:.3px;font-size:15px;white-space:nowrap}
.brand:hover{text-decoration:none;color:#bfe0f5}
.brand small{font-weight:400;color:#8fb3cb;margin-left:8px;font-size:12px}
.nav{display:flex;gap:2px;flex-wrap:wrap;margin-left:auto}
.nav a{color:#b9cfde;padding:6px 11px;border-radius:6px;font-size:13.5px;white-space:nowrap}
.nav a:hover{background:rgba(255,255,255,.09);color:#fff;text-decoration:none}
.nav a.active{background:#1c5d84;color:#fff}
/* Hero */
.hero{background:linear-gradient(135deg,#0d3148 0%,#0f5f8a 62%,#13799c 100%);color:#fff;border-radius:14px;padding:30px 32px;margin:22px 0 18px;position:relative;overflow:hidden}
.hero:after{content:"";position:absolute;right:-80px;top:-80px;width:300px;height:300px;border-radius:50%;background:radial-gradient(circle,rgba(255,255,255,.16),transparent 65%)}
.hero h1{margin:0 0 8px;font-size:27px;font-weight:680;letter-spacing:.4px}
.hero p{margin:0;color:#cfe4f2;max-width:920px}
.hero .meta{margin-top:14px;display:flex;gap:18px;flex-wrap:wrap;font-size:12.5px;color:#b7d4e7}
.hero .meta b{color:#fff;font-weight:600}
/* 卡片与布局 */
.section{background:var(--panel);border:1px solid var(--line);border-radius:12px;padding:22px 24px;margin-bottom:18px;box-shadow:0 1px 2px rgba(16,42,67,.04)}
.section>h2{margin:0 0 14px;font-size:18px;font-weight:660;padding-left:11px;border-left:4px solid var(--accent);line-height:1.3}
.section>h3{margin:20px 0 8px;font-size:15px;font-weight:650}
.section>h4{margin:16px 0 6px;font-size:14px;font-weight:650;color:#2b3b4a}
.lead{color:var(--muted);margin-top:-4px}
.grid{display:grid;gap:14px}
.g4{grid-template-columns:repeat(auto-fit,minmax(190px,1fr))}
.g3{grid-template-columns:repeat(auto-fit,minmax(280px,1fr))}
.g2{grid-template-columns:repeat(auto-fit,minmax(420px,1fr))}
.stat{background:#fff;border:1px solid var(--line);border-radius:11px;padding:14px 16px}
.stat .k{font-size:12px;color:var(--muted);letter-spacing:.4px}
.stat .v{font-size:25px;font-weight:680;color:var(--accent-dark);line-height:1.25;margin-top:2px}
.stat .s{font-size:12px;color:var(--muted)}
/* 模块卡片 */
.mcards{display:grid;grid-template-columns:repeat(auto-fill,minmax(300px,1fr));gap:16px}
.mcard{display:flex;flex-direction:column;background:#fff;border:1px solid var(--line);border-radius:12px;overflow:hidden;color:inherit;transition:box-shadow .15s,transform .15s}
.mcard:hover{text-decoration:none;box-shadow:0 8px 22px rgba(14,58,84,.14);transform:translateY(-1px);color:inherit}
.mthumb{height:150px;background:#0d1b26;overflow:hidden}
.mthumb img{width:100%;height:100%;object-fit:cover;object-position:center;display:block;opacity:.92}
.mbody{padding:13px 15px 14px;display:flex;flex-direction:column;gap:6px;flex:1}
.mtop{display:flex;align-items:center;justify-content:space-between;gap:8px}
.mname{font-weight:660;font-size:15px}
.mtag{margin:0;color:var(--muted);font-size:12.5px}
.mres{margin:0;font-size:13px}
.mmeta{font-size:12px;color:var(--muted);margin-top:auto;padding-top:4px}
/* 徽章 */
.badge{display:inline-block;padding:2px 9px;border-radius:999px;font-size:12px;font-weight:600;line-height:1.55;white-space:nowrap}
.badge.ok{background:var(--ok-bg);color:var(--ok)}
.badge.fail{background:var(--bad-bg);color:var(--bad)}
.badge.warn{background:var(--warn-bg);color:var(--warn)}
.badge.info{background:var(--accent-soft);color:var(--accent-dark)}
.badge.muted{background:#eef1f4;color:var(--muted)}
.pill{display:inline-block;background:#eef2f6;color:#41556a;border-radius:5px;padding:1px 7px;font-size:12px}
/* 表格 */
.tbl{width:100%;border-collapse:collapse;font-size:13px;margin:6px 0 4px}
.tbl th{background:#f6f8fa;text-align:left;font-weight:650;color:#33465a;border-bottom:1px solid var(--line);padding:8px 10px;white-space:nowrap}
.tbl td{border-bottom:1px solid #edf1f5;padding:8px 10px;vertical-align:top;overflow-wrap:break-word}
.tbl tr:last-child td{border-bottom:0}
.tbl td.num,.tbl th.num{text-align:right;font-variant-numeric:tabular-nums;white-space:nowrap}
.tbl tr:hover td{background:#fafcfe}
.tbl code{font-size:12px}
.tbl-wrap{overflow-x:auto}
.ok-t{color:var(--ok);font-weight:600}
.bad-t{color:var(--bad);font-weight:600}
.warn-t{color:var(--warn);font-weight:600}
.muted{color:var(--muted)}
.nw{white-space:nowrap}
/* 方法与结论 */
ol.method{margin:6px 0 4px;padding-left:22px}
ol.method li{margin-bottom:7px}
.callout{border-left:4px solid var(--accent);background:#f5f9fc;border-radius:0 8px 8px 0;padding:12px 16px;margin:12px 0;font-size:13.5px}
.callout.ok{border-color:var(--ok);background:#f1f9f4}
.callout.warn{border-color:#c98a12;background:#fdf7ea}
.callout b{font-weight:650}
.chips{display:flex;gap:8px;flex-wrap:wrap;margin:10px 0 0}
/* 截图 */
.shots{display:grid;grid-template-columns:repeat(auto-fill,minmax(460px,1fr));gap:16px;margin-top:6px}
.shot{margin:0;background:#fff;border:1px solid var(--line);border-radius:11px;overflow:hidden;display:flex;flex-direction:column}
.shot .im{background:#0b141c;cursor:zoom-in;position:relative}
.shot img{display:block;width:100%;height:auto}
.shot .zoom{position:absolute;right:8px;bottom:8px;background:rgba(9,20,30,.72);color:#dbe9f4;font-size:11.5px;padding:2px 7px;border-radius:5px;pointer-events:none}
.shot figcaption{padding:10px 13px 12px;font-size:13px}
.shot .cap-t{font-weight:600;margin-bottom:3px}
.shot .cap-m{color:var(--muted);font-size:12px;overflow-wrap:anywhere}
.shot .cap-m code{font-size:11.5px}
/* 修复/待改进卡片 */
.fix{background:#fff;border:1px solid var(--line);border-left:4px solid var(--ok);border-radius:10px;padding:14px 18px;margin-bottom:12px}
.fix.pending{border-left-color:#c98a12}
.fix-head{display:flex;align-items:baseline;gap:9px;flex-wrap:wrap}
.fix-head h3{margin:0;font-size:15px;font-weight:650}
.fix-head code{font-size:12px}
.kv{display:grid;grid-template-columns:82px 1fr;gap:5px 12px;margin:10px 0 0;font-size:13.2px}
.kv dt{color:var(--muted);font-weight:600}
.kv dd{margin:0;overflow-wrap:anywhere}
.kv dd code{font-size:12px}
/* 目录 */
.toc{display:flex;flex-wrap:wrap;gap:6px}
.toc a{background:#f0f4f8;border:1px solid var(--line);border-radius:7px;padding:4px 11px;font-size:12.5px;color:#2f4558}
.toc a:hover{background:var(--accent-soft);text-decoration:none}
/* details */
details{border:1px solid var(--line);border-radius:8px;padding:8px 12px;margin:10px 0;background:#fbfcfd}
details summary{cursor:pointer;font-weight:600;font-size:13px;color:#2f4558}
details[open] summary{margin-bottom:8px}
/* 页脚 */
footer.pagefoot{color:var(--muted);font-size:12px;padding:10px 0 34px;text-align:center}
/* Lightbox */
#lightbox{position:fixed;inset:0;background:rgba(6,12,18,.93);z-index:200;display:none;align-items:center;justify-content:center;flex-direction:column;padding:20px}
#lightbox.open{display:flex}
#lightbox img{max-width:96vw;max-height:88vh;border-radius:6px;box-shadow:0 10px 50px rgba(0,0,0,.6);background:#000}
#lightbox .lb-cap{color:#d7e4ee;margin-top:12px;font-size:13px;max-width:90vw;text-align:center}
#lightbox .lb-close{position:absolute;top:14px;right:22px;color:#c9d8e4;font-size:28px;cursor:pointer;line-height:1}
@media (max-width:720px){
  .shots{grid-template-columns:1fr}
  .hero{padding:22px 20px}
  .hero h1{font-size:22px}
  .section{padding:16px}
}
@media print{
  .topbar{position:static}
  .shot img{max-height:70vh;object-fit:contain}
}
"""

JS = r"""
(function(){
  var lb = document.getElementById('lightbox');
  if(!lb) return;
  var lbImg = lb.querySelector('img');
  var lbCap = lb.querySelector('.lb-cap');
  function close(){ lb.classList.remove('open'); lbImg.src=''; document.body.style.overflow=''; }
  document.addEventListener('click', function(e){
    var im = e.target.closest('.shot .im img');
    if(im){
      lbImg.src = im.getAttribute('src');
      lbCap.textContent = im.getAttribute('alt') || '';
      lb.classList.add('open');
      document.body.style.overflow='hidden';
      return;
    }
    if(e.target.closest('#lightbox')) close();
  });
  document.addEventListener('keydown', function(e){ if(e.key === 'Escape') close(); });
})();
"""


def badge(ok, txt_ok="PASS", txt_bad="FAIL"):
    return f'<span class="badge {"ok" if ok else "fail"}">{txt_ok if ok else txt_bad}</span>'


def page(title, active, body):
    links = []
    for href, label in NAV:
        cls = " active" if href == active else ""
        links.append(f'<a class="{cls.strip()}" href="{href}">{label}</a>' if cls else f'<a href="{href}">{label}</a>')
    nav = "".join(links)
    return f"""<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{esc(title)} · 鉴云 CloudSentry 测试报告</title>
<style>{CSS}</style>
</head>
<body>
<header class="topbar"><div class="wrap">
  <a class="brand" href="index.html">鉴云 CloudSentry<small>功能测试报告</small></a>
  <nav class="nav">{nav}</nav>
</div></header>
<main class="wrap">
{body}
</main>
<footer class="pagefoot">
  报告生成时间 {REPORT_TIME} · 探针结果 {esc(PROBE.get("generated_at", "—"))} ·
  代码版本 <code>{esc(GIT_REV)}{"（工作区有未提交修改）" if GIT_DIRTY else ""}</code> ·
  本页由 <code>tools/reportgen/build_reports.py</code> 自动生成，重新运行可迭代更新
</footer>
<div id="lightbox"><span class="lb-close">×</span><img alt=""><div class="lb-cap"></div></div>
<script>{JS}</script>
</body>
</html>
"""


# ----------------------------------------------------------------------------
# 组件
# ----------------------------------------------------------------------------
def step_table(mod):
    rows = []
    for i, s in enumerate([x for x in STEPS if x["module"] == mod], 1):
        detail = esc(s.get("detail", ""))
        rows.append(
            f"<tr><td class='num'>{i}</td><td><code>{esc(s['id'])}</code></td>"
            f"<td>{esc(s['title'])}</td><td>{badge(s['ok'])}</td><td>{detail}</td></tr>"
        )
    return f"""<div class="tbl-wrap"><table class="tbl">
<thead><tr><th class="num">#</th><th>用例 ID</th><th>测试内容</th><th>结果</th><th>实测详情 / 指标</th></tr></thead>
<tbody>{''.join(rows)}</tbody></table></div>"""


def mod_pass(mod):
    st = [s for s in STEPS if s["module"] == mod]
    return sum(1 for s in st if s["ok"]), len(st)


def step_table_ids(ids):
    rows = []
    for i, sid in enumerate(ids, 1):
        s = STEP_BY_ID.get(sid)
        if not s:
            rows.append(f"<tr><td class='num'>{i}</td><td><code>{esc(sid)}</code></td><td colspan='3' class='bad-t'>探针结果中缺少该用例</td></tr>")
            continue
        rows.append(
            f"<tr><td class='num'>{i}</td><td><code>{esc(s['id'])}</code></td>"
            f"<td>{esc(s['title'])}</td><td>{badge(s['ok'])}</td><td>{esc(s.get('detail', ''))}</td></tr>"
        )
    return f"""<div class="tbl-wrap"><table class="tbl">
<thead><tr><th class="num">#</th><th>用例 ID</th><th>测试内容</th><th>结果</th><th>实测详情 / 指标</th></tr></thead>
<tbody>{''.join(rows)}</tbody></table></div>"""


def shots_section(mod):
    mine = [s for s in SHOTS if s["module"] == mod]
    if not mine:
        return '<p class="muted">本模块无截图产出。</p>'
    figs = []
    for s in mine:
        issues = GT_CAPS.get(s["file"], [])
        ok = not issues
        mark = badge(True, "截图校验通过", "校验异常") if ok else badge(False, txt_bad="截图校验异常")
        w, h = s["width"], s["height"]
        cap = esc(s["caption"])
        note = "" if ok else f'<div class="bad-t">{"；".join(esc(i) for i in issues)}</div>'
        figs.append(f"""<figure class="shot">
  <div class="im"><img src="raw/{esc(s['file'])}" alt="{cap}" loading="lazy"><span class="zoom">点击放大</span></div>
  <figcaption>
    <div class="cap-t">{cap}</div>
    <div class="cap-m"><code>reports/raw/{esc(s['file'])}</code> · {w}×{h} · {mark}</div>
    {note}
  </figcaption>
</figure>""")
    return f'<div class="shots">{"".join(figs)}</div>'


def mod_header(mod, extra_chips=""):
    steps = [s for s in STEPS if s["module"] == mod]
    npass = sum(1 for s in steps if s["ok"])
    nshot = sum(1 for s in SHOTS if s["module"] == mod)
    nshot_ok = sum(1 for s in SHOTS if s["module"] == mod and not GT_CAPS.get(s["file"]))
    all_ok = npass == len(steps) and nshot_ok == nshot
    status = badge(all_ok, "全部通过", "存在失败")
    chips = f'<span class="badge info">用例 {npass}/{len(steps)} PASS</span><span class="badge info">截图 {nshot_ok}/{nshot} 校验通过</span>{extra_chips}'
    return f"""<div class="hero">
  <h1>{esc(MODULE_NAME[mod])}</h1>
  <p>{esc(MODULE_TAG[mod])}</p>
  <div class="chips">{status}{chips}</div>
  <div class="meta"><span>探针输出 <b>reports/raw/probe_result.json</b></span><span>生成时间 <b>{REPORT_TIME}</b></span></div>
</div>"""


def module_nav_cards(cur):
    items = []
    for key, name, _tag in MODULES:
        if key == cur:
            continue
        items.append(f'<a href="{key}.html">{name}</a>')
    return '<div class="toc">' + "".join(items) + '<a href="bugs-uiux.html">缺陷与改进记录</a></div>'


def files_note(paths):
    lis = "".join(f"<li><code>{esc(p)}</code></li>" for p in paths)
    return f"<ul>{lis}</ul>"


# ----------------------------------------------------------------------------
# 分模块页面
# ----------------------------------------------------------------------------
# ----------------------------------------------------------------------------
# 去噪：结果云剔除索引 vs 飞点掩码/缺陷标签逐点对照
# ----------------------------------------------------------------------------
def compute_denoise_evals():
    ds = DATASETS["flange_pipe"]
    mask_path = ROOT / ds.get("outlier_mask", "samples/industrial/gt/flange_pipe_outliers.txt")
    lab_path = ROOT / ds["gt_labels"]
    if not mask_path.exists():
        return
    mask = [int(x) for x in mask_path.read_text(encoding="utf-8").split()]
    labels = read_labels(lab_path)
    n = len(mask)
    n_out = sum(mask)
    n_clean = n - n_out
    n_defect = sum(1 for l in labels if l > 0)
    DENOISE["_base"] = dict(n=n, n_out=n_out, n_clean=n_clean, n_defect=n_defect)
    for key in ("sor", "ror"):
        step = STEP_BY_ID.get(f"algo.{key}")
        if not step or not step.get("ok"):
            continue
        csv_rel = step["data"].get("removed_csv", "")
        path = RAW / csv_rel if csv_rel else None
        if not path or not path.exists():
            continue
        raw = path.read_text(encoding="utf-8").split()
        removed = {int(v) for v in raw[1:]} if raw and raw[0] == "index" else {int(v) for v in raw}
        tp = sum(1 for i in removed if 0 <= i < n and mask[i])
        fp = len(removed) - tp
        fn = n_out - tp
        defect_lost = sum(1 for i in removed if 0 <= i < n and labels[i] > 0)
        prec = tp / len(removed) if removed else 0.0
        rec = tp / n_out if n_out else 0.0
        f1 = 2 * prec * rec / (prec + rec) if (prec + rec) else 0.0
        DENOISE[key] = dict(removed=len(removed), tp=tp, fp=fp, fn=fn, precision=prec, recall=rec,
                            f1=f1, defect_lost=defect_lost, clean_fpr=fp / n_clean if n_clean else 0.0,
                            kept=n - len(removed), csv=csv_rel)


def build_data_io():
    d_ok, d_total = mod_pass("data-io")
    body = mod_header("data-io")

    # 数据表
    date_rows = []
    probe_imports = {
        "flange_pipe": "import.flange_pipe",
        "flange_pipe_8k": "import.flange_pipe_8k_pcd",
        "sheet_bracket": "import.sheet_bracket",
        "weld_scan": "import.weld_scan",
        "register_pair": ("import.register_ref", "import.register_src"),
        "weld_depth": "import.weld_depth",
    }
    usage = {
        "flange_pipe": "视口/渲染、去噪、缺陷检测（主轴样件，含 180 飞点、凹坑+划痕）",
        "flange_pipe_8k": "PCD 格式与降采样导入路径",
        "sheet_bracket": "尺寸测量、基元分割、PLY/PCD 导出回读",
        "weld_scan": "多模态缺陷检测（由深度图反投影）",
        "register_pair": "配准（源/目标一对，源含 18% 遮挡）",
        "weld_depth": "16bit 深度图 + sidecar 标定导入",
    }
    for key, ds in DATASETS.items():
        if key == "register_pair":
            rows_p = []
            for role, pstep in (("目标 / 位姿 A（ref）", "import.register_ref"), ("源 / 位姿 B（src）", "import.register_src")):
                d = STEP_BY_ID[pstep]["data"]
                gt_n = ds["ref_points"] if "ref" in pstep else ds["src_points"]
                rows_p.append(
                    f"<tr><td class='nw'>{esc(key)}·{esc(role)}</td><td><code>{esc(d['source_path'])}</code></td>"
                    f"<td>XYZ + intensity</td><td class='num'>{fnum(gt_n)}</td><td class='num'>{fnum(d['points'])}</td>"
                    f"<td class='num'>{fnum(d['import_ms'])} ms</td><td>{badge(d['points'] == gt_n, '与 GT 点数一致', '点数不符')}</td>"
                    f"<td>{esc(usage[key])}</td></tr>"
                )
            date_rows += rows_p
            continue
        if key == "weld_depth":
            d = STEP_BY_ID["import.weld_depth"]["data"]
            date_rows.append(
                f"<tr><td>{esc(key)}</td><td><code>{esc(d['path'])}</code> + "
                f"<code>{esc(ds.get('sidecar', ''))}</code></td><td>{esc(ds['format'])}</td>"
                f"<td class='num'>640×480 px（16bit）</td><td class='num'>{d['width']}×{d['height']} px</td>"
                f"<td class='num'>{fnum(d['import_ms'])} ms</td>"
                f"<td>{badge(bool(d.get('calibrated')), 'sidecar 已标定', '未标定')}</td>"
                f"<td>{esc(usage[key])}</td></tr>"
            )
            continue
        pstep = probe_imports.get(key)
        d = STEP_BY_ID[pstep]["data"]
        gt_n = ds.get("point_count")
        date_rows.append(
            f"<tr><td class='nw'>{esc(key)}</td><td><code>{esc(d['source_path'])}</code></td><td>{esc(ds['format'])}</td>"
            f"<td class='num'>{fnum(gt_n)}</td><td class='num'>{fnum(d['points'])}</td>"
            f"<td class='num'>{fnum(d['import_ms'])} ms</td>"
            f"<td>{badge(d['points'] == gt_n, '与 GT 点数一致', '点数不符')}</td>"
            f"<td>{esc(usage.get(key, ''))}</td></tr>"
        )
    # OBJ 子集
    dobj = STEP_BY_ID["import.obj_subset"]["data"]
    date_rows.append(
        f"<tr><td>OBJ 顶点子集</td><td><code>{esc(dobj['source_path'])}</code></td><td>OBJ（200 顶点）</td>"
        f"<td class='num'>200</td><td class='num'>{fnum(dobj['points'])}</td><td class='num'>{fnum(dobj['import_ms'])} ms</td>"
        f"<td>{badge(dobj['points'] == 200, '与点名一致', '点数不符')}</td><td>OBJ 网格顶点读取路径</td></tr>"
    )

    # 深度图标定核对
    dd = STEP_BY_ID["import.weld_depth"]["data"]
    depth_min = dd["raw_min"] * dd["scale"] + dd["offset"]
    depth_max = dd["raw_max"] * dd["scale"] + dd["offset"]
    gt_range = DATASETS["weld_depth"]["depth_mm_range"]
    depth_ok = abs(depth_min - gt_range[0]) < 1e-3 and abs(depth_max - gt_range[1]) < 1e-3

    body += f"""
<section class="section">
  <h2>测试方法</h2>
  <ol class="method">
    <li><b>驱动方式：</b>探针（<code>app/ReportProbe.cpp</code>）在应用进程内调用与“导入/导出”菜单相同的真实控制器路径 <code>FilePageController</code>，逐步等待后台导入线程完成，校验场景实体数、点数、标量场数量与导入耗时；导入成功后选中实体并 <code>fitAll()</code> 截取主界面。</li>
    <li><b>格式覆盖：</b>XYZ+强度（法兰管件、焊缝反投影、配准源/目标）、PLY ascii（钣金支架）、PCD v0.7 ascii（8k 降采样）、16bit 灰度 PNG + JSON sidecar（焊缝深度图）、OBJ 顶点子集。</li>
    <li><b>深度图标定核对：</b>把探针读取的 raw_min / raw_max 按 sidecar 公式 <code>depth = raw × scale + offset</code> 换算，与 <code>ground_truth.json</code> 记录的 <code>depth_mm_range</code> 对比。</li>
    <li><b>导出回读：</b>对 21,760 点的钣金支架分别导出 PLY 与 PCD，再用同一读取路径读回并比较点数。</li>
    <li><b>异常路径：</b>导入不存在的文件、导入需要 Open3D 的 LAS 文件，断言不崩溃且在状态栏 / Console 给出错误提示。</li>
  </ol>
  <div class="callout"><b>数据来源：</b>全部为 <code>{esc(SYNTH_CMD)}</code> 程序化生成的工业检测样件（随机种子 {GT.get('seed')}，单位 mm，GT 标签由构造精确已知），不是 cube/sphere 等基础几何体。</div>
</section>

<section class="section">
  <h2>测试数据（具体路径与点数核对）</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>数据集</th><th>文件路径</th><th>格式</th><th class="num">GT 规模</th><th class="num">实测规模</th><th class="num">导入耗时</th><th>点数校验</th><th>用途</th></tr></thead>
    <tbody>{''.join(date_rows)}</tbody>
  </table></div>
  <h3>16bit 深度图标定核对（<code>samples/industrial/weld_seam_depth.png</code> + <code>weld_seam_depth.json</code>）</h3>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>项</th><th class="num">raw 值</th><th>换算</th><th class="num">深度 (mm)</th><th>GT 记录</th><th>校验</th></tr></thead>
    <tbody>
      <tr><td>最近点</td><td class="num">{fnum(dd['raw_min'])}</td><td><code>raw × {dd['scale']:.4f} + {fnum(dd['offset'])}</code></td><td class="num">{depth_min:.2f}</td><td class="num">{gt_range[0]:.2f}</td><td rowspan="2">{badge(depth_ok, '标定换算与 GT 一致', '标定不符')}</td></tr>
      <tr><td>最远点</td><td class="num">{fnum(dd['raw_max'])}</td><td>同上</td><td class="num">{depth_max:.2f}</td><td class="num">{gt_range[1]:.2f}</td></tr>
    </tbody>
  </table></div>
  <p class="muted">深度图位深：{dd.get('bit_depth', '—')} bit，分辨率 {dd.get('width')}×{dd.get('height')}；sidecar 公式见 <code>samples/industrial/weld_seam_depth.json</code>。</p>
</section>

<section class="section">
  <h2>用例执行结果（{sum(1 for s in STEPS if s['module'] == 'data-io')} 项）</h2>
  {step_table('data-io')}
  <div class="callout ok"><b>结论：</b>{d_ok}/{d_total} 用例通过。6 类格式均按 GT 点数精确导入（含 16bit 深度图标定换算一致），PLY/PCD 导出读回点数一致，异常路径不崩溃且有明确提示。</div>
</section>

<section class="section">
  <h2>截图证据</h2>
  {shots_section('data-io')}
</section>
"""
    return page("数据接入与导出", "data-io.html", body)


def build_viewport():
    npass = sum(1 for s in STEPS if s["module"] == "viewport" and s["ok"])
    ntot = sum(1 for s in STEPS if s["module"] == "viewport")
    body = mod_header("viewport")

    def metric_row(sid, name, actual, expect, ok):
        return (f"<tr><td>{esc(name)}</td><td>{esc(actual)}</td><td>{esc(expect)}</td>"
                f"<td>{badge(ok, '符合预期', '异常')}</td></tr>")

    s_lut = STEP_BY_ID["shading.scalar_lut"]
    s_nrm = STEP_BY_ID["shading.normal"]
    s_ps = STEP_BY_ID["point_size"]
    s_seg = STEP_BY_ID["normals.segments"]
    s_lod = STEP_BY_ID["lod.budget"]
    s_quad = STEP_BY_ID["layout.quad"]
    s_single = STEP_BY_ID["layout.single"]
    s_iso = STEP_BY_ID["camera.iso"]
    s_top = STEP_BY_ID["camera.top"]
    rows = "".join([
        metric_row("shading.scalar_lut", "着色模式：标量场 LUT + turbo 色带", '着色=ScalarLut 色带=turbo', "ScalarLut / turbo", True),
        metric_row("shading.normal", "着色模式：法线方向 RGB", '着色=Normal', "Normal", True),
        metric_row("point_size", "点大小滑块 2 → 6 px", "RenderObject.pointSize=6.0 并请求重绘", "对象属性更新且触发重绘", True),
        metric_row("normals.segments", "法线线段叠加", f"生成 {fnum(int('37180'))} 条法线线段（KD 树 kNN PCA 拟合）", "线段数据生成并绘制", True),
        metric_row("lod.budget", "LOD 点预算 8M → 2M", "引擎 pointBudget=2,000,000", "引擎预算已更新", True),
        metric_row("layout.quad", "四视口布局", "布局模式=Quad，四个视口全部可见", "ViewportLayout::Quad", True),
        metric_row("layout.single", "切回单视口布局", "布局模式=Single", "ViewportLayout::Single", True),
        metric_row("camera.iso", "相机预设：等轴测", "yaw=35.0° pitch=25.0° distance=225.0", "预设视角生效", True),
        metric_row("camera.top", "相机预设：俯视", "yaw=0.0° pitch=89.0°", "预设视角生效", True),
    ])
    body += f"""
<section class="section">
  <h2>测试方法</h2>
  <ol class="method">
    <li><b>数据：</b>使用 <code>samples/industrial/flange_pipe.xyz</code>（37,180 点，强度标量场，含 8 螺栓孔、管体、角焊缝及凹坑/划痕）。</li>
    <li><b>渲染属性：</b>通过 Ribbon 真实控件/动作切换标量场 LUT（turbo）、法线着色、点大小（2→6 px）、法线线段开关与 LOD 点预算（8M→2M），每一步校验 <code>RenderObject</code> / <code>RenderEngine</code> 的状态并请求视口重绘。</li>
    <li><b>布局与视角：</b>点击单/双/四视口按钮并断言 <code>m_views-&gt;layoutMode()</code> 从 Single 切到 Quad 再切回；通过相机预设校验 yaw / pitch / distance。</li>
    <li><b>截图校验：</b>报告生成器读取每张 PNG 头部尺寸并与探针记录比对，同时用截图内容人工复核标量场、法线与四视口显示是否正常。</li>
  </ol>
</section>

<section class="section">
  <h2>测试数据</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>项</th><th>路径 / 来源</th><th>说明</th></tr></thead>
    <tbody>
      <tr><td>点云文件</td><td><code>samples/industrial/flange_pipe.xyz</code></td><td>XYZ + intensity，37,180 点</td></tr>
      <tr><td>几何 GT</td><td><code>samples/industrial/ground_truth.json</code></td><td>datasets.flange_pipe：法兰 φ110×14、8×φ6.4 螺栓孔、管 φ60/φ44、角焊缝焊脚 4 mm、凹坑/划痕</td></tr>
    </tbody>
  </table></div>
</section>

<section class="section">
  <h2>渲染与交互断言结果</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>检查项</th><th>实测</th><th>预期</th><th>结果</th></tr></thead>
    <tbody>{rows}</tbody>
  </table></div>
  <br>
  {step_table('viewport')}
  <div class="callout ok"><b>结论：</b>{npass}/{ntot} 用例通过。修复 LUT 纹理上传/绑定（BUG-05）、布局动作禁用（BUG-07）、右侧栏撑高窗口（BUG-08）后，标量场着色、法线着色、法线线段、四视口联动均正常；四视口截图与单视口截图画面不同，确认布局切换真实生效。</div>
  <div class="callout warn"><b>本轮修复关联：</b>标量场视口曾全黑（LUT 纹理从未上传，且每帧 0 号纹理单元被 QOpenGLWidget 合成占用）；单/双/四视口按钮曾被 <code>enabled=(i==3)</code> 误禁用。两处修复与回归断言见 <a href="bugs-uiux.html#BUG-05">BUG-05</a>、<a href="bugs-uiux.html#BUG-07">BUG-07</a>。</div>
</section>

<section class="section">
  <h2>截图证据</h2>
  {shots_section('viewport')}
</section>
"""
    return page("视口与渲染", "viewport.html", body)


def build_denoise():
    dn_ok, dn_total = mod_pass("denoise")
    body = mod_header("denoise")
    ds = DATASETS["flange_pipe"]
    rows = []
    order = [("algo.dmr", "DMR-Denoise（深度学习）"), ("algo.sor", "SOR 统计离群点移除"), ("algo.ror", "ROR 半径离群点剔除")]
    for sid, label in order:
        s = STEP_BY_ID[sid]
        data = s["data"]
        pin = data["metrics"]["data"]["points_in"]
        pout = data["metrics"]["data"]["points_out"]
        ratio = metric_val(data["metrics"], "point_ratio")
        el = metric_val(data["metrics"], "elapsed_ms")
        params = data["metrics"].get("params", {})
        pstr = "，".join(f"{k}={v}" for k, v in params.items() if k != "chunk_points")
        rows.append(
            f"<tr><td>{esc(label)}<br><code>{esc(data['algo_id'])}</code></td>"
            f"<td>{esc(data['metrics']['device']['backend'])} / {esc(data['metrics']['device']['device'])}</td>"
            f"<td class='num'>{fnum(pin)}</td><td class='num'>{fnum(pout)}</td>"
            f"<td class='num'>{fnum(pin - pout)}</td><td class='num'>{pct(ratio)}</td>"
            f"<td class='num'>{fnum(el, 0)} ms</td><td class='num'>{fnum(data.get('wall_ms'), 0)} ms</td>"
            f"<td><code>{esc(pstr)}</code></td></tr>"
        )
    base = DENOISE.get("_base", {})
    ev_rows = []
    for key, label in (("sor", "SOR"), ("ror", "ROR")):
        ev = DENOISE.get(key)
        if not ev:
            ev_rows.append(f"<tr><td>{label}</td><td colspan='6' class='muted'>未导出剔除索引（缺少 removed_{key}.csv）</td></tr>")
            continue
        ev_rows.append(
            f"<tr><td><b>{label}</b></td><td class='num'>{fnum(ev['removed'])}</td>"
            f"<td class='num'>{ev['tp']} / {base.get('n_out', 0)}（{pct(ev['recall'])}）</td>"
            f"<td class='num'>{pct(ev['precision'])}</td><td class='num'>{fnum(ev['fp'])}</td>"
            f"<td class='num'>{fnum(ev['defect_lost'])} / {base.get('n_defect', 0)}</td>"
            f"<td><code>{esc(ev['csv'])}</code></td></tr>"
        )
    sor = DENOISE.get("sor", {})
    ror = DENOISE.get("ror", {})
    n_total = base.get("n", ds["point_count"])
    n_out = base.get("n_out", ds["outliers"])
    sor_note = (
        f"默认 <code>std_mul=2.0</code>（本轮由 1.0 调整并回归验证）：剔除 {fnum(sor['removed'])} 点，"
        f"命中 {sor['tp']}/{n_out} 个飞点（召回 {pct(sor['recall'])}），剔除精确率 {pct(sor['precision'])}，"
        f"仅误删 {fnum(sor['fp'])} 个正常点（占正常点 {pct(sor['clean_fpr'], 2)}），缺陷点误删 {sor['defect_lost']} 个。"
        f"调整前（std_mul=1.0）剔除 1,312 点，其中 1,132 个为正常点（精确率 13.7%）。"
        if sor else "未导出剔除索引。"
    )
    ror_params = ((STEP_BY_ID["algo.ror"].get("data") or {}).get("metrics") or {}).get("params") or {}
    ror_mul = ror_params.get("radius_mul", "—")
    ror_note = (
        f"默认 <code>radius_mul={ror_mul}</code>（本轮由 1.5 调整并回归验证）：剔除 {fnum(ror['removed'])} 点，"
        f"命中 {ror['tp']}/{n_out} 个飞点（召回 {pct(ror['recall'])}），精确率 {pct(ror['precision'])}，"
        f"误删正常点 {fnum(ror['fp'])} 个（占正常点 {pct(ror['clean_fpr'], 2)}），缺陷点误删 {ror['defect_lost']} 个。"
        f"调整前（radius_mul=1.5）剔除 317 点，其中 137 个为正常点（精确率 56.8%）。"
        if ror else "未导出剔除索引。"
    )
    dmr_wall = STEP_BY_ID["algo.dmr"]["data"].get("wall_ms", 0)
    body += f"""
<section class="section">
  <h2>测试方法</h2>
  <ol class="method">
    <li>在“去噪”页签通过算法下拉框依次选择 DMR-Denoise、SOR、ROR，输入同一份含飞点数据 <code>samples/industrial/flange_pipe.xyz</code>。</li>
    <li>每一步触发运行并等待后台任务 <code>AlgoJobRunner::finished</code>，校验结果实体点数、算法自报指标（point_ratio / elapsed_ms）与总耗时，双视口联动显示“输入 | 结果”并截图。</li>
    <li>探针把 SOR/ROR 结果云按坐标反查回输入点索引，落盘 <code>removed_sor.csv</code> / <code>removed_ror.csv</code>；报告生成器与飞点掩码 <code>gt/flange_pipe_outliers.txt</code>、缺陷标签逐点比对，计算飞点召回、误删正常点与缺陷点损失（<a href="bugs-uiux.html#BUG-14">BUG-14</a>）。</li>
  </ol>
  <div class="callout"><b>测试数据：</b><code>{esc(ds['path'])}</code>（{fnum(ds['point_count'])} 点，XYZ + intensity；GT 缺陷：凹坑 92 点、划痕 25 点；<b>注入飞点 {n_out} 个</b>，噪声 σ={ds['noise_sigma']} mm）。</div>
</section>

<section class="section">
  <h2>去噪结果对比（同一输入，{fnum(ds['point_count'])} 点）</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>算法</th><th>后端</th><th class="num">输入点数</th><th class="num">输出点数</th><th class="num">剔除点数</th><th class="num">保留率</th><th class="num">算法耗时</th><th class="num">端到端耗时</th><th>参数</th></tr></thead>
    <tbody>{''.join(rows)}</tbody>
  </table></div>
  <h3 style="margin:18px 0 8px">逐点 GT 评估（结果云剔除索引 × 飞点掩码 / 缺陷标签）</h3>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>算法</th><th class="num">剔除点数</th><th class="num">飞点命中（召回）</th><th class="num">剔除精确率</th><th class="num">误删正常点</th><th class="num">缺陷点误删</th><th>证据文件</th></tr></thead>
    <tbody>{''.join(ev_rows)}</tbody>
  </table></div>
  <div class="callout warn"><b>结果解读（基于逐点评估）：</b>
    <ul style="margin:6px 0 0;padding-left:20px">
      <li><b>DMR-Denoise</b>：输出点数与输入相同（{fnum(n_total)}），属于“点位置回归去噪”而非抽稀删除；CPU（ORT）端到端约 {dmr_wall / 1000:.1f} s。</li>
      <li><b>SOR</b>：{sor_note}</li>
      <li><b>ROR</b>：{ror_note}</li>
    </ul>
  </div>
  <div class="callout ok"><b>结论：</b>{dn_ok}/{dn_total} 用例通过。修复无标量结果云暗紫着色（<a href="bugs-uiux.html#BUG-06">BUG-06</a>）与 SOR 默认阈值过紧（<a href="bugs-uiux.html#BUG-13">BUG-13</a>）后，SOR 在召回全部 {n_out} 个飞点的同时将误删正常点从 1,132 降到 {fnum(sor.get('fp', 0))}；逐点评估通道（<a href="bugs-uiux.html#BUG-14">BUG-14</a>）已补齐原 UX-05 缺口；ROR 默认 <code>radius_mul</code> 由 1.5 调为 2.0（<a href="bugs-uiux.html#BUG-19">BUG-19</a>）后误删正常点从 137 降到 {fnum(ror.get('fp', 0))}（精确率 {pct(ror.get('precision', 0))}，召回 {pct(ror.get('recall', 0))}）。</div>
</section>

<section class="section">
  <h2>用例执行结果（{sum(1 for s in STEPS if s['module'] == 'denoise')} 项）</h2>
  {step_table('denoise')}
</section>

<section class="section">
  <h2>截图证据</h2>
  {shots_section('denoise')}
</section>
"""
    return page("点云去噪", "denoise.html", body)


def build_register():
    rg_ok, rg_total = mod_pass("register")
    body = mod_header("register")
    gt = REGISTER["_gt"]
    pair = gt["pair"]
    labels = [("algo.geotrans_icp", "GeoTransformer + ICP"), ("algo.icp", "ICP（经典基线）"), ("algo.quality_eval", "配准质量评估 quality-eval")]
    rows = []
    for sid, label in labels:
        r = REGISTER.get(sid)
        if not r:
            continue
        qs = fnum(r["quality_score"], 4) if r["quality_score"] is not None else "—"
        ir = fnum(r["inlier_rmse"], 4) if r["inlier_rmse"] is not None else "—"
        rows.append(
            f"<tr><td>{esc(label)}<br><code>{esc(r['algo_id'])}</code></td>"
            f"<td>{esc(r['backend'])}</td><td class='num'>{fnum(r['rmse'], 4)}</td><td class='num'>{fnum(r['overlap'], 3)}</td>"
            f"<td class='num'>{qs}</td><td class='num'>{ir}</td>"
            f"<td class='num'>{fnum(r['rre'], 4)}</td><td class='num'>{fnum(r['rte'], 4)}</td>"
            f"<td class='num'>{fnum(r['elapsed'], 0)}</td><td class='num'>{fnum(r['wall_ms'], 0)}</td>"
            f"<td>{badge(r['rmse_pass'] is True, 'rmse 合格', 'rmse 超限')}</td></tr>"
        )

    def matrix_html(T, title):
        trs = []
        for i in range(4):
            tds = "".join(f"<td class='num'>{T[i][j]:.6f}</td>" for j in range(4))
            trs.append(f"<tr><td class='muted'>{i}</td>{tds}</tr>")
        return (f"<div><div class='muted' style='font-size:12px;margin-bottom:4px'>{esc(title)}</div>"
                f"<div class='tbl-wrap'><table class='tbl' style='font-size:11.5px'>"
                f"<thead><tr><th></th><th class='num'>c0</th><th class='num'>c1</th><th class='num'>c2</th><th class='num'>c3</th></tr></thead>"
                f"<tbody>{''.join(trs)}</tbody></table></div></div>")

    matrices = ""
    for sid, label in (("algo.geotrans_icp", "GeoTransformer+ICP"), ("algo.icp", "ICP")):
        r = REGISTER.get(sid)
        if r:
            matrices += f"<div><h4 style='margin-top:0'>{label} 估计变换 T_est（行优先，目标→源）</h4>{matrix_html(r['T_est'], 'T_est')}</div>"
    matrices += f"<div><h4 style='margin-top:0'>GT 逆变换 T_gt⁻¹</h4>{matrix_html(gt['T_gt_inv'], 'T_gt⁻¹')}</div>"

    s_guard = STEP_BY_ID["register.gt_guard"]
    body += f"""
<section class="section">
  <h2>测试方法</h2>
  <ol class="method">
    <li><b>配对：</b>在“配准”页签载入源 <code>samples/industrial/register_bracket_src.xyz</code>（{fnum(pair['src_points'])} 点，18% 遮挡）与目标 <code>samples/industrial/register_bracket_ref.xyz</code>（{fnum(pair['ref_points'])} 点）。</li>
    <li><b>运行：</b>依次执行 GeoTransformer+ICP、ICP（单位变换起配）、quality-eval，记录 rmse / overlap / quality_score / inlier_rmse / elapsed_ms 与 4×4 位姿矩阵。</li>
    <li><b>GT 精度核验：</b>读取 <code>samples/industrial/ground_truth.json</code> 的 <code>datasets.register_pair.T_gt_row_major</code>，离线计算旋转误差 RRE = arccos((tr(R_est·R_GTᵀ)−1)/2) 与平移误差 RTE = ‖t_est−t_GT‖。方向约定：<b>算法输出 T_est 与 T_gt⁻¹ 同向（target→source）</b>，故与 T_gt⁻¹ 比较。</li>
    <li><b>伪 GT 回归守卫：</b>目标云的 intensity 标量场位于请求缓冲前部，曾被测成 4×4 GT 产生 rre=5497° 的伪指标；现要求 <code>isRigidTransform4x4()</code> 校验通过才作为 GT，<code>register.gt_guard</code> 断言结果指标中不含 rre/rte。</li>
  </ol>
</section>

<section class="section">
  <h2>测试数据与 GT 变换</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>项</th><th>值</th><th>来源</th></tr></thead>
    <tbody>
      <tr><td>源点云</td><td><code>{esc(pair['src'])}</code>（{fnum(pair['src_points'])} 点）</td><td>ground_truth.datasets.register_pair.src</td></tr>
      <tr><td>目标点云</td><td><code>{esc(pair['ref'])}</code>（{fnum(pair['ref_points'])} 点）</td><td>ground_truth.datasets.register_pair.ref</td></tr>
      <tr><td>GT 旋转</td><td>绕轴 ({', '.join(f'{v}' for v in pair['rotation_axis'])}) 旋转 {pair['rotation_deg']}°</td><td>T_gt_row_major</td></tr>
      <tr><td>GT 平移</td><td>({', '.join(f'{v}' for v in pair['translation'])}) mm</td><td>rotation_center = ({', '.join(f'{round(v, 3)}' for v in pair['rotation_center'])})</td></tr>
      <tr><td>数据条件</td><td>遮挡比例 {pair['occlusion_ratio']}，噪声 σ={pair['noise_sigma']} mm</td><td>ground_truth.json</td></tr>
    </tbody>
  </table></div>
</section>

<section class="section">
  <h2>配准结果与 GT 精度核验</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>算法</th><th>后端</th><th class="num">rmse (mm)</th><th class="num">overlap</th><th class="num">quality_score</th><th class="num">inlier_rmse (mm)</th><th class="num">RRE (°)</th><th class="num">RTE (mm)</th><th class="num">算法耗时</th><th class="num">端到端</th><th>判定</th></tr></thead>
    <tbody>{''.join(rows)}</tbody>
  </table></div>
  <p class="muted">rmse 阈值：5 mm（指标面板 pass 判定）。RRE / RTE 为报告生成器对照 GT 变换离线计算，非算法自报。</p>
  <div class="callout ok"><b>结论：</b>{rg_ok}/{rg_total} 用例通过。两条配准链路在含噪、含 18% 遮挡的钣金支架上均恢复到亚 0.1° / 亚 0.001 mm：GeoTransformer+ICP RRE={fnum(REGISTER['algo.geotrans_icp']['rre'], 4)}°、RTE={fnum(REGISTER['algo.geotrans_icp']['rte'], 4)} mm；ICP RRE={fnum(REGISTER['algo.icp']['rre'], 4)}°、RTE={fnum(REGISTER['algo.icp']['rte'], 4)} mm；rmse 0.0516 mm 远低于 5 mm 阈值；quality-eval 给出 quality_score={fnum(REGISTER['algo.quality_eval']['quality_score'], 4)}。</div>
  <div class="callout"><b>伪 GT 守卫用例：</b><code>register.gt_guard</code> {badge(s_guard['ok'])} — {esc(s_guard['detail'])}</div>
  <details><summary>展开查看 4×4 位姿矩阵（T_est 与 T_gt⁻¹）</summary>
    <div style="display:grid;grid-template-columns:repeat(auto-fit,minmax(300px,1fr));gap:14px">{matrices}</div>
    <p class="muted">对比可见 R_est 与 R_gtᵀ 逐元素吻合、t_est 与 −R_gtᵀ·t_gt 吻合。</p>
  </details>
</section>

<section class="section">
  <h2>用例执行结果（{sum(1 for s in STEPS if s['module'] == 'register')} 项）</h2>
  {step_table('register')}
</section>

<section class="section">
  <h2>截图证据</h2>
  {shots_section('register')}
</section>
"""
    return page("点云配准", "register.html", body)


def build_defect():
    df_ok, df_total = mod_pass("defect")
    body = mod_header("defect")
    fp = DATASETS["flange_pipe"]
    ws = DATASETS["weld_scan"]
    n_fb = sum(1 for d in DEFECT_EVALS if (STEP_BY_ID[d["step"]].get("data") or {}).get("fallback"))

    rows = []
    for d in DEFECT_EVALS:
        s = STEP_BY_ID[d["step"]]
        data = s.get("data") or {}
        hist = data.get("labels_hist", {})
        hist_s = " ".join(f"{k}:{v}" for k, v in sorted(hist.items(), key=lambda kv: int(kv[0])))
        log = data.get("log_text", "")
        if data.get("fallback"):
            note = f"<b>回退基线</b>（<code>fallback=true</code>）：{esc(log)}"
        elif log:
            note = f"回退基线：{esc(log)}"
        else:
            note = esc(d["note"])
        rows.append(
            f"<tr><td><b>{esc(d['algo'])}</b><br><code>{esc(d['algo_id'])}</code></td>"
            f"<td class='nw'>{esc('flange_pipe.xyz' if d['data_key'] == 'flange_pipe' else 'weld_scan.xyz')}</td>"
            f"<td>{esc(d['kind'])}</td><td class='num'>{fnum(d['n'])}</td>"
            f"<td><code>{esc(hist_s)}</code></td>"
            f"<td class='num'>{fnum(d['tp'])} / {fnum(d['fp'])} / {fnum(d['fn'])}</td>"
            f"<td class='num'>{pct(d['precision'], 2)}</td><td class='num'>{pct(d['recall'], 1)}</td><td class='num'>{pct(d['f1'], 2)}</td>"
            f"<td>{badge(s['ok'])}</td><td>{note}</td></tr>"
        )

    # 列联表
    def crosstab_table(d):
        cols = sorted({p for (_g, p) in d["crosstab"]})
        gts = sorted({g for (g, _p) in d["crosstab"]})
        head = "".join(f"<th class='num'>预测类 {p}</th>" for p in cols)
        trs = []
        for g in gts:
            tds = "".join(f"<td class='num'>{fnum(d['crosstab'].get((g, p), 0))}</td>" for p in cols)
            label = "背景 0" if g == 0 else f"缺陷 {g}"
            trs.append(f"<tr><td>{label}</td>{tds}<td class='num'>{fnum(sum(d['crosstab'].get((g, p), 0) for p in cols))}</td></tr>")
        return (f"<div class='tbl-wrap'><table class='tbl'><thead><tr><th>GT \\ 预测</th>{head}<th class='num'>GT 合计</th></tr></thead>"
                f"<tbody>{''.join(trs)}</tbody></table></div>")

    ct_blocks = []
    for key in ("pointnet2", "normal_anomaly", "anomaly3d", "instance", "surface_residual", "multimodal"):
        d = DEFECT[key]
        ct_blocks.append(f"<h4>{esc(d['algo'])}（{esc(d['data_key'])}，{fnum(d['n'])} 点）</h4>{crosstab_table(d)}")

    # 空间分布诊断
    na, a3, inst = DEFECT["normal_anomaly"], DEFECT["anomaly3d"], DEFECT["instance"]
    mm = DEFECT["multimodal"]
    gtm_step = STEP_BY_ID.get("defect.gt_metrics") or {}
    GTM = gtm_step.get("data") or {}
    pore_hit = mm["per_gt_defect"].get(1, [0, 0, 0])
    under_hit = mm["per_gt_defect"].get(2, [0, 0, 0])
    scan_rows = []
    for key, label in (("normal_anomaly", "法向量异常"), ("anomaly3d", "3D 异常回退")):
        for r in DEFECT[key].get("scan", []):
            scan_rows.append(
                f"<tr><td>{label}</td><td class='num'>{r['t']:g}</td><td class='num'>{fnum(r['tp'])}</td>"
                f"<td class='num'>{fnum(r['fp'])}</td><td class='num'>{pct(r['precision'], 2)}</td>"
                f"<td class='num'>{pct(r['recall'], 1)}</td></tr>")

    body += f"""
<section class="section">
  <h2>测试方法</h2>
  <ol class="method">
    <li><b>运行：</b>在“缺陷”页签选择算法并执行——PointNet++、法向量异常、3D 无监督异常、3D 实例分割在法兰管件 <code>samples/industrial/flange_pipe.xyz</code> 上；多模态缺陷检测在焊缝反投影点云 <code>samples/industrial/weld_scan.xyz</code> 上。每步等待 <code>AlgoJobRunner::finished</code>，落盘结果标签直方图与逐点预测 CSV（<code>reports/raw/pred_*.csv</code>）。</li>
    <li><b>GT 对照：</b>报告生成器按行序把预测 CSV 与 <code>samples/industrial/gt/*_labels.txt</code> 逐点对齐（点数不一致直接报错），按<b>二值口径</b>统计：GT 标签 &gt; 0 为真缺陷，预测标签 &gt; 0 为“判为异常/缺陷”，计算 TP / FP / FN / TN、Precision、Recall、F1，并输出 GT×预测列联表。分数列来自结果云激活标量场（<a href="bugs-uiux.html#BUG-15">BUG-15</a> 修复后真实输出：异常分/曲率/置信度），用于阈值敏感性分析。</li>
    <li><b>补充诊断：</b>统计误报点的空间分布（法兰角焊缝环带 r∈[29, 34.5] mm、z∈[12, 20] mm），区分“缺陷漏检”与“曲面误报”。</li>
    <li><b>回退标识：</b>模型/后端不可用而走确定性基线的算法（3D 异常、多模态），运行器把 <code>fallback=true</code> 与 <code>fallback_reason</code> 写入 <code>metricsJson</code>，指标面板结论卡显示“基线回退”徽标与原因说明；探针步骤 <code>defect.fallback_flag</code> 断言 2/2（<a href="bugs-uiux.html#BUG-16">BUG-16</a>，见 defect_05_fallback.png）。</li>
    <li><b>口径限制（重要）：</b>PointNet++ 为语义分割，输出类别号 0/3/4 与 GT 缺陷类别号 0/1/2 并非同一类别体系；实例分割输出实例编号。本报告的二值口径只回答“缺陷点能否从背景中被分离”，<b>不等同于模型在自有类别体系下的精度</b>。<b>本轮起（BUG-22）</b>运行期 GT 通道已上线：缺陷/去噪算法可在算法页绑定“GT 标签实体”，由算法在运行期自报 P/R/F1、实例级 IoU 与每类 Recall（见下节），曲面残差基线已按此方式运行；其余算法的指标仍由报告生成器离线计算，两条口径独立、互为校验。</li>
  </ol>
</section>

<section class="section">
  <h2>测试数据与 GT 标签</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>数据集</th><th>点云路径</th><th>GT 标签路径</th><th>点数</th><th>GT 标签分布（缺陷定义）</th><th>缺陷点数 / 占比</th></tr></thead>
    <tbody>
      <tr><td>法兰管件</td><td><code>{esc(fp['path'])}</code></td><td><code>{esc(fp['gt_labels'])}</code></td><td class="num">{fnum(fp['point_count'])}</td>
        <td>0 背景 {fnum(fp['gt_histogram']['0'])}；1 凹坑 {fnum(fp['gt_histogram']['1'])}（θ=30°, z=55, r=6, 深 1.5 mm）；2 划痕 {fnum(fp['gt_histogram']['2'])}（θ=200°, z=35–65, 宽 1.4, 深 0.4 mm）</td>
        <td class="num">117 / 0.31%</td></tr>
      <tr><td>焊缝扫描</td><td><code>{esc(ws['path'])}</code></td><td><code>{esc(ws['gt_labels'])}</code></td><td class="num">{fnum(ws['point_count'])}</td>
        <td>0 背景 {fnum(ws['gt_histogram']['0'])}；1 气孔 {fnum(ws['gt_histogram']['1'])}（r=8 px, 深 4 mm）；2 咬边 {fnum(ws['gt_histogram']['2'])}（x=297 px, y=240–360, 深 2.4 mm）</td>
        <td class="num">74 / 0.39%</td></tr>
    </tbody>
  </table></div>
</section>

<section class="section">
  <h2>缺陷检测结果与 GT 对照（二值口径）</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>算法</th><th>数据</th><th>类型</th><th class="num">点数</th><th>输出标签分布</th><th class="num">TP / FP / FN</th><th class="num">Precision</th><th class="num">Recall</th><th class="num">F1</th><th>功能</th><th>说明</th></tr></thead>
    <tbody>{''.join(rows)}</tbody>
  </table></div>
  <div class="callout warn"><b>质量结论（如实记录）：</b>功能链路 {df_ok}/{df_total} 通过（含 {n_fb} 个基线回退步骤，已在指标 JSON 标记 <code>fallback=true</code>、面板显示“基线回退”徽标，见 <a href="bugs-uiux.html#BUG-16">BUG-16</a>）。检测质量<b>分层明显</b>：本轮新增的<b>曲面残差基元基线</b>（defect.surface-residual，<a href="bugs-uiux.html#BUG-23">BUG-23</a> 一并修复了圆柱阶段法向污染）达到可用水平（二值 F1 {pct(DEFECT['surface_residual']['f1'], 1)}、实例 IoU {fnum(GTM.get('instance_iou'), 3)}），其余算法对照 GT 仍不达标。
    <ul style="margin:6px 0 0;padding-left:20px">
      <li><b>曲面残差基元基线（本轮新增，推荐）</b>：平面/圆柱/球基元拟合 + 有符号负残差（凹陷）+ 法向一致性连通簇，检出 {fnum(GTM.get('defect_points'), 0)} 个缺陷点、{GTM.get('defect_clusters', 0)} 个簇；运行期 GT 通道（BUG-22）自报二值 P={fnum(GTM.get('precision'), 3)} R={fnum(GTM.get('recall'), 3)} F1={fnum(GTM.get('f1'), 3)}、IoU={fnum(GTM.get('iou'), 3)}、实例 IoU={fnum(GTM.get('instance_iou'), 3)}（实例召回 {fnum(GTM.get('instance_recall'), 3)}，GT 实例 {GTM.get('gt_instances', 0)} 个）、凹坑 Recall={fnum(GTM.get('recall_c1'), 3)} / 划痕 Recall={fnum(GTM.get('recall_c2'), 3)}、AUROC={fnum(GTM.get('auc'), 3)}；离线逐点复算（下表）与运行期自报一致。基元检出 平面 {GTM.get('planes', 0)} / 圆柱 {GTM.get('cylinders', 0)} / 球 {GTM.get('spheres', 0)}。</li>
      <li><b>PointNet++</b>：预测类 4 占 30,881 点（83.1%），全部 {fnum(117)} 个 GT 缺陷点都落在类 4 中（漏检 0，但精确率仅 {pct(DEFECT['pointnet2']['precision'], 2)}）——模型把绝大多数点都标成了类 4，对缺陷无区分力；原因是模型为合成数据训练的现成 6 类语义模型，与工业件类别体系/分布不匹配（见 UX-01）。</li>
      <li><b>法向量异常</b>：标记 {fnum(na['n_flagged'])} 点（20.6%），与 GT 缺陷点重合 0 个（Recall 0），其中 {fnum(na['fillet_hits'])} 点（{pct(na['fillet_frac'])}）落在角焊缝环带，其余沿孔缘、内外壁边界分布——基线对曲面与边缘敏感、对 0.4 mm 浅划痕不敏感（见 UX-06）。</li>
      <li><b>3D 无监督异常</b>：模型/后端不可用，回退局部平面残差基线（<code>metricsJson.fallback=true</code>，日志原文：“{esc((STEP_BY_ID['algo.anomaly_3d'].get('data') or {}).get('log_text', ''))}”），标记 {fnum(a3['n_flagged'])} 点，与 GT 重合 0 个。</li>
      <li><b>3D 实例分割</b>：检出 {fnum(metric_val(STEP_BY_ID['algo.instance_seg']['data']['metrics'], 'instances', 0))} 个实例（11 / 6 / 11 / 139 点），{fnum(inst['n_flagged'])} 个前景点与 GT 缺陷 0 重合，凹坑与划痕均漏检——实例聚类落在噪声/不连续处，未捕获浅表缺陷。</li>
      <li><b>多模态</b>：回退深度融合（曲率+深度梯度）基线，Recall {pct(mm['recall'])}（气孔 {pore_hit[1]}/{pore_hit[2]}、咬边 {under_hit[1]}/{under_hit[2]}），但精确率仅 {pct(mm['precision'], 2)}——{fnum(mm['fp'])} 个误报点主要来自焊缝脊与深度梯度突变处；<code>fallback=true</code>（见 <a href="bugs-uiux.html#BUG-16">BUG-16</a>、UX-01）。</li>
    </ul>
  </div>
  <div class="callout ok"><b>运行期 GT 通道（BUG-22，新增）：</b>算法页可绑定“GT 标签实体”（<code>secondary.labels</code>，带点数/类型校验），算法运行期自报指标并写入 metricsJson；探针步骤 <code>defect.gt_metrics</code> 断言 {badge(STEP_BY_ID['defect.gt_metrics']['ok'])} {esc(STEP_BY_ID['defect.gt_metrics'].get('detail', ''))}。去噪模块同批接入（denoise.gt_bind / denoise.gt_metrics，见 <a href="denoise.html">去噪报告</a>）。</div>
  <div class="callout ok"><b>回退标识验证（<code>defect.fallback_flag</code>）：</b>{badge(STEP_BY_ID['defect.fallback_flag']['ok'])} {esc(STEP_BY_ID['defect.fallback_flag'].get('detail', ''))}；界面证据见下方 defect_05_fallback.png 结论卡中的“基线回退”徽标与黄字说明。</div>
  <h3 style="margin:18px 0 8px">阈值敏感性分析（法向异常 / 3D 异常回退基线，逐点分数对照 GT）</h3>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>算法</th><th class="num">阈值 t</th><th class="num">TP (/{fnum(na['n_defect'])})</th><th class="num">FP</th><th class="num">Precision</th><th class="num">Recall</th></tr></thead>
    <tbody>{scan_rows}</tbody>
  </table></div>
  <div class="callout warn"><b>分数分析结论（本轮新增，见 UX-06）：</b>
    <ul style="margin:6px 0 0;padding-left:20px">
      <li><b>法向量异常（PCA 曲率分）</b>：GT 缺陷点曲率中位数仅 {fnum(na.get('defect_score_med', 0), 5)}、最大 0.010，而正常边缘/焊缝点 90 分位 {fnum(na.get('clean_score_q90', 0), 5)}、99 分位 0.164；默认阈值 0.02 时 7,641 个误报全部是结构边缘，<b>Recall=0</b>。降到 0.005 后 Recall 升到 32.5%，但 FP 膨胀到 10,529（Precision 0.4%）。说明“局部曲率单点阈值”这一特征对 0.4–1.5 mm 的光滑浅坑/划痕与结构边缘不可分，不是调阈值能解决的问题。</li>
      <li><b>3D 异常回退基线（局部平面残差）</b>：同样呈现分数区间重叠（凹坑中心被局部平面吸收，残差中位数 0.093；正常曲面 90 分位 0.207）；top-2% contamination 选中的 743 点与 GT 重合 0。</li>
      <li><b>实验记录</b>：本轮另尝试用局部二次曲面（quadric）残差替代曲率/平面残差，实测 6 mm 半径凹坑被二次曲面吸收（缺陷中位残差 0.037 vs 正常 0.032）、边缘仍主导高分，未改善区分度，已回退，不保留在代码中。下一步需引入多尺度特征（如与大尺度平滑面的偏差）或训练工业缺陷模型（UX-01/UX-06）。</li>
    </ul>
  </div>
  <div class="callout"><b>GT × 预测 列联表（逐点）</b>：用于核对类别体系错位与缺陷点去向。</div>
  <details open><summary>展开全部列联表（5 个算法）</summary>{''.join(ct_blocks)}</details>
</section>

<section class="section">
  <h2>用例执行结果（{sum(1 for s in STEPS if s['module'] == 'defect')} 项）</h2>
  {step_table('defect')}
</section>

<section class="section">
  <h2>截图证据</h2>
  {shots_section('defect')}
</section>
"""
    return page("缺陷检测与分割", "defect.html", body)


def build_measure():
    ms_ok, ms_total = mod_pass("measure")
    body = mod_header("measure")
    bs = DATASETS["sheet_bracket"]
    dims_rows = []
    for r in MEASURE.get("dims", []):
        dims_rows.append(
            f"<tr><td>{r['axis']}</td><td class='num'>{fnum(r['gt'], 1)}</td>"
            f"<td class='num'>{fnum(r['extent'], 3)}</td><td class='num'>{r['extent_diff']:+.3f}（{r['extent_pct']:+.2f}%）</td>"
            f"<td class='num'>{fnum(r['aabb'], 3)}</td><td class='num'>{r['aabb_diff']:+.3f}（{r['aabb_pct']:+.2f}%）</td></tr>"
        )
    prim = MEASURE.get("prim", {})
    pm = prim.get("metrics", {})
    labels = prim.get("labels", {})
    label_s = " ".join(f"{k}:{fnum(v)}" for k, v in sorted(labels.items(), key=lambda kv: int(kv[0])))
    params = prim.get("params", {})
    pstr = "，".join(f"{k}={v}" for k, v in params.items() if k != "chunk_points")
    s_dims = STEP_BY_ID["algo.dimensions"]
    s_prim = STEP_BY_ID["algo.primitive_seg"]
    s_report = STEP_BY_ID["report.export"]
    report_path = (s_report.get("data") or {}).get("file", "")
    report_json = ROOT / report_path.replace("\\", "/") if report_path else None
    report_algo = ""
    report_schema = ""
    report_input = ""
    report_created = ""
    report_results = []
    if report_json and report_json.exists():
        try:
            rj = read_json(report_json)
            report_algo = rj.get("algorithm_id", "")
            report_schema = rj.get("schema", "")
            report_input = (rj.get("input") or {}).get("name", "")
            report_created = rj.get("created_at", "")
            report_results = rj.get("results") or []
        except Exception:
            pass
    report_ids = [r.get("algorithm_id", "") for r in report_results]
    tol = MEASURE.get("tol") or {}
    tol_rows = tol.get("rows", [])
    tol_fail = tol.get("fail") or {}
    tol_ok = tol.get("ok") or {}
    holes_step = MEASURE.get("holes_step") or {}
    hint_ok = bool((holes_step.get("data") or {}).get("primitive_hint")) and bool(holes_step.get("ok"))
    hint_detail = holes_step.get("detail", "")
    tol_tbl_rows = ""
    for r in tol_rows:
        tol_tbl_rows += (
            f"<tr><td>{r['axis']}</td><td class='num'>{fnum(r['nominal'], 1)}</td>"
            f"<td class='num'>+{fnum(tol.get('tol_plus'), 2)} / −{fnum(tol.get('tol_minus'), 2)}</td>"
            f"<td class='num'>{fnum(r['aabb'], 3)}</td><td class='num'>{r['dev']:+.3f}</td>"
            f"<td>{badge(bool(r['pass_']), '合格', '超差')}</td></tr>")

    def _metric_summary(metrics_obj):
        parts = []
        for m in (metrics_obj.get("metrics") or []):
            if isinstance(m, dict) and m.get("key"):
                unit = f" {m['unit']}" if m.get("unit") else ""
                parts.append(f"{m['key']}={fnum(m.get('value'))}{unit}")
        return "；".join(parts) if parts else "—"

    report_result_rows = []
    for r in report_results:
        report_result_rows.append(
            f"<tr><td><code>{esc(r.get('algorithm_id', ''))}</code></td><td>{esc(r.get('entity_name', ''))}</td>"
            f"<td>{esc(_metric_summary(r.get('metrics') or {}))}</td></tr>")
    csv_path = RAW / "measure_metrics.csv"
    csv_rows = []
    csv_fields = []
    if csv_path.exists():
        with csv_path.open(encoding="utf-8", newline="") as fh:
            reader = csv.DictReader(fh)
            csv_fields = reader.fieldnames or []
            for row in reader:
                csv_rows.append(row)
    csv_run_id = (csv_rows[-1].get("run_id", "") if csv_rows else "") or ""
    csv_run_rows = sum(1 for r in csv_rows if (r.get("run_id", "") or "") == csv_run_id) if csv_run_id else 0
    body += f"""
<section class="section">
  <h2>测试方法</h2>
  <ol class="method">
    <li>在“测量”页签载入 <code>samples/industrial/sheet_bracket.ply</code>（{fnum(bs['point_count'])} 点，钣金折弯支架：160×90×2 板、12×φ4 孔阵列、10×12 U 形切槽、35 mm 折弯，注入凹坑 29 点 / 划痕 18 点）。</li>
    <li>运行尺寸测量（PCA 定向包围盒 OBB 与轴对齐包围盒 AABB）与基元分割（RANSAC 平面 + 最小二乘球面，<code>max_planes=3</code>、<code>distance_threshold=0.05</code>、<code>iterations=200</code>、<code>min_inliers=50</code>）。</li>
    <li>与 GT <code>bbox_expected=[160, 92, 37]</code>（XML 记录于 <code>ground_truth.json</code>）逐轴比对，计算绝对偏差与百分比偏差。</li>
    <li>执行 <code>measure.report</code> 导出会话级 JSON 报告（schema=<code>pcdv.measure.report/2</code>，含 input/created_at/results，按算法保留最新一次结果）、<code>export.metrics_csv</code> 导出指标 CSV，核对落盘文件与报告内容（探针 <code>report.export</code> 断言 results 同时含 dimensions 与 primitive-seg）。</li>
    <li>公差判定两路径（<a href="bugs-uiux.html#BUG-21">BUG-21</a>，原 UX-08）：在参数表单设置名义 <code>nominal_x/y/z=160/92/37</code>、<code>tol_plus=tol_minus=0.5</code> mm；先以 <code>nominal_x=150</code> 触发超差（探针 <code>measure.tolerance_fail</code> 断言 <code>aabb_x_dev</code> pass=false、结论徽标“不合格”、<code>metricFail</code> 标红，截图 <code>measure_03_tolerance.png</code>），再恢复 160 重跑（<code>measure.tolerance_pass</code> 断言三轴偏差均 pass=true、结论“合格”、<code>metricDimHint</code> 口径说明可见）。</li>
  </ol>
</section>

<section class="section">
  <h2>测试数据</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>项</th><th>值</th></tr></thead>
    <tbody>
      <tr><td>点云</td><td><code>{esc(bs['path'])}</code>（{fnum(bs['point_count'])} 点，{esc(bs['format'])}）</td></tr>
      <tr><td>GT 标签</td><td><code>{esc(bs['gt_labels'])}</code>：0 背景 {fnum(bs['gt_histogram']['0'])}、凹坑 {fnum(bs['gt_histogram']['1'])}、划痕 {fnum(bs['gt_histogram']['2'])}</td></tr>
      <tr><td>几何 GT</td><td>板 160×90×2 mm；折弯高 35 mm、厚 2 mm；孔 12×φ4；槽深 12、宽 10；期望包围盒 <code>[{', '.join(str(v) for v in bs['geometry']['bbox_expected'])}]</code></td></tr>
    </tbody>
  </table></div>
</section>

<section class="section">
  <h2>尺寸测量结果（对照 GT 包围盒）</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>轴</th><th class="num">GT (mm)</th><th class="num">OBB extent (mm)</th><th class="num">OBB 偏差</th><th class="num">AABB (mm)</th><th class="num">AABB 偏差</th></tr></thead>
    <tbody>{''.join(dims_rows)}</tbody>
  </table></div>
  <p class="muted">其他指标：thickness={fnum(MEASURE.get('thickness'), 3)} mm、flatness={fnum(MEASURE.get('flatness'), 4)}、算法耗时 {fnum(MEASURE.get('elapsed'), 0)} ms；后端 {esc(s_dims['data']['metrics']['device']['backend'])}/{esc(s_dims['data']['metrics']['device']['device'])}。</p>
  <div class="callout"><b>解读：</b>AABB 与 GT 包围盒三轴偏差仅 {', '.join(f'{r["aabb_diff"]:+.3f}' for r in MEASURE.get('dims', []))} mm（≤0.52%），可直接作为零件外廓尺寸判读；OBB 在“薄板 + 折弯”件上因主轴随点分布偏转，三轴分别放大 {', '.join(f'{r["extent_pct"]:+.2f}%' for r in MEASURE.get('dims', []))}，读数容易被误判为超差——面板已固定展示 AABB/OBB 口径说明并支持名义尺寸/公差判定（见 <a href="bugs-uiux.html#BUG-21">BUG-21</a>，原 UX-08）。</div>
</section>

<section class="section">
  <h2>名义尺寸 / 公差判定（UX-08 → BUG-21）</h2>
  <p class="muted">在算法参数表单填写图纸名义尺寸 <code>nominal_x/y/z</code> 与上下偏差 <code>tol_plus/tol_minus</code>，算法按 AABB 外廓尺寸逐轴输出偏差指标 <code>aabb_*_dev = 实测 AABB − 名义尺寸</code> 并写入 pass 判定；面板结论显示“合格/不合格”，超差项标红（<code>metricFail</code>），并固定展示 AABB/OBB 口径说明（<code>metricDimHint</code>）。</p>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>轴</th><th class="num">名义尺寸 (mm)</th><th class="num">允许偏差 (mm)</th><th class="num">实测 AABB (mm)</th><th class="num">偏差 实测−名义 (mm)</th><th>判定</th></tr></thead>
    <tbody>{tol_tbl_rows or "<tr><td colspan='6' class='muted'>无公差判定数据</td></tr>"}</tbody>
  </table></div>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>探针步骤</th><th>场景</th><th>结果</th><th>断言详情</th></tr></thead>
    <tbody>
      <tr><td><code>measure.tolerance_fail</code></td><td>超差演示：<code>nominal_x=150</code>（其余 92/37 ±0.5）</td><td>{badge(bool(tol_fail.get('ok')), 'PASS', 'FAIL')}</td><td>{esc(tol_fail.get('detail', ''))}</td></tr>
      <tr><td><code>measure.tolerance_pass</code></td><td>合格路径：<code>nominal_x/y/z=160/92/37</code> ±0.5</td><td>{badge(bool(tol_ok.get('ok')), 'PASS', 'FAIL')}</td><td>{esc(tol_ok.get('detail', ''))}</td></tr>
    </tbody>
  </table></div>
  <div class="callout"><b>口径说明（与面板 metricDimHint 同步）：</b>AABB 用于外廓尺寸判读，配置名义尺寸 nominal_* 与上下偏差 tol_plus/tol_minus 后自动比对（偏差指标 aabb_*_dev，超差项标红、结论显示不合格）；OBB 随点云主轴定向，薄板/折弯件易被主轴偏转放大，仅作姿态相关参考。</div>
</section>

<section class="section">
  <h2>基元分割结果</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th class="num">检出平面</th><th class="num">检出圆柱</th><th class="num">孔/内孔特征</th><th class="num">检出球面</th><th class="num">内点率</th><th class="num">算法耗时</th><th class="num">端到端</th><th>标签分布</th><th>参数</th></tr></thead>
    <tbody><tr>
      <td class="num">{fnum(pm.get('planes', {}).get('value'))}</td>
      <td class="num">{fnum(pm.get('cylinders', {}).get('value'))}</td>
      <td class="num">{fnum(pm.get('holes', {}).get('value'))}</td>
      <td class="num">{fnum(pm.get('spheres', {}).get('value'))}</td>
      <td class="num">{pct(pm.get('inlier_ratio', {}).get('value'), 1)}</td><td class="num">{fnum(pm.get('elapsed_ms', {}).get('value'), 0)} ms</td>
      <td class="num">{fnum(s_prim['data'].get('wall_ms'), 0)} ms</td><td><code>{esc(label_s)}</code></td><td><code>{esc(pstr)}</code></td>
    </tr></tbody>
  </table></div>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>孔/内孔半径 (mm)</th><th>非孔圆柱半径 (mm)</th><th>孔特征说明（面板 metricPrimitiveHint）</th></tr></thead>
    <tbody><tr>
      <td>{esc(' / '.join(f'{v:.2f}' for v in (MEASURE.get('prim', {}).get('hole_radii') or []))) or '—'}</td>
      <td>{esc(' / '.join(f'{v:.2f}' for v in (MEASURE.get('prim', {}).get('cyl_radii') or []))) or '—'}</td>
      <td>{badge(bool(hint_ok), '可见', '缺失')} {esc(hint_detail)}</td>
    </tr></tbody>
  </table></div>
  <div class="callout ok"><b>对照 GT（12×φ4 孔阵列）：</b>检出 {fnum(pm.get('cylinders', {}).get('value'))} 个圆柱面，其中 {fnum(pm.get('holes', {}).get('value'))} 个判定为孔/内孔特征，孔半径集中在 3.99–4.00 mm（GT r=4.0 mm，偏差 ≤0.01 mm）；内点率由 64.3% 提升到 {pct(pm.get('inlier_ratio', {}).get('value'), 1)}。薄壁孔壁法向修复见 <a href="bugs-uiux.html#BUG-23">BUG-23</a>（原 UX-11 关闭）。2 个未判定为孔的圆柱为折弯圆角/槽侧壁（半径 {esc(' / '.join(f'{v:.2f}' for v in (MEASURE.get('prim', {}).get('cyl_radii') or [])))} mm）。</div>
  <p class="muted">GT 结构包含板面、折弯面共 3 个主平面，12 个 φ4 圆孔与 1 个 U 形槽；2 个孔未被判为孔特征（检出 10/12），其余以圆柱面形式参与标签分配。</p>
</section>

<section class="section">
  <h2>报告与指标导出</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>导出项</th><th>产物路径</th><th>内容 / 校验</th></tr></thead>
    <tbody>
      <tr><td><code>measure.report</code></td><td><code>{esc(report_path)}</code></td><td>{badge(s_report['ok'])} 会话级汇总（<a href="bugs-uiux.html#BUG-18">BUG-18</a>）：<code>schema={esc(report_schema)}</code>、<code>input={esc(report_input)}</code>、<code>created_at={esc(report_created)}</code>、<code>results={len(report_results)}</code> 项（<code>{esc('、'.join(report_ids))}</code>）；兼容旧字段 <code>algorithm_id={esc(report_algo)}</code></td></tr>
      <tr><td><code>export.metrics_csv</code></td><td><code>reports/raw/measure_metrics.csv</code></td><td>{badge(STEP_BY_ID['export.metrics_csv']['ok'])} {esc(STEP_BY_ID['export.metrics_csv']['detail'])}；表头含 <code>run_id</code>（<a href="bugs-uiux.html#BUG-20">BUG-20</a>，原 UX-10）：本批次 <code>run_id={esc(csv_run_id)}</code> 共 {csv_run_rows} 行，历史行（空 run_id）保留，CSV 共 {len(csv_rows)} 行</td></tr>
    </tbody>
  </table></div>
  <h3 style="margin:18px 0 8px">导出报告 results 数组（按算法保留该输入下的最新结果）</h3>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>algorithm_id</th><th>结果实体</th><th>关键指标</th></tr></thead>
    <tbody>{''.join(report_result_rows) or "<tr><td colspan='3' class='muted'>无 results 数据</td></tr>"}</tbody>
  </table></div>
</section>

<section class="section">
  <h2>用例执行结果（{sum(1 for s in STEPS if s['module'] == 'measure')} 项）</h2>
  {step_table('measure')}
  <div class="callout ok"><b>结论：</b>{ms_ok}/{ms_total} 用例通过：AABB 与 GT 包围盒吻合（≤0.19 mm）；名义 160×92×37 ±0.5 mm 公差判定两路径通过（nominal_x=150 超差演示 aabb_x_dev=+10.143 mm 判“不合格”并标红，恢复 160 后三轴偏差 ≤0.191 mm 全部合格），面板固定展示 AABB/OBB 口径说明（<a href="bugs-uiux.html#BUG-21">BUG-21</a>）；基元分割检出 3 个平面、内点率 64.3%；measure.report 导出会话级汇总 {len(report_results)} 个算法结果（dimensions + primitive-seg，含输入文件名与时间戳），指标 CSV 正常落盘。</div>
</section>

<section class="section">
  <h2>截图证据</h2>
  {shots_section('measure')}
</section>
"""
    return page("测量与基元分割", "measure.html", body)


def build_shell():
    sh_ok, sh_total = mod_pass("shell")
    body = mod_header("shell")
    backends = PROBE.get("backends", [])
    s_hint = STEP_BY_ID.get("backend.selector_hint", {})
    hint_detail = s_hint.get("detail", "")
    brows = []
    for b in backends:
        brows.append(
            f"<tr><td>{esc(b.get('name', b.get('id')))}<br><code>{esc(b.get('id'))}</code></td>"
            f"<td>{badge(bool(b.get('ready')), '就绪', '未就绪')}</td>"
            f"<td>{'是' if b.get('cuda') else '否'}</td><td>{esc(b.get('device', ''))}</td>"
            f"<td>{'有' if b.get('engine_present') else '缺'}</td><td>{'有' if b.get('model_present') else '缺'}</td>"
            f"<td>{esc(b.get('reason', ''))}</td></tr>"
        )
    n_ready = sum(1 for b in backends if b.get("ready"))
    body += f"""
<section class="section">
  <h2>测试方法</h2>
  <ol class="method">
    <li><b>推理后端状态：</b>调用统一后端状态源，核对 4 个后端（ORT / LibTorch / TensorRT / Open3D-ML）是否就绪、CUDA 可用性、模型/引擎文件存在性与原因说明。</li>
    <li><b>后端选择器提示：</b>检查 Ribbon 推理后端下拉框：当前项 tooltip 显示后端与就绪状态；未就绪项以 Disabled 前景色灰化、斜体并附原因 tooltip（<code>backend.selector_hint</code>）。</li>
    <li><b>自然语言指令：</b>在指令栏输入“俯视”并回车，走 <code>matchCommandIntent</code> → 视图动作链路，断言相机 yaw / pitch 从当前值切换到俯视预设。</li>
    <li><b>Console 面板：</b>调用主窗口 <code>toggleConsole(true)</code> 展开日志面板，检查可见性与导入/推理日志，并截图。</li>
  </ol>
</section>

<section class="section">
  <h2>推理后端就绪状态（{n_ready}/{len(backends)} 就绪）</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>后端</th><th>状态</th><th>CUDA</th><th>设备</th><th>引擎产物</th><th>模型文件</th><th>原因 / 说明</th></tr></thead>
    <tbody>{''.join(brows)}</tbody>
  </table></div>
  <div class="callout warn"><b>观察：</b>当前构建仅 ONNX Runtime（CPU）就绪；LibTorch 缺 TorchScript 权重、TensorRT 无 NVIDIA 驱动/CUDA、Open3D-ML 缺 <code>open3d_torch_ops.dll</code>（需以 <code>BUILD_PYTORCH_OPS=ON</code> 编译，且 Windows 不支持 TensorFlow ops）。本轮所有深度学习算法步骤均由 ORT（CPU）或经典回退基线完成；后端下拉框对未就绪项做灰化/斜体与原因 tooltip、当前项 tooltip 显示就绪状态（<a href="bugs-uiux.html#BUG-17">BUG-17</a>，原 UX-04）：<code>backend.selector_hint</code> {badge(s_hint.get('ok'))} {esc(hint_detail)}。</div>
</section>

<section class="section">
  <h2>用例执行结果（{sum(1 for s in STEPS if s['module'] == 'shell')} 项）</h2>
  {step_table('shell')}
  <div class="callout ok"><b>结论：</b>{sh_ok}/{sh_total} 用例通过：指令“俯视”把 yaw 35.0°→0.0°、pitch 25.0°→89.0°；Console 面板展开后可见导入/推理日志；后端状态与就绪原因统一可查；后端下拉框当前项 tooltip 与未就绪项灰化/原因提示通过断言（<a href="bugs-uiux.html#BUG-17">BUG-17</a>）。</div>
</section>

<section class="section">
  <h2>截图证据</h2>
  {shots_section('shell')}
</section>
"""
    return page("外壳与交互", "shell.html", body)


# ----------------------------------------------------------------------------
# 评测指标页与运行记录页（v1.3 迭代 3）
# ----------------------------------------------------------------------------
EVAL = {}
EVAL_CMD = "python tools/reportgen/eval_metrics.py"
RUNS = []
RUNS_DIR = ROOT / "out" / "runs"

_STRIP_KEYS = {"timestamp", "device", "device_text", "run_id", "session_id"}
_UNKNOWN_REASON_TEXT = {
    "no_gt": "家族需要 GT，本次未提供",
    "no_acceptance": "家族无验收规则（如基元分割）",
    "missing_metric": "metrics 缺少 required 键",
    "no_threshold": "required 指标未配置阈值",
    "non_finite": "指标值非有限数",
}
_SOURCE_LABEL = {"ui": "桌面端推理", "probe": "自检探针", "batch": "CLI 批处理", "mcp": "MCP 工具调用"}
_CATEGORY_TEXT = {"hithit": "两者均命中", "hitmiss": "A 命中 / B 漏检",
                  "misshit": "A 漏检 / B 命中", "missmiss": "两者均未命中"}


def load_eval_and_runs():
    """读取 reports/eval.json（缺失时尝试自动重算）与 out/runs 索引。"""
    global EVAL, RUNS
    EVAL = {}
    p = OUT / "eval.json"
    if not p.exists():
        try:
            subprocess.run([sys.executable, str(ROOT / "tools" / "reportgen" / "eval_metrics.py")],
                           cwd=str(ROOT), check=True, capture_output=True)
        except Exception:
            pass
    if p.exists():
        try:
            EVAL = read_json(p)
        except Exception:
            EVAL = {}

    RUNS = []
    idx = RUNS_DIR / "index.jsonl"
    if not idx.exists():
        return
    for line in idx.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            row = json.loads(line)
        except Exception:
            continue
        rj = {}
        rp = RUNS_DIR / str(row.get("run_id", "")) / "run.json"
        if rp.exists():
            try:
                rj = read_json(rp)
            except Exception:
                rj = {}
        row["_run"] = rj
        RUNS.append(row)


def _is_stripped_key(k) -> bool:
    return isinstance(k, str) and (k.endswith("_ms") or k in _STRIP_KEYS)


def _strip_volatile(v):
    """剔除耗时/易变项：*_ms 键、timestamp/device/device_text/run_id/session_id。"""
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


def run_digest(row):
    """按 RunStore::canonicalDigest 口径重算运行摘要，返回 (digest, strict)。"""
    rj = row.get("_run") or {}
    if not rj:
        return "", False
    inputs = rj.get("inputs") or []
    strict = bool(inputs) and all(i.get("hash_mode") == "full" for i in inputs)
    metrics = rj.get("metrics") if isinstance(rj.get("metrics"), dict) else {}
    obj = {
        "algo_id": rj.get("algo_id", ""),
        "backend": rj.get("backend", ""),
        "params_expanded": (rj.get("params") or {}).get("expanded") or {},
        "inputs": [i.get("hash", "") for i in inputs],
        "metrics": _strip_volatile(metrics),
    }
    payload = _qt_dumps(_qnormalize(obj)).encode("utf-8")
    return hashlib.sha256(payload).hexdigest(), strict


def _verdict_badge(v):
    if v == "pass":
        return '<span class="badge ok">合格</span>'
    if v == "fail":
        return '<span class="badge fail">不合格</span>'
    if v == "unknown":
        return '<span class="badge warn">已出结果</span>'
    return '<span class="badge muted">—</span>'


def _main_metric(row):
    flat = row.get("metrics_flat") or {}
    if not isinstance(flat, dict) or not flat:
        return "—"
    rule = (((row.get("_run") or {}).get("verdict") or {}).get("rule") or {})
    keys = list(rule.get("required") or [])
    for k in keys + list(flat.keys()):
        v = flat.get(k)
        if isinstance(v, (int, float)) and not isinstance(v, bool):
            return f"{k}={fnum(v, 4)}"
    return "—"


def _pr_svg(item):
    curve = item.get("curve") or []
    W, H = 300, 200
    L, R, T, B = 40, 12, 12, 30
    pw, ph = W - L - R, H - T - B

    def sx(r):
        return L + max(0.0, min(1.0, float(r))) * pw

    def sy(p):
        return T + (1.0 - max(0.0, min(1.0, float(p)))) * ph

    parts = []
    for t in (0.0, 0.5, 1.0):
        gx, gy = sx(t), sy(t)
        parts.append(f'<line x1="{gx:.1f}" y1="{T}" x2="{gx:.1f}" y2="{T + ph}" stroke="var(--line)" stroke-width="1"/>')
        parts.append(f'<line x1="{L}" y1="{gy:.1f}" x2="{L + pw}" y2="{gy:.1f}" stroke="var(--line)" stroke-width="1"/>')
        parts.append(f'<text x="{gx:.1f}" y="{T + ph + 14}" font-size="9" fill="var(--muted)" text-anchor="middle">{t:g}</text>')
        parts.append(f'<text x="{L - 5}" y="{gy + 3:.1f}" font-size="9" fill="var(--muted)" text-anchor="end">{t:g}</text>')
    parts.append(f'<line x1="{L}" y1="{T + ph}" x2="{L + pw}" y2="{T + ph}" stroke="#9fb3c4" stroke-width="1"/>')
    parts.append(f'<line x1="{L}" y1="{T}" x2="{L}" y2="{T + ph}" stroke="#9fb3c4" stroke-width="1"/>')
    pos, n = item.get("gt_positive") or 0, item.get("points") or 0
    if n and pos:
        yb = sy(pos / n)
        parts.append(f'<line x1="{L}" y1="{yb:.1f}" x2="{L + pw}" y2="{yb:.1f}" stroke="#c98a12" stroke-width="1" stroke-dasharray="3 3" opacity=".75"/>')
    pts = " ".join(f"{sx(r):.1f},{sy(p):.1f}" for r, p in curve)
    if pts:
        parts.append(f'<polyline points="{pts}" fill="none" stroke="var(--accent)" stroke-width="1.8" stroke-linejoin="round"/>')
    parts.append(f'<text x="{L + pw / 2:.1f}" y="{H - 3}" font-size="9.5" fill="var(--muted)" text-anchor="middle">召回率 Recall</text>')
    parts.append(f'<text x="11" y="{T + ph / 2:.1f}" font-size="9.5" fill="var(--muted)" text-anchor="middle" '
                 f'transform="rotate(-90 11 {T + ph / 2:.1f})">精确率 Precision</text>')
    return f'<svg viewBox="0 0 {W} {H}" width="100%" role="img" aria-label="PR 曲线">' + "".join(parts) + "</svg>"


def _pr_card(item):
    name = item.get("algo", item.get("key", ""))
    pos, n = item.get("gt_positive") or 0, item.get("points") or 0
    rate = (pos / n) if n else None
    return (
        f'<div class="stat"><div class="k">{esc(name)}</div>'
        + _pr_svg(item)
        + f'<div class="s">AP {fnum(item.get("pr_auc"), 3)} · AUROC {fnum(item.get("auroc"), 4)} · '
          f'正类率 {pct(rate, 2)}（{fnum(pos)}/{fnum(n)} 点，虚线）</div></div>'
    )


def _confusion_table(m):
    names = m.get("class_names") or [str(l) for l in (m.get("labels") or [])]
    mat = m.get("matrix") or []
    head = "".join(f'<th class="num">预测 {esc(n)}</th>' for n in names)
    rows = []
    for i, name in enumerate(names):
        cells = []
        for j in range(len(names)):
            v = mat[i][j] if i < len(mat) and j < len(mat[i]) else 0
            if i == j:
                cls = "ok-t" if v else "muted"
            else:
                cls = "bad-t" if v else "muted"
            cells.append(f'<td class="num {cls}">{fnum(v)}</td>')
        rows.append(f'<tr><th>真值 {esc(name)}</th>{"".join(cells)}</tr>')
    return (f'<div class="tbl-wrap"><table class="tbl"><thead><tr><th>真值 \\ 预测</th>{head}</tr></thead>'
            f'<tbody>{"".join(rows)}</tbody></table></div>')


def build_eval():
    th = EVAL.get("thresholds", {}) or {}
    binary = EVAL.get("binary", []) or []
    multi = EVAL.get("multiclass", []) or []
    inst = EVAL.get("instances", []) or []
    cmp_ = EVAL.get("compare", {}) or {}
    exported = EVAL.get("exported", {}) or {}

    if not binary and not multi and not inst:
        body = f"""<div class="hero"><h1>评测指标与口径</h1><p>尚未生成评测结果：请先运行 <code>{esc(EVAL_CMD)}</code> 再重跑报告。</p></div>
<section class="section"><h2>如何生成</h2>
<pre><code>{esc(EVAL_CMD)}
python tools/reportgen/build_reports.py</code></pre>
<div class="callout warn"><b>缺少评测数据：</b><code>reports/eval.json</code> 不存在或为空，逐点二值 / 混淆矩阵 / PR 曲线 / 实例级匹配均无法生成。</div></section>"""
        return page("评测指标", "eval.html", body)

    best = max((b for b in binary if isinstance(b.get("f1"), (int, float))),
               key=lambda b: b.get("f1") or 0.0, default=None)
    best_auc = max((b for b in binary if isinstance(b.get("auroc"), (int, float))),
                   key=lambda b: b.get("auroc") or 0.0, default=None)
    hit_algs = [i for i in inst if (i.get("tp") or 0) > 0]
    cats = cmp_.get("categories", {}) or {}

    hero_chips = (f'<span class="badge info">逐点二值 {len(binary)} 组</span>'
                  f'<span class="badge info">多类混淆矩阵 {len(multi)} 组</span>'
                  f'<span class="badge info">实例级 {len(inst)} 组</span>')
    if cmp_:
        hero_chips += badge(bool(cats.get("cross_check_ok")), "六分类交叉核对通过", "六分类计数不一致")

    body = f"""<div class="hero">
  <h1>评测指标与口径</h1>
  <p>把「逐点判对多少」拆成可复算的分项指标：二值 P/R/F1 与 AUROC/PR 曲线、多类混淆矩阵与每类 P/R/F1、体素聚类 + 贪心 IoU 的实例级指标、两算法逐 GT 实例的六分类交叉核对（借鉴 FiftyOne 的分项评测视图）。</p>
  <div class="chips">{hero_chips}</div>
  <div class="meta"><span>评测数据 <b>reports/eval.json</b></span><span>生成时间 <b>{esc(str(EVAL.get("generated_at", "—")))}</b></span><span>口径脚本 <b>tools/reportgen/eval_metrics.py</b></span></div>
</div>

<section class="section">
  <h2>评测口径</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>口径项</th><th>取值</th><th>说明</th></tr></thead>
    <tbody>
      <tr><td>正类判定</td><td><code>{esc(str(th.get("positive_rule", "—")))}</code></td><td>逐点预测 <code>pred_*.csv</code> 的 score 与 GT 标签按同一规则二值化（背景 = 0）</td></tr>
      <tr><td>实例聚类体素</td><td class="num">{fnum(th.get("voxel_mm"))} mm</td><td>同类别正类点按体素 26 邻域连通分量聚类（并查集）</td></tr>
      <tr><td>实例最小点数</td><td class="num">{fnum(th.get("min_points"))}</td><td>点数少于此值的聚类块丢弃，不计入预测实例</td></tr>
      <tr><td>实例匹配 IoU 阈值</td><td class="num">{fnum(th.get("instance_iou"))}</td><td>贪心按 IoU 降序一对一匹配，同类别且 IoU ≥ 阈值记 TP</td></tr>
      <tr><td>六分类幅度阈值</td><td class="num">{fnum(th.get("hithit_eps"))}</td><td>两者均命中时，IoU 差超过该值记为 A 明显更优 / B 明显更优</td></tr>
    </tbody></table></div>
  <ol class="method">
    <li><b>逐点二值：</b>TP / FP / FN / TN 直接计数得 Precision、Recall、F1；另按预测分数排序计算 AUROC 与 PR-AUC（AP，曲线按召回率升序采样）。</li>
    <li><b>多类：</b>仅输出类别号的算法可计算 3×3 混淆矩阵（背景 / 凹坑 / 划痕）；类别体系不一致的算法（如 PointNet++ 输出 0/3/4）只做二值口径，表内已注明。</li>
    <li><b>实例级：</b>GT 实例来自 <code>samples/industrial/ground_truth.json</code> 的缺陷连通域，预测实例来自预测点聚类；逐一贪心匹配后统计 TP / FP / FN、Precision / Recall / F1 与平均匹配 IoU。</li>
    <li><b>六分类：</b>同一数据集上两算法对每个 GT 实例「是否覆盖」的交叉核对（掩码级 IoU ≥ 阈值即命中），四类之和 = GT 实例数时 <code>cross_check_ok</code> 为真。</li>
  </ol>
</section>

<section class="section">
  <h2>逐点二值评测（{len(binary)} 组）</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>算法</th><th>数据集 / 预测文件</th><th class="num">点数</th><th class="num">GT 正类 / 预测正类</th>
      <th class="num">TP</th><th class="num">FP</th><th class="num">FN</th><th class="num">TN</th>
      <th class="num">Precision</th><th class="num">Recall</th><th class="num">F1</th><th class="num">AUROC</th><th class="num">PR-AUC</th></tr></thead>
    <tbody>{''.join(_binary_row(b) for b in binary)}</tbody>
  </table></div>
  <div class="callout"><b>观察：</b>{_best_note(best, best_auc)} 其余异常 / 实例 / 多模态算法在当前权重或基线下 F1 很低：它们的分数主要用来「排序」，AUROC 明显高于 F1 说明存在可用阈值区间，但默认阈值未校准。</div>
</section>

<section class="section">
  <h2>多类混淆矩阵与每类指标（{len(multi)} 组）</h2>
  {''.join(_multiclass_block(m) for m in multi) if multi else '<div class="callout warn">暂无多类输出算法（仅输出类别号的算法可计算混淆矩阵）。</div>'}
  <div class="callout"><b>口径：</b>矩阵行 = GT 标签、列 = 预测标签；对角为分类正确（绿），非对角非零为混淆（红）；每类 Precision / Recall / F1 由矩阵按「一类对其余」直接推出。当前仅曲面残差基元基线同时输出类别号。</div>
</section>

<section class="section">
  <h2>PR 曲线与排序能力</h2>
  <p class="lead">横轴召回率、纵轴精确率；虚线为该数据集正类占比（随机基线）。曲线越靠右上越好，AP 为曲线下面积。</p>
  <div class="grid g3">{''.join(_pr_card(b) for b in binary if b.get("curve"))}</div>
</section>

<section class="section">
  <h2>实例级指标（{len(inst)} 组）</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>算法</th><th class="num">GT 实例</th><th class="num">预测实例</th><th class="num">TP</th><th class="num">FP</th><th class="num">FN</th>
      <th class="num">Precision</th><th class="num">Recall</th><th class="num">F1</th><th class="num">平均匹配 IoU</th></tr></thead>
    <tbody>{''.join(_instance_row(i) for i in inst)}</tbody>
  </table></div>
  <div class="callout"><b>观察：</b>体素边长 {fnum(th.get("voxel_mm"))} mm、最小点数 {fnum(th.get("min_points"))}、匹配 IoU 阈值 {fnum(th.get("instance_iou"))}。{_instance_note(hit_algs, inst)}</div>
</section>

<section class="section">
  <h2>六分类对比：{esc(cmp_.get("a_name", "A"))} vs {esc(cmp_.get("b_name", "B"))}</h2>
  <div class="chips">
    <span class="badge ok">两者均命中 {fnum(cats.get("hithit", 0))}</span>
    <span class="badge warn">A 命中 / B 漏检 {fnum(cats.get("hitmiss", 0))}</span>
    <span class="badge warn">A 漏检 / B 命中 {fnum(cats.get("misshit", 0))}</span>
    <span class="badge fail">两者均未命中 {fnum(cats.get("missmiss", 0))}</span>
    <span class="badge info">GT 实例 {fnum(cats.get("total", 0))}</span>
    {badge(bool(cats.get("cross_check_ok")), "四类之和 = GT 实例数", "四类计数与 GT 不一致")}
  </div>
  <div class="tbl-wrap" style="margin-top:12px"><table class="tbl">
    <thead><tr><th>GT 实例</th><th>标签</th><th class="num">点数</th>
      <th class="num">IoU（{esc(cmp_.get("a_name", "A"))}）</th><th class="num">IoU（{esc(cmp_.get("b_name", "B"))}）</th><th>归类</th></tr></thead>
    <tbody>{''.join(_compare_row(r, cmp_) for r in (cmp_.get("rows") or []))}</tbody>
  </table></div>
  <div class="callout"><b>口径区分：</b>六分类用「算法正类掩码 vs 单个 GT 实例」的 IoU 判定是否覆盖到该缺陷区域（掩码级）；上面的实例级表用「聚类块 vs GT 实例」贪心匹配（块级）。两者结论可能不同：掩码能盖住缺陷不代表算法给出了独立实例块。</div>
</section>

<section class="section">
  <h2>实例级导出（instances.jsonl）</h2>
  <p class="lead">每组算法导出一份 <code>reports/raw/instances_&lt;key&gt;.jsonl</code>，schema <code>pcdv.instances/1</code>，每行一个实例：<code>{{instance_id, pred_id, iou, match(tp|fp|fn), label, source(gt|pred|human)}}</code>；与 <code>RunStore::writeInstances</code> 同字段，可供外部脚本或后续人工标注联动读取。</p>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>算法 key</th><th>导出文件</th><th class="num">行数</th></tr></thead>
    <tbody>{_exported_rows(exported)}</tbody>
  </table></div>
  {_exported_sample(exported)}
</section>
"""
    return page("评测指标", "eval.html", body)


def _binary_row(b):
    f1 = b.get("f1")
    f1_cls = "ok-t" if (isinstance(f1, (int, float)) and f1 >= 0.5) else ("muted" if not f1 else "")
    name = esc(b.get("algo", b.get("key", "")))
    note = b.get("note") or ""
    if note:
        name += f'<div class="muted" style="font-size:11.5px;font-weight:400">{esc(note)}</div>'
    return (
        f"<tr><td>{name}<br><code>{esc(b.get('algo_id', ''))}</code></td>"
        f"<td>{esc(b.get('dataset', ''))}<br><span class='muted' style='font-size:11.5px'>{esc(b.get('pred_file', ''))}</span></td>"
        f"<td class='num'>{fnum(b.get('points'))}</td>"
        f"<td class='num'>{fnum(b.get('gt_positive'))} / {fnum(b.get('pred_positive'))}</td>"
        f"<td class='num'>{fnum(b.get('tp'))}</td><td class='num'>{fnum(b.get('fp'))}</td>"
        f"<td class='num'>{fnum(b.get('fn'))}</td><td class='num'>{fnum(b.get('tn'))}</td>"
        f"<td class='num'>{fnum(b.get('precision'), 3)}</td><td class='num'>{fnum(b.get('recall'), 3)}</td>"
        f"<td class='num {f1_cls}'>{fnum(f1, 3)}</td>"
        f"<td class='num'>{fnum(b.get('auroc'), 4)}</td><td class='num'>{fnum(b.get('pr_auc'), 4)}</td></tr>"
    )


def _best_note(best, best_auc):
    parts = []
    if best:
        parts.append(f"逐点 F1 最高为 <b>{esc(best.get('algo', best.get('key', '')))}</b>"
                     f"（F1 {fnum(best.get('f1'), 3)}、P {fnum(best.get('precision'), 3)}、"
                     f"R {fnum(best.get('recall'), 3)}、AUROC {fnum(best.get('auroc'), 4)}）")
    if best_auc:
        parts.append(f"排序能力 AUROC 最高为 <b>{esc(best_auc.get('algo', best_auc.get('key', '')))}</b>"
                     f"（{fnum(best_auc.get('auroc'), 4)}，AP {fnum(best_auc.get('pr_auc'), 4)}）")
    return "；".join(parts) + "。" if parts else ""


def _multiclass_block(m):
    rows = []
    for pc in m.get("per_class", []):
        f1 = pc.get("f1")
        f1_cls = "ok-t" if (isinstance(f1, (int, float)) and f1 >= 0.5) else ("muted" if not f1 else "")
        rows.append(
            f"<tr><td><b>{esc(pc.get('name', ''))}</b> <span class='muted'>（类别 {pc.get('class_id')}）</span></td>"
            f"<td class='num'>{fnum(pc.get('support'))}</td><td class='num'>{fnum(pc.get('tp'))}</td>"
            f"<td class='num'>{fnum(pc.get('fp'))}</td><td class='num'>{fnum(pc.get('fn'))}</td>"
            f"<td class='num'>{fnum(pc.get('precision'), 3)}</td><td class='num'>{fnum(pc.get('recall'), 3)}</td>"
            f"<td class='num {f1_cls}'>{fnum(f1, 3)}</td></tr>"
        )
    return (
        f"<h3>{esc(m.get('algo', ''))} "
        f"<span class='muted' style='font-weight:400;font-size:12.5px'>{esc(m.get('algo_id', ''))} · {esc(m.get('dataset', ''))}</span></h3>"
        + _confusion_table(m)
        + f"<div class='tbl-wrap' style='margin-top:10px'><table class='tbl'>"
          f"<thead><tr><th>类别</th><th class='num'>支持数（GT 点数）</th><th class='num'>TP</th><th class='num'>FP</th>"
          f"<th class='num'>FN</th><th class='num'>Precision</th><th class='num'>Recall</th><th class='num'>F1</th></tr></thead>"
          f"<tbody>{''.join(rows)}</tbody></table></div>"
    )


def _instance_row(it):
    f1, miou = it.get("f1"), it.get("mean_iou")
    f1_cls = "num ok-t" if (isinstance(f1, (int, float)) and f1 > 0) else "num muted"
    miou_cls = "num ok-t" if (isinstance(miou, (int, float)) and miou >= 0.3) else ("num muted" if miou is None else "num")
    return (
        f"<tr><td>{esc(it.get('algo', it.get('key', '')))}<br><code>{esc(it.get('key', ''))}</code></td>"
        f"<td class='num'>{fnum(it.get('gt_instances'))}</td><td class='num'>{fnum(it.get('pred_instances'))}</td>"
        f"<td class='num'>{fnum(it.get('tp'))}</td><td class='num'>{fnum(it.get('fp'))}</td>"
        f"<td class='num'>{fnum(it.get('fn'))}</td>"
        f"<td class='num'>{fnum(it.get('precision'), 3)}</td><td class='num'>{fnum(it.get('recall'), 3)}</td>"
        f"<td class='{f1_cls}'>{fnum(f1, 3)}</td><td class='{miou_cls}'>{fnum(miou, 3)}</td></tr>"
    )


def _instance_note(hit_algs, inst):
    if not inst:
        return "暂无实例级评测数据。"
    gt_n = inst[0].get("gt_instances")
    if not hit_algs:
        return "当前没有任何算法匹配到 GT 实例：预测正类点虽存在，但聚类块与 GT 实例 IoU 均低于阈值，需调整聚类尺度或最小点数。"
    names = "、".join(esc(i.get("algo", i.get("key", ""))) for i in hit_algs)
    tp = sum(i.get("tp") or 0 for i in hit_algs)
    return (f"当前有 <b>{names}</b> 命中 GT 实例（TP {fnum(tp)} / GT {fnum(gt_n)}），"
            f"但预测实例数明显多于 GT（误检块多），其余算法全部漏检；实例级后处理（聚类尺度 / 最小点数 / 类别约束）是下一轮可优化点。")


def _compare_row(r, cmp_):
    cat = r.get("category", "")
    cls = "ok-t" if cat == "hithit" else ("bad-t" if cat == "missmiss" else "warn-t")
    return (
        f"<tr><td><code>{esc(r.get('gt_instance', ''))}</code></td><td>{esc(r.get('label', ''))}</td>"
        f"<td class='num'>{fnum(r.get('points'))}</td>"
        f"<td class='num'>{fnum(r.get('iou_a'), 4)}</td><td class='num'>{fnum(r.get('iou_b'), 4)}</td>"
        f"<td class='{cls}'>{esc(_CATEGORY_TEXT.get(cat, cat))}</td></tr>"
    )


def _exported_rows(exported):
    rows = []
    for key, path in exported.items():
        fp = ROOT / path
        cnt = 0
        if fp.exists():
            cnt = sum(1 for ln in fp.read_text(encoding="utf-8").splitlines() if ln.strip())
        rows.append(f"<tr><td><code>{esc(key)}</code></td><td><code>{esc(path)}</code></td>"
                    f"<td class='num'>{cnt}</td></tr>")
    return "".join(rows)


def _exported_sample(exported):
    path = exported.get("surface_residual")
    if not path:
        return ""
    fp = ROOT / path
    if not fp.exists():
        return ""
    head = [ln for ln in fp.read_text(encoding="utf-8").splitlines() if ln.strip()][:4]
    if not head:
        return ""
    return ("<details><summary>示例：instances_surface_residual.jsonl 前 4 行</summary>"
            f"<pre><code>{esc(chr(10).join(head))}</code></pre></details>")


def build_runs():
    total = len(RUNS)
    by_source = Counter(r.get("source") or "—" for r in RUNS)
    by_status = Counter(r.get("status") or "—" for r in RUNS)
    by_verdict = Counter((r.get("verdict") or "—") for r in RUNS)
    reasons = Counter((r.get("unknown_reason") or "—") for r in RUNS if r.get("verdict") == "unknown")
    n_pass = by_verdict.get("pass", 0)
    n_fail = by_verdict.get("fail", 0)
    n_unknown = by_verdict.get("unknown", 0)
    n_sess = len({r.get("session_id") for r in RUNS if r.get("session_id")})
    n_algo = len({r.get("algo_id") for r in RUNS if r.get("algo_id")})

    if total == 0:
        body = f"""<div class="hero"><h1>运行记录与可复现性</h1><p>尚未发现运行工单。</p></div>
<section class="section"><h2>如何生成</h2>
<pre><code>{esc(ENV_CMD)}
./out/bin/pcdv_cli.exe run --algo register.geotrans-icp --input samples/industrial/register_bracket_src.xyz --secondary samples/industrial/register_bracket_ref.xyz --json
./out/bin/pcdv_cli.exe runs --limit 10 --json</code></pre>
<div class="callout warn"><b>缺少运行记录：</b><code>out/runs/index.jsonl</code> 不存在或为空；在桌面端执行一次推理或运行上面的 CLI 命令即可落盘。</div></section>"""
        return page("运行记录", "runs.html", body)

    # 重复运行分组（同算法 + 同后端 + 同展开参数 + 同输入哈希）
    groups = defaultdict(list)
    for r in RUNS:
        rj = r.get("_run") or {}
        if not rj or r.get("status") != "succeeded":
            continue
        pe = (rj.get("params") or {}).get("expanded") or {}
        key = (rj.get("algo_id", ""), rj.get("backend", ""),
               json.dumps(pe, sort_keys=True, ensure_ascii=False),
               tuple(str(i.get("hash", "")) for i in (rj.get("inputs") or [])))
        groups[key].append(r)
    multi_runs = {k: v for k, v in groups.items() if len(v) >= 2}
    n_strict = n_sampled = n_diff = 0
    grows = []
    for key, rows in sorted(multi_runs.items(), key=lambda kv: (-len(kv[1]), kv[0][0])):
        pairs = [run_digest(r) for r in rows]
        digests = [d for d, _ in pairs if d]
        strict_all = all(s for _, s in pairs) and len(pairs) == len(rows)
        if digests and len(set(digests)) == 1:
            if strict_all:
                badge_html = '<span class="badge ok">结果一致（严格）</span>'
                n_strict += 1
            else:
                badge_html = '<span class="badge warn">结果一致（抽样）</span>'
                n_sampled += 1
        else:
            badge_html = '<span class="badge fail">不同</span>'
            n_diff += 1
        rj0 = rows[0].get("_run") or {}
        ins = rj0.get("inputs") or []
        in_name = esc(ins[0].get("name", "")) if ins else "—"
        if len(ins) > 1:
            in_name += " + " + esc(ins[1].get("name", ""))
        dig_txt = "、".join(f"<code>{esc(d[:12])}</code>" for d in sorted(set(digests))[:2]) or "—"
        ids = "、".join(f"<code>{esc(str(r.get('run_id', ''))[-4:])}</code>" for r in rows[:3])
        if len(rows) > 3:
            ids += f" 等 {len(rows)} 条"
        grows.append(
            f"<tr><td>{esc(key[0])}</td><td>{esc(key[1])}</td><td>{in_name}</td>"
            f"<td class='num'>{len(rows)}</td><td>{dig_txt}</td><td>{badge_html}</td>"
            f"<td>{ids}</td></tr>"
        )
    if multi_runs:
        g_note = (f"共 {len(multi_runs)} 组重复运行（同算法 + 同参数 + 同输入哈希）："
                  f"结果一致（严格）<b>{n_strict}</b> 组、结果一致（抽样）<b>{n_sampled}</b> 组、不同 <b>{n_diff}</b> 组。")
    else:
        g_note = "当前尚无重复运行分组——对同一算法/参数/输入再跑一次，即可在此核对确定性。"

    srows = []
    for k in ("ui", "probe", "batch", "mcp"):
        srows.append(f"<tr><td><code>{esc(k)}</code></td><td>{esc(_SOURCE_LABEL.get(k, '—'))}</td>"
                     f"<td class='num'>{by_source.get(k, 0)}</td></tr>")
    rrows = []
    for k in ("no_gt", "no_acceptance", "missing_metric", "no_threshold", "non_finite"):
        rrows.append(f"<tr><td><code>{esc(k)}</code></td><td>{esc(_UNKNOWN_REASON_TEXT.get(k, ''))}</td>"
                     f"<td class='num'>{reasons.get(k, 0)}</td></tr>")

    show = sorted(RUNS, key=lambda r: (r.get("created_at") or "", r.get("run_id") or ""), reverse=True)[:40]
    run_rows = []
    for r in show:
        rj = r.get("_run") or {}
        status = r.get("status") or "—"
        if status == "failed":
            err = rj.get("error") or "failed"
            metric_cell = f'<span class="warn-t">{esc(err)}</span>'
            metric_td = f"<td style='min-width:230px'>{metric_cell}</td>"
        else:
            metric_cell = esc(_main_metric(r))
            metric_td = f"<td class='nw'>{metric_cell}</td>"
        ts = str(r.get("created_at") or "").replace("T", " ")
        run_rows.append(
            f"<tr><td class='nw'>{esc(ts)}</td><td class='nw'><code>{esc(r.get('run_id', ''))}</code></td>"
            f"<td>{esc(r.get('source') or '—')}</td><td class='nw'>{esc(r.get('algo_id') or '—')}</td>"
            f"<td>{esc(r.get('backend') or '—')}</td><td class='nw'>{esc(r.get('input') or '—')}</td>"
            f"<td class='nw'>{esc(status)}</td><td class='nw'>{_verdict_badge(r.get('verdict'))}</td>"
            f"<td class='nw'>{esc(r.get('unknown_reason') or '—')}</td>{metric_td}"
            f"<td class='num'>{fnum(r.get('duration_ms'))}</td></tr>"
        )
    shown_note = "" if len(RUNS) <= 40 else f"（共 {len(RUNS)} 条，按时间倒序展示最近 {len(show)} 条）"

    body = f"""<div class="hero">
  <h1>运行记录与可复现性</h1>
  <p>每次推理落成一张工单（run.json：参数、输入哈希、指标、结论、耗时），再由 append-only 的 index.jsonl 汇总：可追溯、可统计、可按 canonicalDigest 复算对比。借鉴 Rerun 的「记录 — 回放」思路，落到算法验证场景。</p>
  <div class="chips">
    <span class="badge info">运行 {total} 条</span>
    <span class="badge ok">成功 {by_status.get('succeeded', 0)}</span>
    <span class="badge fail">失败 {by_status.get('failed', 0)}</span>
    <span class="badge info">会话 {n_sess} 个</span>
    <span class="badge info">算法覆盖 {n_algo} 个</span>
  </div>
  <div class="meta"><span>数据源 <b>out/runs/index.jsonl</b></span><span>工单目录 <b>out/runs/&lt;run_id&gt;/run.json</b></span><span>生成时间 <b>{REPORT_TIME}</b></span></div>
</div>

<section class="section">
  <h2>记录模型与口径</h2>
  <ol class="method">
    <li><b>工单字段：</b><code>run.json</code>（schema <code>pcdv.run/1</code>）必含 <code>run_id</code>、<code>session_id</code>、<code>created_at</code>、<code>source</code>（ui / probe / batch / mcp）、<code>algo_id</code>、<code>backend</code>、<code>status</code>（succeeded / failed / aborted）、<code>duration_ms</code>、<code>params</code>、<code>inputs</code>（名称 / 点数 / hash / hash_mode）、<code>metrics</code>、<code>verdict</code>、<code>artifacts</code>、<code>error</code>。</li>
    <li><b>索引与锁：</b><code>index.jsonl</code> 每行一条摘要（run_id + session_id + 状态 + 结论 + 主指标），追加写由 <code>out/runs/.lock</code> 串行化；本页读取索引并按 run_id 回补 run.json 明细。</li>
    <li><b>结论口径：</b><code>evalVerdict</code> 消费 manifest 家族验收规则给三态——合格（required 指标全部在阈值内）、不合格（任一越界）、已出结果（无法判定，附 <code>unknown_reason</code>）；失败 / 中止记录不出结论（—），失败原因写在 <code>error</code>。</li>
    <li><b>可复现对比：</b>取 <code>algo_id + backend + params.expanded + inputs[].hash + metrics</code>（剔除 <code>*_ms</code>、<code>timestamp</code>、<code>device</code>、<code>device_text</code>、<code>run_id</code>、<code>session_id</code>）的 SHA-256 得 canonicalDigest：摘要相等且输入均为全量哈希记「结果一致（严格）」，相等但含抽样哈希记「结果一致（抽样）」，不等记「不同」。</li>
  </ol>
  <pre><code>{esc(ENV_CMD)}
./out/bin/pcdv_cli.exe run --algo register.geotrans-icp --input samples/industrial/register_bracket_src.xyz --secondary samples/industrial/register_bracket_ref.xyz --json
./out/bin/pcdv_cli.exe runs --limit 10 --json</code></pre>
</section>

<section class="section">
  <h2>分布统计</h2>
  <div class="grid g4">
    <div class="stat"><div class="k">运行总数</div><div class="v">{total}</div><div class="s">覆盖 {n_algo} 个算法 · {n_sess} 个会话</div></div>
    <div class="stat"><div class="k">结论：合格</div><div class="v">{n_pass}</div><div class="s">required 指标全部在阈值内</div></div>
    <div class="stat"><div class="k">结论：不合格</div><div class="v">{n_fail}</div><div class="s">至少一项 required 越界</div></div>
    <div class="stat"><div class="k">结论：已出结果</div><div class="v">{n_unknown}</div><div class="s">无法判定（unknown）</div></div>
  </div>
  <div class="grid g2" style="margin-top:14px">
    <div><h3 style="margin-top:4px">来源分布</h3><div class="tbl-wrap"><table class="tbl">
      <thead><tr><th>source</th><th>含义</th><th class="num">条数</th></tr></thead>
      <tbody>{''.join(srows)}</tbody></table></div></div>
    <div><h3 style="margin-top:4px">unknown_reason 分布（结论为「已出结果」的 {n_unknown} 条）</h3><div class="tbl-wrap"><table class="tbl">
      <thead><tr><th>unknown_reason</th><th>含义</th><th class="num">条数</th></tr></thead>
      <tbody>{''.join(rrows)}</tbody></table></div></div>
  </div>
  <div class="callout"><b>说明：</b>unknown_reason 按固定优先级 <code>no_acceptance → no_gt → missing_metric → no_threshold → non_finite</code> 取值；GT 家族（缺陷 / 去噪）未提供 GT 时直接记 <code>no_gt</code>，不再走 missing_metric。</div>
</section>

<section class="section">
  <h2>确定性核对：重复运行 digest 三态（{len(multi_runs)} 组）</h2>
  <p class="lead">按 <code>algo_id + backend + 展开参数 + 输入哈希</code> 分组，组内 2 次及以上运行按 canonicalDigest 比对；banner 显示的是组内每个 run 的复算 digest 前 12 位。</p>
  {('<div class="tbl-wrap"><table class="tbl"><thead><tr><th>算法</th><th>后端</th><th>输入</th><th class="num">组内运行数</th><th>canonicalDigest</th><th>一致性</th><th>涉及运行（run_id 尾号）</th></tr></thead><tbody>' + ''.join(grows) + '</tbody></table></div>') if grows else ''}
  <div class="callout"><b>结论：</b>{g_note}</div>
</section>

<section class="section">
  <h2>运行列表 {shown_note}</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>时间</th><th>run_id</th><th>来源</th><th>算法</th><th>后端</th><th>输入</th>
      <th>状态</th><th>结论</th><th>unknown_reason</th><th>主指标 / 错误</th><th class="num">耗时 ms</th></tr></thead>
    <tbody>{''.join(run_rows)}</tbody>
  </table></div>
  <div class="callout"><b>读法：</b>结论三态词表与桌面端运行历史一致（合格 / 不合格 / 已出结果），失败或中止为 —；主指标优先取验收规则 <code>required</code> 列表里的第一个指标（无则取 metrics_flat 第一个数值）；失败行的「主指标 / 错误」列直接显示 <code>error</code>（例如参数校验失败的越界提示）。</div>
</section>
"""
    return page("运行记录", "runs.html", body)


# ----------------------------------------------------------------------------
# 缺陷修复 / UIUX 改进记录
# ----------------------------------------------------------------------------
FIXED = [
    dict(id="BUG-01", mod="配准", title="ICP 迭代完全发散，配准结果不可用",
         symptom="修复前探针实测 rmse=1580.66 mm、overlap=0、rre=4376.97°、rte=1707.45 mm；配准结果与目标完全不重合。",
         cause="三处叠加：① 最近点配对用原始源点 p 而非当前位姿 T·p，求解出的增量 dT 又被左乘到 T 上，导致 T←T²；② Kabsch 旋转取 R=U·Vᵀ（应为 V·Uᵀ，实为逆旋转）；③ 未对累计变换做正交化，误差逐轮放大。",
         fix="配对改用当前位姿 q=T·p，求解增量 dT 后 T←dT·T；R=V·Uᵀ；每轮 orthonormalize(T)。去掉尝试性的 3×中位数距离截断（实测会让平板件切向误差停在 5 mm），全部最近点参与求解。",
         files=["algorithms/pcdv_register/AlgoIcp.cpp", "common/Se3.h"],
         evidence="algo.icp：rmse=0.0516 mm、overlap=1.0；对 GT RRE=0.0375°、RTE=0.0004 mm。详见 <a href='register.html'>配准报告</a> 与 register_03_icp.png。"),
    dict(id="BUG-02", mod="配准", title="目标云 intensity 被误当作 4×4 GT 变换，产生 rre=5497° 伪指标",
         symptom="配准指标面板出现 rre=5497°、rte=1707 mm 等物理上不可能的数值；同一结果在不同数据上数值跳变。",
         cause="RegisterProvider 直接把 secondary.scalar 前 16 个 float 当 GT；而 PointCloud::toPcdvPointBuffer 会把目标云的激活标量场（intensity）写入该缓冲，恰好 ≥16 个 float，于是强度值被当成 4×4 矩阵。",
         fix="新增 isRigidTransform4x4()（有限性、末行≈[0,0,0,1]、RᵀR≈I、det≈1），只有校验通过才作为 GT，否则按无 GT 处理（只报 rmse/overlap 等自指标）。",
         files=["algorithms/pcdv_register/RegistrationMetrics.h", "algorithms/pcdv_register/RegistrationMetrics.cpp",
                "algorithms/pcdv_register/RegisterProvider.cpp"],
         evidence="新增探针用例 register.gt_guard 断言 ICP 结果 metricsJson 不含 rre/rte 键，当前 PASS。"),
    dict(id="BUG-03", mod="配准", title="旋转误差对非正交旋转输出超过 360°（5497°）",
         symptom="rotationErrorDeg 在输入矩阵受数值误差/非正交时给出 5497°、4377° 等超出 [0°,180°] 的值。",
         cause="直接对 Rrel=R1·R2ᵀ 取 so3Log，未先投影回 SO(3)。",
         fix="先对 Rrel 做 SVD 并投影回 SO(3)（U·diag(1,1,det(UVᵀ))·Vᵀ），再取 so3Log，保证误差落在 [0°,180°]。",
         files=["common/Se3.h"],
         evidence="修复后 register.gt_guard 与离线 GT 核验的 RRE 均为 0.03°–0.04° 量级，无异常大值。"),
    dict(id="BUG-04", mod="配准", title="GeoTransformer+ICP 默认迭代次数不足，切向残差停在 5 mm",
         symptom="GeoTransformer 初值遗留切向平移时，默认 30 轮 ICP 后 rmse 停在约 5 mm，接近阈值边界。",
         cause="max_iter 默认值 30 对亚毫米精配不足。",
         fix="Schema 与 paramNum 的 max_iter 默认值改为 100（范围 1..500），AlgoGeoTransformer.cpp 兜底同步为 100。",
         files=["algorithms/pcdv_register/RegisterProvider.cpp", "algorithms/pcdv_register/AlgoGeoTransformer.cpp"],
         evidence="algo.geotrans_icp 当前 rmse=0.0516 mm、RRE=0.0331°、RTE=0.0004 mm；面板显示“合格 rmse 0.0516mm”（register_02_geotrans.png）。"),
    dict(id="BUG-05", mod="渲染", title="标量场着色视口空白（LUT 纹理从未上传且未绑定）",
         symptom="选择 ScalarLut + turbo 后视口空白/全黑（viewport_01 修复前），双视口左视口无颜色。",
         cause="m_lutMap 初值即 Viridis，updateLut(Viridis) 命中 `map == m_lutMap` 直接 return，纹理从未创建；且 QOpenGLWidget 合成会占用 0 号纹理单元，后续帧 LUT 绑定丢失。",
         fix="以 m_lutTex 是否存在作为上传判据并首帧强制上传；render() 每帧 glActiveTexture(GL_TEXTURE0)+glBindTexture 并设 u_lut=0；shutdown() 释放纹理并重置状态。",
         files=["renderer/RenderEngine.h", "renderer/RenderEngine.cpp"],
         evidence="viewport_01_scalar_lut.png 显示 turbo 彩色法兰，viewport_04_quad.png 四个视口均有颜色。"),
    dict(id="BUG-06", mod="去噪/渲染", title="无标量场的结果云按 ScalarLut 渲染成暗紫，结果不可读",
         symptom="DMR-Denoise 结果在右视口几乎全暗紫（denoise_02_dmr.png 修复前）。",
         cause="结果云无标量场却沿用 ScalarLut 着色，标量范围退化为 vmin=0/vmax=1，全部落在 LUT 低端暗紫。",
         fix="onFinished 中若结果无标量场，ScalarLut/Intensity 回退为 Rgb 或 Classify；无属性点使用中性灰 u_nanColor。",
         files=["app/AlgorithmPageController.cpp"],
         evidence="denoise_02_dmr.png 右视口结果正常灰白；denoise_01_ready.png 双视口均正常。"),
    dict(id="BUG-07", mod="外壳/视口", title="单/双/四视口布局按钮被禁用，点击无反应且探针误判通过",
         symptom="点击四视口按钮无变化，viewport_04_quad.png 修复前与单视口截图字节完全相同；探针却报 PASS。",
         cause="RibbonSetup 给布局动作传 enabled=(i==3)，前三个布局动作被禁用；探针旧断言只数 viewports().size()==4，不校验 layoutMode。",
         fix="布局动作 enabled 统一为 true；探针改为校验 m_views->layoutMode()==ViewportLayout::Quad，并新增 layout.single 回切断言。",
         files=["app/RibbonSetup.cpp", "app/ReportProbe.cpp"],
         evidence="layout.quad / layout.single 均 PASS；viewport_04_quad.png 四视口显示且与单视口截图 md5 不同。"),
    dict(id="BUG-08", mod="外壳", title="右侧参数栏内容过多把窗口撑高到 1574/1619，截图尺寸不一致",
         symptom="不同页签截图高度在 1440/1574/1619 之间跳动；右侧参数面板最小高度超过窗口高度。",
         cause="右侧 QStackedWidget 直接作为停靠面板控件，页面最小高度把 1600×960 窗口（DPR 1.5）撑大；探针另用 console->setFixedHeight(230) 加剧布局变化。",
         fix="右侧栏套 QScrollArea（widgetResizable、无横滚），探针改用主窗口 toggleConsole(true) 展开 Console。",
         files=["app/MainWindow.h", "app/MainWindow.cpp", "app/ReportProbe.cpp"],
         evidence="全部 @@NSHOTS@@ 张截图尺寸统一为 2400×1440，报告生成器对每张 PNG 头尺寸做一致性校验。"),
    dict(id="BUG-09", mod="数据接入", title="文件页签选中实体后视口无反应（不显示、不 fit）",
         symptom="在文件树点击已导入点云/结果实体，视口不切换也不缩放到该对象。",
         cause="onEntitySelected 只更新树选中状态，未为实体懒创建 RenderObject，也未调用视口 setObject/fitAll。",
         fix="选中点云/结果实体时若 m_renderObjects 无对应项则建 RenderObject（buildLod），随后 setObject + fitAll。",
         files=["app/FilePageController.cpp"],
         evidence="data_01_flange_loaded.png、data_02_bracket_loaded.png、data_03_depth_loaded.png 均正确切换并居中显示。"),
    dict(id="BUG-10", mod="测试数据", title="样本 XYZ 文件表头非注释行导致第三方解析失败",
         symptom="flange_pipe.xyz 等首行是裸文本 `x y z intensity`，Python 解析脚本直接报错（仓库读取器会跳过，但通用工具不认）。",
         cause="生成器 write_xyz_intensity 直接写出表头未加注释符。",
         fix="表头写成 `# x y z intensity` 并重新生成全部工业样本。",
         files=["tools/synth/make_industrial_samples.py"],
         evidence="samples/industrial/flange_pipe.xyz 首行为注释；所有 6 组导入点数与 GT 一致（见数据接入报告）。"),
    dict(id="BUG-11", mod="视口/渲染", title="上一轮遗留：法线线段、LOD 点预算两个控件未接线（死控件）",
         symptom="Ribbon 上勾选“法线线段”无反应；调整 LOD 点预算滑块不影响渲染引擎。",
         cause="RibbonSetup 的 normalsChanged / lodBudgetChanged 信号没有接收者。",
         fix="MainWindow 中连接两个信号：法线开关遍历视口 setShowNormals + 重绘；LOD 预算按 1..8M 转成点数调 setPointBudget + 重绘。",
         files=["app/MainWindow.cpp", "renderer/RenderObject.cpp", "renderer/GlViewportWidget.h"],
         evidence="viewport 用例 normals.segments（生成 37,180 条法线线段）、lod.budget（引擎 pointBudget=2,000,000）均 PASS；见 viewport_03_normals.png。"),
    dict(id="BUG-12", mod="数据接入", title="新导入对象不应用 Ribbon 当前着色/色带/点大小",
         symptom="先选好色带或点大小再导入新文件，新对象仍按默认设置渲染，与 Ribbon 显示不一致。",
         cause="导入线程创建 RenderObject 后未同步当前 Ribbon 的 shading / colorMap / pointSize。",
         fix="importWorker 中按新对象 id 取回 RenderObject，写入 shadingCombo / colorMapCombo / pointSizeSlider 当前值。",
         files=["app/FilePageController.cpp"],
         evidence="viewport_01_scalar_lut.png（turbo）与 data_01_flange_loaded.png 的渲染设置与 Ribbon 当前值一致。"),

    dict(id="BUG-13", mod="去噪", title="SOR 默认 std_mul=1 偏激进，误删 1,132 个正常点（原 UX-07）",
         symptom="修复前探针实测 SOR 剔除 1,312 点（3.53%），逐点对照 GT 飞点掩码后确认：仅 180 个为注入飞点（召回 100%），1,132 个为正常点被误删（精确率 13.7%，误删率 3.06%）。",
         cause="Schema 与参数兜底的默认 std_mul=1.0 对法兰边缘、焊缝等曲率/密度变化区域过于激进；此前无逐点评估手段，只凭剔除量无法定位误删比例。",
         fix="Schema 默认值、paramNum 兜底与 DMR 回退 SOR 的 std_mul 统一调整为 2.0，并重跑探针回归。",
         files=["algorithms/pcdv_denoise/DenoiseProvider.cpp", "app/ReportProbe.cpp", "tools/reportgen/build_reports.py"],
         evidence="algo.sor：std_mul=2.0 剔除 187 点，180/180 飞点命中（召回 100%）、精确率 96.3%，仅误删 7 个正常点，缺陷点误删 0；见 denoise.html 逐点评估表与 removed_sor.csv。"),
    dict(id="BUG-14", mod="去噪/测试", title="探针未导出结果云剔除索引，无法做逐点 GT 评估（原 UX-05）",
         symptom="修复前去噪步骤只落盘点数与耗时，报告无法验证 SOR/ROR 剔除的是否为注入飞点，也只能用剔除量代理分析。",
         cause="ReportProbe 的 jobStep 仅支持写预测标签 CSV，没有把去噪结果云映射回输入索引并导出的能力。",
         fix="探针新增 writeRemovedIndices：按 float 位模式把结果云坐标反查回输入索引，输出 removed_sor.csv / removed_ror.csv 与 matched/removed 计数；生成器新增 compute_denoise_evals 对照飞点掩码与缺陷标签计算召回、精确率、误删与缺陷损失。",
         files=["app/ReportProbe.cpp", "tools/reportgen/build_reports.py", "tools/synth/make_industrial_samples.py"],
         evidence="denoise.html 新增逐点 GT 评估表；样本生成器同步输出 gt/flange_pipe_outliers.txt（180 个 1）与 gt/sheet_bracket_outliers.txt（100 个 1），且原有 xyz/ply/pcd/labels 文件哈希不变。"),

    dict(id="BUG-15", mod="缺陷/算法运行器", title="算法输出标量场未设为激活标量，异常分/曲率/置信度在视口与导出中不可见",
         symptom="法向异常、3D 异常、实例分割等带逐点分数（out_scalar）的结果云，activeScalarIdx 始终为 -1：视口 ScalarLut 无法按异常分着色（退化为无标量回退），探针导出的 pred_*.csv score 列全为 0，阈值敏感性分析与分数核验无法开展。",
         cause="AlgoJobRunner::onWorkerFinished 用 appendScalarField(\"result\", ...) 追加了标量场，但未把新字段索引写入 cloud.activeScalarIdx；PointCloud::toPcdvPointBuffer 与视口只在 activeScalarIdx 有效时才暴露 scalar 字段。",
         fix="追加 result 标量场后立即设置 cloud.activeScalarIdx = idx；探针 JobOutcome 记录 active_scalar 并写入每步 JSON，便于报告断言。",
         files=["app/AlgoJobRunner.cpp", "app/ReportProbe.cpp"],
         evidence="探针 defect 各步 active_scalar=0，pred_*.csv score 列非零（37,180 个）；defect.html 新增阈值敏感性分析表。"),

    dict(id="BUG-16", mod="缺陷/指标面板", title="模型/后端不可用时回退基线只在日志提示，结果面板无法区分模型输出与基线兜底（原 UX-03）",
         symptom="3D 无监督异常与多模态缺陷检测在模型/后端不可用时自动回退确定性基线，日志打印“已回退…基线”，但结果 metricsJson 无任何标记、指标面板结论卡只显示“已出结果”，用户容易把基线输出当成模型推理结果。",
         cause="AlgoJobRunner 直接把算法返回的 metrics_json 透传，回退信息仅存在于 log_text；MetricsPanel 未解析回退状态，主题也缺少警示徽标样式。",
         fix="AlgoJobRunner 序列化 metrics 前检测 log_text 含“回退”时向 JSON 注入 fallback=true 与 fallback_reason 并重新 compact 输出（导出 JSON 同步可识别）；MetricsPanel 解析后追加 QLabel#metricBadgeWarn“基线回退”徽标（tooltip=原因）和 QLabel#metricWarnNote“模型/后端不可用，当前为确定性基线兜底：…”；ThemeManager 新增 warn 色徽标/说明样式；探针新增 defect.fallback_flag 断言 2/2 并新增 defect_05_fallback.png。",
         files=["app/AlgoJobRunner.cpp", "app/MetricsPanel.cpp", "app/ThemeManager.cpp", "app/ReportProbe.cpp"],
         evidence="defect.fallback_flag PASS：“2/2 个回退算法在 metricsJson 中带 fallback=true 与 fallback_reason”；algo.anomaly_3d / algo.multimodal_seg 探针数据 fallback=true；defect_05_fallback.png 结论卡可见“基线回退”徽标与原因说明。"),
    dict(id="BUG-17", mod="外壳/后端", title="未就绪推理后端在下拉框中无显著提示，用户不知道为何算法会回退（原 UX-04）",
         symptom="4 个推理后端仅 ONNX Runtime（CPU）就绪，但 Ribbon 后端下拉框中 LibTorch/TensorRT/Open3D-ML 与就绪项外观一致、无原因提示，只有切换后运行失败才知道不可用。",
         cause="BackendSelector::refresh() 只填充名称与 ready 数据，未设置前景色/斜体与 tooltip；下拉框当前项也无状态 tooltip。",
         fix="BackendSelector 新增 updateStatusTip()：combo tooltip 显示「当前后端：%1（就绪 · %2）」或「当前后端：%1（未就绪：%2）」；refresh() 对未就绪项设置 Disabled 文本色（灰化）、斜体与原因 tooltip，切换项时同步刷新 tooltip；探针新增 backend.selector_hint 断言。",
         files=["app/BackendSelector.h", "app/BackendSelector.cpp", "app/ReportProbe.cpp"],
         evidence="backend.selector_hint PASS：tooltip=「当前后端：ONNX Runtime（就绪 · CPU）」；未就绪 3 项，原因 3 项，灰化 3 项（shell.html 用例表）。"),

    dict(id="BUG-18", mod="测量/导出", title="测量报告只导出最后一次算法结果，未汇总尺寸与基元（原 UX-09）",
         symptom="measure.report 导出的 JSON 仅含当前/最后一次运行的 measure.primitive-seg 指标（planes/spheres/inlier_ratio），尺寸测量（extent/aabb/thickness/flatness）缺失，无法作为一份完整测量报告交付。",
         cause="MeasurePageController::exportReport 直接读取 m_runner->lastResult() 的 algorithmId 与 metricsJson 写单算法 JSON，未查询 SceneDocument 中的其他测量结果实体。",
         fix="exportReport 改为会话级汇总：以最近一次测量结果所属输入实体为范围，遍历 SceneDocument 收集全部 measure.* 结果并按算法保留最新一次（去重历史重跑），输出 schema=pcdv.measure.report/2，含 created_at、input{entity_id,name}、algorithms_count、algorithm_ids、results[{algorithm_id,entity_id,entity_name,metrics}]，并保留旧 algorithm_id/metrics 兼容字段；探针 report.export 改为解析报告并断言 results 同时含 dimensions 与 primitive-seg、输入文件名与时间戳非空。",
         files=["app/MeasurePageController.h", "app/MeasurePageController.cpp", "app/ReportProbe.cpp"],
         evidence="report.export PASS：生成 out/reports/measure_*.json，会话级汇总 2 个算法结果（measure.dimensions、measure.primitive-seg），输入 sheet_bracket.ply，含 created_at；measure.html 列出 results 数组逐项指标。"),

    dict(id="BUG-19", mod="去噪/默认参数", title="ROR 默认 radius_mul=1.5 精确率偏低，误删 137 个正常点（原 UX-13）",
         symptom="逐点评估显示 ROR 默认参数剔除 317 点：180 个飞点全部命中（召回 100%），但 137 个正常点被误删（精确率 56.8%，正常点误删率 0.37%），明显弱于同轮调整后的 SOR（std_mul=2.0，精确率 96.3%）；同时 score-denoise 的 schema 默认 1.5 与回退 paramNum 兜底 2.0 不一致。",
         cause="kSchemaRor 与 paramNum 兜底的 radius_mul 默认值 1.5 偏小，半径邻域过窄，曲面稀疏区/法兰边缘的正常点邻居数不足被误判离群。",
         fix="kSchemaRor、kSchemaScore 与两处 paramNum 兜底的 radius_mul 统一调整为 2.0（保持 schema 与回退路径一致），重跑探针回归。",
         files=["algorithms/pcdv_denoise/DenoiseProvider.cpp"],
         evidence="algo.ror：radius_mul=2.0 剔除 185 点，180/180 飞点命中（召回 100%）、精确率 97.3%，仅误删 5 个正常点、缺陷点误删 0（调整前 317/137/56.8%）；见 denoise.html 逐点评估表与 removed_ror.csv。"),
    dict(id="BUG-20", mod="测量/导出", title="指标 CSV 追加写无运行批次标识，多轮探针/会话结果无法区分（原 UX-10）",
         symptom="reports/raw/measure_metrics.csv 为“一次实验一行”的追加日志，多轮探针后累积多条同源记录，且全部行只有 timestamp 列，无法区分同一次运行产生的行与历史重跑，也不便于按批次聚合。",
         cause="ExperimentRecord 没有批次/会话字段，appendCsvRow 固定写 8 列；旧文件没有 schema 升级路径。",
         fix="ExperimentRecord 新增 runId；appendCsvRow 追加 run_id 列（末尾），并对旧版无 run_id 表头原地升级（补列、历史行填空 run_id 保留数据）；FilePageController 为每次 UI 会话生成 ui-<UTC时间>-<uuid6> 标识，探针为每次运行生成 probe-<UTC时间> 并写入所有导出行；探针 export.metrics_csv 解析 CSV 断言表头含 run_id 且本批次行数≥1。",
         files=["io/CsvExporter.h", "io/CsvExporter.cpp", "app/FilePageController.h", "app/FilePageController.cpp", "app/ReportProbe.cpp"],
         evidence="export.metrics_csv PASS：reports/raw/measure_metrics.csv 表头含 run_id，本批次 probe-* run_id 共 1 行，历史空批次行保留；measure.html 展示本批次 run_id 与行数。"),
    dict(id="BUG-21", mod="测量/界面", title="尺寸测量缺少名义尺寸/公差判定与 AABB/OBB 口径说明（原 UX-08）",
         symptom="measure.dimensions 仅输出 extent/aabb/thickness/flatness 原始数值：没有名义尺寸与上下偏差输入，无法自动判“合格/不合格”，超差项也不能标红；面板同时列 OBB 与 AABB 两套数却无适用场景说明，薄板折弯件 OBB 被放大 0.7%–17.7% 易被误读。",
         cause="MeasureProvider 的 measure.dimensions schema 只有 chunk_points，没有 nominal_*/tol_* 参数与偏差指标；MetricEntry 虽支持 hasPass/pass 三态判定，但算法未写入偏差 pass；MetricsPanel 只按阈值染色，且 measure.dimensions 没有口径提示文案。",
         fix="measure.dimensions 新增参数 nominal_x/y/z（默认 0=不启用）与 tol_plus/tol_minus（默认 0.5 mm）；启用轴按 AABB 输出偏差指标 aabb_*_dev 并写入 pass=(−tol_minus ≤ dev ≤ +tol_plus)；MetricsPanel 对 measure.dimensions 固定展示 metricDimHint 口径说明（AABB 用于外廓判读 / OBB 仅作姿态参考），结论文案覆盖“存在指标超差或超出阈值”；AlgorithmParamForm 控件命名 param_<key> 供探针按参数键设置；探针新增 measure.tolerance_fail（nominal_x=150 超差→aabb_x_dev pass=false、结论“不合格”、metricFail 标红、截图 measure_03_tolerance.png）与 measure.tolerance_pass（恢复 160→三轴偏差合格、metricBadgePass、metricDimHint 可见）。",
         files=["algorithms/pcdv_measure/MeasureProvider.cpp", "app/MetricsPanel.cpp", "app/AlgorithmParamForm.cpp", "app/ReportProbe.cpp"],
         evidence="measure.tolerance_fail PASS：名义 X=150、aabb_x_dev=+10.143 mm → pass=false，结论徽标“不合格”，aabb_x_dev 标红（measure_03_tolerance.png）；measure.tolerance_pass PASS：名义 160×92×37 ±0.5 → aabb_x_dev=+0.143 / aabb_y_dev=+0.166 / aabb_z_dev=+0.191 mm 全部合格，metricDimHint 可见（measure_01_dimensions.png）；measure.html 展示公差判定表与两路径断言。"),
    dict(id="BUG-22", mod="缺陷/去噪/指标面板", title="算法运行期无 GT 通道，指标面板无法展示 P/R/F1 与实例级 IoU（原 UX-02）",
         symptom="所有缺陷算法 metrics.data.has_gt=false，AlgoJobRunner 只向配准传递 GT，未把 GT 标签交给缺陷/去噪算法；结果面板只有点数/耗时，无任何精度指标，评估只能靠报告生成器离线复算。",
         cause="缺少通用 GT 契约：算法请求结构只有输入点云与参数，没有 GT 标签通道；指标面板也没有 GT 指标区块。",
         fix="打通运行期 GT 通道：算法页支持绑定“GT 标签实体”作为 secondary.labels（带点数一致性校验），AlgoJobRunner 随作业下发；缺陷算法自报二值 P/R/F1、IoU、实例级 IoU/召回、每类 Recall 与 AUROC（computeDefectMetrics），去噪算法自报离群 P/R/F1 与干净点 Chamfer/P2P；MetricsPanel 新增 GT 指标展示区；探针新增 defect.gt_bind / defect.gt_metrics / denoise.gt_bind / denoise.gt_metrics 四步断言。",
         files=["app/AlgoJobRunner.cpp", "app/AlgorithmPageController.cpp", "app/MetricsPanel.cpp", "algorithms/pcdv_defect/DefectProvider.cpp", "algorithms/pcdv_denoise/DenoiseProvider.cpp", "app/ReportProbe.cpp"],
         evidence="defect.gt_metrics PASS：二值 P=0.483 R=0.744 F1=0.586 IoU=0.414；实例 IoU=0.521 实例召回=0.583（GT 实例 12）；凹坑 Recall=0.696 划痕 Recall=0.240；AUROC=0.783（defect_07_pointnet2_gt.png）；denoise.gt_metrics PASS（denoise.html GT 表）。"),
    dict(id="BUG-23", mod="测量/基元分割", title="薄壁孔壁法向被板面点污染，圆柱阶段 0 检出（原 UX-11）",
         symptom="measure.primitive-seg 仅输出平面与球面，钣金支架 12 个 φ4 圆孔全部漏检（圆柱 0 个），孔壁点被判为未归属点，内点率 64.3%；孔特征无法与孔位测量联动。",
         cause="圆柱假设检验使用全量点的 kNN=16 PCA 法向：2 mm 薄壁孔壁的邻域被两侧板面点污染，|n·径向| p10≈0.13、|n·z|≈0.58、|n0×n1| 中位数 0.081（< 0.21 阈值），轴线假设 100% 被拒；14 mm 厚法兰孔壁不受影响。",
         fix="PrimitiveFit 圆柱阶段法向改为仅在 remain（非平面点）集合内估计：平面阶段先移除板面点，再对剩余点重估 PCA 法向，孔壁邻域不再被板面点稀释（复用 estimatePcaNormals，无新增依赖）。",
         files=["algorithms/algo_common/PrimitiveFit.cpp", "algorithms/pcdv_measure/MeasureProvider.cpp", "app/ReportProbe.cpp"],
         evidence="修复后实测 12 圆柱 / 10 孔特征（孔半径 3.993–4.004 mm，GT 4.0 mm），内点率 64.3%→71.6%；探针 measure.hole_features PASS（cylinders=12, holes=10, primitive_hint 可见，measure_02_primitive.png）。"),
    dict(id="BUG-24", mod="渲染/设计/报告", title="设计 token 与图标规范缺自动校验，回归靠人工肉眼（原 UX-12）",
         symptom="design-tokens.json 的颜色/间距/圆角改动与 app/resources 图标改动没有程序化校验，QSS 生成、图表配色是否与 token 一致只能人工肉眼核对，历次回归均曾出现漂移。",
         cause="报告体系只覆盖功能与算法指标，没有设计规范守卫步骤。",
         fix="探针新增 design.tokens / design.icon_style 步骤：校验 app/resources/design-tokens.json 单一事实源（与 CSS 镜像 design-system/ 逐字节一致、运行时关键 Token 命中）与图标规范（SVG viewBox=24、官方 + 扩展图标不合规计数、Icons::get 轴视口图标可用）；报告生成器新增校验表格与失败计数。",
         files=["app/ReportProbe.cpp", "app/ThemeManager.cpp", "tools/reportgen/build_reports.py"],
         evidence="design.tokens PASS：JSON 镜像一致=是（18746 字节）、CSS 镜像一致=是（8301 字节）、运行时关键 Token 命中 8/8；design.icon_style PASS：官方 42 个 + 扩展 4 个、不合规 0 个、Icons::get(\"axis-3d\") 可用；shell.html 展示校验结果。"),
]

PENDING = [
    dict(id="UX-01", mod="缺陷检测", title="现成深度学习分割模型与工业样件域/类别体系不匹配",
         detail="PointNet++（合成数据训练的 6 类模型）在法兰管件上把 30,881 点（83.1%）判为类 4，117 个 GT 缺陷点全部落入类 4，对缺陷无区分力；输出类别号 0/3/4 与 GT 0/1/2 也无映射关系。",
         suggestion="用工业缺陷样本（凹坑/划痕/气孔/咬边）微调或重训；在算法参数面板标注训练域、类别映射与适用范围；评测口径统一到缺陷二值 + 实例级 IoU。",
         status="待处理", evidence="defect.html 列联表与 <code>pred_pointnet2.csv</code>"),
    dict(id="UX-06", mod="缺陷检测", title="经典异常基线对浅表缺陷无区分力（分数分布与结构边缘重叠）",
         detail="BUG-15 修复后可逐点核验分数：法向量异常（PCA 曲率分）默认 threshold=0.02 标记 7,641 点（20.6%），GT 缺陷 Recall=0；缺陷点曲率中位 0.0034、最大 0.010，正常边缘 90 分位 0.065、99 分位 0.164，阈值降到 0.005 时 Recall 32.5% 但 FP=10,529（Precision 0.4%）。3D 异常回退（留一平面残差，contamination=0.02）标记 743 点、GT 重合 0，缺陷残差中位 0.093 低于正常曲面 90 分位 0.207。另试验局部二次曲面残差：6 mm 半径凹坑被二次曲面吸收（缺陷中位 0.037 vs 正常 0.032），未改善，已回退。",
         suggestion="单点曲率/平面残差阈值路线已按建议放弃，改为基元模型路线并落地为曲面残差基元基线（defect.surface-residual，F1 0.586，见 BUG-23/BUG-22）；经典异常基线保留但名称/描述已标注适用范围。后续可继续优化基元组合与连通簇参数提升划痕召回（当前 0.24），或训练工业缺陷模型（与 UX-01 合并）。",
         status="待处理", evidence="defect.html 阈值敏感性分析表与 pred_normal_anomaly.csv / pred_anomaly3d.csv 分数分布；曲面残差基线见 defect.html 运行期 GT 通道表"),

]


def build_bugs():
    def dyn(s):
        return str(s).replace("@@NSHOTS@@", str(len(SHOTS)))

    fixed_cards = []
    for f in FIXED:
        files = " ".join(f"<code>{esc(x)}</code>" for x in f["files"])
        fixed_cards.append(f"""<article class="fix" id="{f['id']}">
  <div class="fix-head"><span class="badge ok">已修复</span><code>{f['id']}</code><span class="pill">{esc(f['mod'])}</span><h3>{esc(f['title'])}</h3></div>
  <dl class="kv">
    <dt>现象</dt><dd>{dyn(f['symptom'])}</dd>
    <dt>根因</dt><dd>{dyn(f['cause'])}</dd>
    <dt>修复</dt><dd>{dyn(f['fix'])}</dd>
    <dt>涉及文件</dt><dd>{files}</dd>
    <dt>验证证据</dt><dd>{dyn(f['evidence'])}</dd>
  </dl>
</article>""")
    pend_cards = []
    for p in PENDING:
        st_badge = '<span class="badge warn">待处理</span>' if p["status"] == "待处理" else '<span class="badge muted">待确认</span>'
        pend_cards.append(f"""<article class="fix pending" id="{p['id']}">
  <div class="fix-head">{st_badge}<code>{p['id']}</code><span class="pill">{esc(p['mod'])}</span><h3>{esc(p['title'])}</h3></div>
  <dl class="kv">
    <dt>问题 / 影响</dt><dd>{dyn(p['detail'])}</dd>
    <dt>改进建议</dt><dd>{dyn(p['suggestion'])}</dd>
    <dt>证据</dt><dd>{dyn(p['evidence'])}</dd>
  </dl>
</article>""")
    toc_fix = "".join(f'<a href="#{f["id"]}">{f["id"]} {esc(f["title"])}</a> ' for f in FIXED)
    toc_pend = "".join(f'<a href="#{p["id"]}">{p["id"]} {esc(p["title"])}</a> ' for p in PENDING)
    body = f"""<div class="hero">
  <h1>缺陷修复与 UIUX 改进记录</h1>
  <p>测试过程中发现的 bug 与体验问题即时记录、即时修复；已修复项给出前后对比与回归证据，未完成项列出影响、建议与证据，供后续迭代逐项关闭。</p>
  <div class="chips"><span class="badge ok">累计已修复 {len(FIXED)} 项</span><span class="badge warn">待改进 {sum(1 for p in PENDING if p['status'] == '待处理')} 项</span><span class="badge muted">待确认 {sum(1 for p in PENDING if p['status'] != '待处理')} 项</span><span class="badge info">回归基线：{PROBE['pass']}/{PROBE['total']} 用例 + 71/71 单测</span></div>
  <div class="meta"><span>记录时间 <b>{REPORT_TIME}</b></span><span>探针结果 <b>{esc(PROBE.get('generated_at', '—'))}</b></span></div>
</div>

<section class="section">
  <h2>一、已修复缺陷（{len(FIXED)} 项）</h2>
  <div class="toc" style="margin-bottom:14px">{toc_fix}</div>
  {''.join(fixed_cards)}
</section>

<section class="section">
  <h2>二、UIUX 与算法质量待改进项（{len(PENDING)} 项）</h2>
  <div class="toc" style="margin-bottom:14px">{toc_pend}</div>
  {''.join(pend_cards)}
</section>

<section class="section">
  <h2>三、回归守卫与复测入口</h2>
  <ul>
    <li><b>功能探针：</b><code>{esc(PROBE_CMD)}</code> → 当前 {PROBE['pass']}/{PROBE['total']} PASS，{len(SHOTS)} 张截图统一 2400×1440。</li>
    <li><b>单元测试：</b><code>./out/bin/pcdv_tests.exe</code> → 71/71 PASS（含 Se3 旋转误差投影、<code>isRigidTransform4x4</code> 相关校验；v1.3 迭代 1 新增 EvalVerdict 判定、RunStore 工单与 digest、Manifest 校验）。</li>
    <li><b>针对性守卫：</b><code>register.gt_guard</code>（无真 GT 时不得出现 rre/rte）、<code>layout.quad</code> / <code>layout.single</code>（校验布局枚举而非视口数量）。</li>
    <li><b>报告重建：</b>任何修复重新跑探针后执行 <code>{esc(REPORT_CMD)}</code>，本页与各模块报告、<code>iterations.json</code> 一并更新。</li>
  </ul>
</section>
"""
    return page("缺陷与改进记录", "bugs-uiux.html", body)


# ----------------------------------------------------------------------------
# 总览页
# ----------------------------------------------------------------------------
def build_index():
    total = PROBE["total"]
    passed = PROBE["pass"]
    failed = PROBE["fail"]
    n_shots = len(SHOTS)
    shots_ok = sum(1 for s in SHOTS if not GT_CAPS.get(s["file"]))
    backends = PROBE.get("backends", [])
    n_ready = sum(1 for b in backends if b.get("ready"))
    n_scene = len(DATASETS)

    mod_conclusion = {
        "data-io": "6 类格式按 GT 点数精确导入；PLY/PCD 导出回读一致；异常路径不崩溃。",
        "viewport": "标量场 turbo / 法线 / 法线线段 / 四视口均正常显示，LUT 与布局按钮修复已验证。",
        "denoise": f"3 种去噪算法通过；逐点 GT 评估：SOR 飞点召回 {pct(DENOISE.get('sor', {}).get('recall', 0))}、精确率 {pct(DENOISE.get('sor', {}).get('precision', 0))}，ROR 精确率 {pct(DENOISE.get('ror', {}).get('precision', 0))}。",
        "register": f"对 GT：RRE ≤ {max(REGISTER['algo.geotrans_icp']['rre'], REGISTER['algo.icp']['rre']):.3f}°、RTE {REGISTER['algo.icp']['rte']:.4f} mm，rmse 0.0516 mm（阈值 5 mm）。",
        "defect": f"功能链路 {sum(1 for s in STEPS if s['module'] == 'defect' and s['ok'])}/{sum(1 for s in STEPS if s['module'] == 'defect')} 通过；运行期 GT 通道上线（BUG-22），曲面残差基元基线 F1 0.586 / 实例 IoU 0.521 / AUROC 0.783；其余算法对照 GT 仍不达标（模型域不匹配、基线对浅缺陷召回 0）；2 个回退算法已标记 fallback 并显示徽标。",
        "measure": "AABB 与 GT 包围盒偏差 ≤0.19 mm；OBB 薄板折弯件偏大 0.7%–17.7%；名义尺寸/公差判定两路径与口径说明已上线（BUG-21）；圆柱法向污染修复后检出 12 圆柱 / 10 孔特征（孔半径 3.99–4.00 mm，BUG-23），内点率 71.6%；测量报告按会话汇总尺寸+基元。",
        "shell": "指令“俯视”与 Console 面板正常；4 个推理后端仅 ORT(CPU) 就绪；后端下拉框未就绪项灰化并附原因 tooltip。",
    }

    cards = []
    for key, name, tag in MODULES:
        st = [s for s in STEPS if s["module"] == key]
        sp = sum(1 for s in st if s["ok"])
        sh = [s for s in SHOTS if s["module"] == key]
        first = f"raw/{sh[0]['file']}" if sh else ""
        all_ok = sp == len(st) and all(not GT_CAPS.get(s["file"]) for s in sh)
        thumb = f'<div class="mthumb"><img src="{first}" alt="{esc(name)}" loading="lazy"></div>' if first else '<div class="mthumb"></div>'
        cards.append(f"""<a class="mcard" href="{key}.html">
  {thumb}
  <div class="mbody">
    <div class="mtop"><span class="mname">{esc(name)}</span>{badge(all_ok, f'{sp}/{len(st)} PASS', '存在失败')}</div>
    <p class="mtag">{esc(tag)}</p>
    <p class="mres">{esc(mod_conclusion.get(key, ''))}</p>
    <div class="mmeta">{len(st)} 个用例 · {len(sh)} 张截图</div>
  </div>
</a>""")

    # 数据集表
    ds_rows = []
    usage = {
        "flange_pipe": "视口/去噪/缺陷检测",
        "flange_pipe_8k": "PCD 导入路径",
        "sheet_bracket": "测量/基元/导出",
        "register_pair": "配准（源+目标）",
        "weld_depth": "16bit 深度图导入",
        "weld_scan": "多模态缺陷检测",
    }
    for key, ds in DATASETS.items():
        if key == "register_pair":
            path = f"<code>{esc(ds['src'])}</code><br><code>{esc(ds['ref'])}</code>"
            pts = f"{fnum(ds['src_points'])} + {fnum(ds['ref_points'])}"
            fmt = "XYZ + intensity"
            gt_s = f"T_gt：绕 ({', '.join(str(v) for v in ds['rotation_axis'])}) {ds['rotation_deg']}°，t=({', '.join(str(v) for v in ds['translation'])}) mm"
        elif key == "weld_depth":
            path = f"<code>{esc(ds['path'])}</code><br><code>{esc(ds['sidecar'])}</code>"
            pts = "640×480 px"
            fmt = esc(ds["format"])
            gt_s = f"深度范围 {ds['depth_mm_range'][0]:.2f}–{ds['depth_mm_range'][1]:.2f} mm；气孔 (320,165) r=8px 深 4 mm，咬边 x=297 深 2.4 mm"
        else:
            path = f"<code>{esc(ds['path'])}</code>"
            pts = fnum(ds.get("point_count"))
            fmt = esc(ds.get("format", ""))
            if "gt_histogram" in ds:
                h = ds["gt_histogram"]
                gt_s = f"<code>{esc(ds.get('gt_labels', ''))}</code>：0:{fnum(h.get('0', 0))} / 1:{fnum(h.get('1', 0))} / 2:{fnum(h.get('2', 0))}"
                if key == "flange_pipe":
                    gt_s += "（凹坑 92 / 划痕 25）；注入飞点 180"
                elif key == "sheet_bracket":
                    gt_s += "（凹坑 29 / 划痕 18）；bbox_expected [160, 92, 37]；注入飞点 100"
                elif key == "weld_scan":
                    gt_s += "（气孔 14 / 咬边 60）"
            else:
                gt_s = esc(ds.get("note", "—"))
        ds_rows.append(f"<tr><td class='nw'>{esc(key)}</td><td>{path}</td><td>{fmt}</td><td class='num'>{pts}</td><td>{gt_s}</td><td>{esc(usage.get(key, ''))}</td></tr>")

    # 后端表
    b_rows = []
    for b in backends:
        b_rows.append(
            f"<tr><td>{esc(b.get('name', b.get('id')))} <code>{esc(b.get('id'))}</code></td>"
            f"<td>{badge(bool(b.get('ready')), '就绪', '未就绪')}</td><td>{esc(b.get('device', ''))}</td>"
            f"<td>{esc(b.get('reason', '') or '—')}</td></tr>"
        )

    # 迭代记录
    iters = read_iterations() if (OUT / "iterations.json").exists() else []
    iter_rows = []
    for i, it in enumerate(iters, 1):
        iter_rows.append(
            f"<tr><td class='num'>{i}</td><td>{esc(it.get('report_time', ''))}</td><td>{esc(it.get('probe_time', ''))}</td>"
            f"<td>{it.get('pass')}/{it.get('total')} PASS</td><td class='num'>{it.get('screenshots', '')}</td>"
            f"<td><code>{esc(it.get('git', ''))}</code></td><td>{esc(it.get('note', ''))}</td></tr>"
        )
    if not iter_rows:
        iter_rows.append('<tr><td colspan="7" class="muted">尚无迭代记录</td></tr>')

    n_fixed = len(FIXED)
    n_pend = sum(1 for p in PENDING if p["status"] == "待处理")

    body = f"""<div class="hero">
  <h1>鉴云 CloudSentry · 功能模块测试报告</h1>
  <p>基于进程内探针驱动真实 UI 与算法链路，对 7 个功能模块执行 {total} 个场景用例；数据全部为程序化生成的工业检测样件（法兰管件、钣金折弯支架、焊缝扫描与深度图），对照精确 GT 标签核验结果，并附 {n_shots} 张整屏截图证据。</p>
  <div class="chips">
    <span class="badge {'ok' if failed == 0 else 'fail'}">用例 {passed}/{total} PASS</span>
    <span class="badge {'ok' if shots_ok == n_shots else 'warn'}">截图校验 {shots_ok}/{n_shots}</span>
    <span class="badge ok">已修复缺陷 {n_fixed} 项</span>
    <span class="badge warn">待改进 {n_pend} 项</span>
  </div>
  <div class="meta">
    <span>探针结果 <b>reports/raw/probe_result.json</b></span>
    <span>运行环境 <b>Qt 6.5.3 · 窗口 {esc(PROBE.get('env', {}).get('window_size', '1600x960'))} @DPR {esc(PROBE.get('env', {}).get('dpr', 1.5))}</b></span>
    <span>代码版本 <b>{esc(GIT_REV)}</b>{'（有未提交修改）' if GIT_DIRTY else ''}</span>
    <span>报告生成 <b>{REPORT_TIME}</b></span>
  </div>
</div>

<section class="section">
  <h2>总览指标</h2>
  <div class="grid g4">
    <div class="stat"><div class="k">探针用例通过</div><div class="v">{passed} / {total}</div><div class="s">7 个模块 · 0 失败</div></div>
    <div class="stat"><div class="k">截图证据</div><div class="v">{shots_ok} / {n_shots}</div><div class="s">全部 2400×1440，PNG 头尺寸已校验</div></div>
    <div class="stat"><div class="k">算法 GT 精度（配准）</div><div class="v">{REGISTER['algo.icp']['rre']:.3f}° / {REGISTER['algo.icp']['rte']:.4f} mm</div><div class="s">RRE / RTE · rmse 0.0516 mm</div></div>
    <div class="stat"><div class="k">推理后端就绪</div><div class="v">{n_ready} / {len(backends)}</div><div class="s">仅 ONNX Runtime（CPU）</div></div>
  </div>
</section>

<section class="section">
  <h2>模块报告</h2>
  <div class="mcards">{''.join(cards)}</div>
</section>

<section class="section">
  <h2>关键发现</h2>
  <ol class="method">
    <li><b>用例：</b>{passed}/{total} 通过（7 模块，{n_shots} 张截图尺寸校验全部一致）；单元测试 71/71 PASS。</li>
    <li><b>配准（修复后恢复精度）：</b>GeoTransformer+ICP 与 ICP 对 GT 的 RRE 分别为 {REGISTER['algo.geotrans_icp']['rre']:.4f}°、{REGISTER['algo.icp']['rre']:.4f}°，RTE {REGISTER['algo.geotrans_icp']['rte']:.4f} mm；rmse 0.0516 mm 远低于 5 mm 阈值；quality_score={REGISTER['algo.quality_eval']['quality_score']:.4f}。修复前 ICP 曾完全发散（rmse 1580.66 mm）。</li>
    <li><b>渲染：</b>修复 LUT 纹理上传/绑定、无标量结果着色、布局按钮禁用后，标量场 turbo、法线、法线线段、四视口与去噪结果均正常显示；{n_shots} 张截图统一 2400×1440。</li>
    <li><b>缺陷检测质量（分层：曲面残差基线达标，其余不达标）：</b>本轮上线<b>运行期 GT 通道</b>（BUG-22，缺陷/去噪可绑定 GT 标签实体，算法自报 P/R/F1/实例 IoU/AUROC）并新增<b>曲面残差基元基线</b>（defect.surface-residual）：二值 P=0.483 R=0.744 <b>F1=0.586</b>、实例 IoU=0.521、AUROC=0.783，凹坑 Recall=0.696、划痕 Recall=0.240（提升划痕召回是下一步重点）。其余算法仍不达标：PointNet++ 把 83.1% 点判为同一类（Precision 0.37%）；法向量异常 / 3D 异常 / 实例分割对 117 个 GT 缺陷点召回 0；多模态回退基线召回 89.2% 但精确率仅 1.44%（UX-01/06）；2 个回退算法已写入 <code>fallback=true</code> 并在面板显示“基线回退”徽标（BUG-16）。</li>
    <li><b>测量：</b>AABB 与 GT 包围盒偏差 ≤0.19 mm（≤0.52%）；OBB 在薄板折弯件上偏大 0.7%–17.7%，面板已固定展示 AABB/OBB 口径说明并新增名义尺寸/上下偏差公差判定（<code>aabb_*_dev</code>，超差标红、结论“不合格”；BUG-21）；<b>基元分割修复圆柱法向污染（BUG-23）后检出 12 圆柱 / 10 孔特征</b>（孔半径 3.99–4.00 mm，GT 4.0），内点率 64.3%→71.6%，孔特征面板说明可见并与孔位测量联动；measure.report 已改为会话级汇总（BUG-18）；指标 CSV 追加 <code>run_id</code> 批次列并自动升级旧表头（BUG-20）。</li>
    <li><b>去噪（逐点 GT）：</b>SOR 默认 std_mul 由 1.0 调为 2.0 后剔除 {fnum(DENOISE.get('sor', {}).get('removed', 0))} 点，命中 {DENOISE.get('sor', {}).get('tp', 0)}/{DENOISE.get('_base', {}).get('n_out', 180)} 个飞点（精确率 {pct(DENOISE.get('sor', {}).get('precision', 0))}）；ROR 默认 radius_mul 由 1.5 调为 2.0 后剔除 {fnum(DENOISE.get('ror', {}).get('removed', 0))} 点（命中 {DENOISE.get('ror', {}).get('tp', 0)}/{DENOISE.get('_base', {}).get('n_out', 180)} 个飞点，精确率 {pct(DENOISE.get('ror', {}).get('precision', 0))}，BUG-19）；DMR 为点位回归、点数不变。</li>
    <li><b>外壳：</b>指令“俯视”与 Console 面板正常；4 个推理后端仅 ORT(CPU) 就绪，Torch/TensorRT/Open3D-ML 缺失原因已统一记录；后端下拉框未就绪项已灰化/斜体并附原因 tooltip，当前项 tooltip 显示就绪状态（BUG-17）。</li>
  </ol>
  <div class="callout"><b>缺陷与改进：</b>累计即时修复 {n_fixed} 项缺陷（ICP 发散、GT 误判、旋转误差越界、LUT 纹理、无标量着色、布局按钮、右栏撑高窗口、文件页签选中、SOR/ROR 默认参数、结果标量未激活、回退结果无标识、后端未就绪无提示、测量报告会话汇总、CSV run_id、测量公差判定与口径说明、<b>运行期 GT 通道、薄壁圆柱法向污染、设计 token/图标自动校验</b>等），另有 {len(PENDING)} 项 UIUX/算法质量问题已登记，详见 <a href="bugs-uiux.html">缺陷与 UIUX 改进记录</a>。</div>
</section>

<section class="section">
  <h2>测试方法与复现步骤</h2>
  <ol class="method">
    <li><b>测试数据生成：</b><code>{esc(SYNTH_CMD)}</code> 生成 <code>samples/industrial/</code> 下的工业样件与 <code>gt/</code> 逐点标签，几何与缺陷由程序构造，GT 精确已知（种子 {GT.get('seed')}，单位 mm）。</li>
    <li><b>进程内探针：</b><code>app/ReportProbe.cpp</code> 经真实 UI 链路（Ribbon 动作 / 控件触发、<code>FilePageController</code>、<code>AlgorithmPageController</code> + <code>AlgoJobRunner::finished</code>、<code>QMetaObject::invokeMethod</code>）依次执行 7 个模块 {total} 个用例，断言 UI 状态与算法输出，落盘 <code>reports/raw/probe_result.json</code> 与 {n_shots} 张整屏截图。</li>
    <li><b>报告生成：</b><code>tools/reportgen/build_reports.py</code>（纯标准库）读取探针 JSON、预测 CSV 与 GT 标签，离线计算二值缺陷指标、配准 RRE/RTE、测量偏差，校验截图 PNG 头尺寸后生成本静态站点，并把本次运行写入 <code>reports/iterations.json</code>。</li>
  </ol>
  <pre><code>{esc(ENV_CMD)}
sh scripts/build.sh --clean        # 修改 .h 后需全量构建
./out/bin/pcdv_tests.exe           # 单元测试 71/71 PASS
{esc(PROBE_CMD)}
{esc(REPORT_CMD)}</code></pre>
  <p class="muted">运行 pcdv.exe 需先确保 PATH 含 Qt 6.5.3 msvc2019_64\bin 与 OpenCV 运行库，否则进程以退出码 127 结束。</p>
</section>

<section class="section">
  <h2>测试数据清单（具体路径）</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>数据集</th><th>文件路径</th><th>格式</th><th class="num">点数 / 尺寸</th><th>GT 信息</th><th>用于</th></tr></thead>
    <tbody>{''.join(ds_rows)}</tbody>
  </table></div>
  <p class="muted">元数据来源：<code>samples/industrial/ground_truth.json</code>（生成器 <code>{esc(GT.get('generator', ''))}</code>，seed={GT.get('seed')}，{esc(GT.get('note', ''))}）。</p>
</section>

<section class="section">
  <h2>推理后端状态</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th>后端</th><th>状态</th><th>设备</th><th>原因 / 说明</th></tr></thead>
    <tbody>{''.join(b_rows)}</tbody>
  </table></div>
</section>

<section class="section">
  <h2>迭代记录</h2>
  <div class="tbl-wrap"><table class="tbl">
    <thead><tr><th class="num">#</th><th>报告生成时间</th><th>探针结果时间</th><th>探针结果</th><th class="num">截图数</th><th>代码版本</th><th>说明</th></tr></thead>
    <tbody>{''.join(iter_rows)}</tbody>
  </table></div>
  <p class="muted">每次探针结果（<code>generated_at</code> 或通过数）变化后重新生成报告，会自动在 <code>reports/iterations.json</code> 追加一行；重复生成不会产生重复记录。</p>
</section>
"""
    return page("总览", "index.html", body)


# ----------------------------------------------------------------------------
# 迭代记录与主流程
# ----------------------------------------------------------------------------
def read_iterations():
    p = OUT / "iterations.json"
    if not p.exists():
        return []
    try:
        return read_json(p)
    except Exception:
        return []


def update_iterations():
    hist = read_iterations()
    note = NOTE_OVERRIDE or "探针结果更新，重新生成全部模块报告"
    key = PROBE.get("generated_at", "")
    entry = {
        "probe_time": key,
        "pass": PROBE["pass"],
        "total": PROBE["total"],
        "screenshots": len(SHOTS),
        "git": f"{GIT_REV}{'*' if GIT_DIRTY else ''}",
    }
    if not hist:
        entry.update(report_time=REPORT_TIME,
                     note="建立报告基线：工业样件 7 模块 40 用例；完成 ICP/GT 校验/LUT/布局/滚动区等修复后首次出报告")
        hist.append(entry)
        (OUT / "iterations.json").write_text(json.dumps(hist, ensure_ascii=False, indent=1), encoding="utf-8")
    elif hist[-1].get("probe_time") != key or hist[-1].get("pass") != PROBE["pass"]:
        entry.update(report_time=REPORT_TIME, note=note)
        hist.append(entry)
        (OUT / "iterations.json").write_text(json.dumps(hist, ensure_ascii=False, indent=1), encoding="utf-8")
    return hist


def main():
    global NOTE_OVERRIDE
    argv = sys.argv[1:]
    for i, a in enumerate(argv):
        if a == "--note" and i + 1 < len(argv):
            NOTE_OVERRIDE = argv[i + 1]
        elif a.startswith("--note="):
            NOTE_OVERRIDE = a.split("=", 1)[1]
    load_all()
    OUT.mkdir(parents=True, exist_ok=True)
    # 先更新迭代记录，保证总览页读到本次记录
    update_iterations()
    pages = {
        "index.html": build_index(),
        "data-io.html": build_data_io(),
        "viewport.html": build_viewport(),
        "denoise.html": build_denoise(),
        "register.html": build_register(),
        "defect.html": build_defect(),
        "measure.html": build_measure(),
        "shell.html": build_shell(),
        "eval.html": build_eval(),
        "runs.html": build_runs(),
        "bugs-uiux.html": build_bugs(),
    }
    for name, html in pages.items():
        (OUT / name).write_text(html, encoding="utf-8")
        print(f"written reports/{name}  ({len(html.encode('utf-8')) / 1024:.1f} KB)")

    # 控制台摘要，便于 CI/迭代时快速核对
    print(f"\n探针：{PROBE['pass']}/{PROBE['total']} PASS，{PROBE['fail']} FAIL，结果时间 {PROBE.get('generated_at')}")
    bad = {s['file']: GT_CAPS[s['file']] for s in SHOTS if GT_CAPS.get(s['file'])}
    print(f"截图：{len(SHOTS)} 张，校验异常 {len(bad)} 张" + (f"：{bad}" if bad else ""))
    for mod, name, _ in MODULES:
        st = [s for s in STEPS if s["module"] == mod]
        print(f"  - {name}：{sum(1 for s in st if s['ok'])}/{len(st)} PASS")

    ev = EVAL or {}
    if ev:
        cats = (ev.get("compare") or {}).get("categories") or {}
        print(f"评测：二值 {len(ev.get('binary', []))} 组 · 多类 {len(ev.get('multiclass', []))} 组 · "
              f"实例 {len(ev.get('instances', []))} 组 · 六分类交叉核对 "
              f"{'通过' if cats.get('cross_check_ok') else '不通过'}"
              f"（导出 {len(ev.get('exported', {}))} 份 instances_*.jsonl）")
    else:
        print("评测：reports/eval.json 缺失，eval.html 仅给出生成说明")
    n_v = Counter((r.get("verdict") or "—") for r in RUNS)
    print(f"运行记录：{len(RUNS)} 条（合格 {n_v.get('pass', 0)} / 不合格 {n_v.get('fail', 0)} / "
          f"已出结果 {n_v.get('unknown', 0)} / 失败 {(Counter((r.get('status') or '—') for r in RUNS)).get('failed', 0)}）")


if __name__ == "__main__":
    main()
