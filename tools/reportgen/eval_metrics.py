#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""eval_metrics.py — 逐实例评测层（迭代 3，纯标准库）。

借鉴 FiftyOne Model Evaluation（逐实例字段 + 每类 P/R/F1 + 混淆矩阵 + 模型对比六分类）：
  - 逐点二值/多类指标：混淆矩阵、每类 P/R/F1、AUROC、PR 曲线（下采样）
  - 实例级评测：体素网格聚类（按类别连通分量）→ 贪心 IoU 匹配 →
    instances_<key>.jsonl（schema pcdv.instances/1，字段与 run.json 契约一致）
  - 两个模型的六分类对比：hithit / hitmiss / misshit / missmiss / hithit+ / hithit-
  - 结果写 reports/eval.json，供 build_reports.py 生成 reports/eval.html / runs.html

用法:
    python tools/reportgen/eval_metrics.py [--out reports/eval.json]
"""
from __future__ import annotations

import argparse
import datetime as _dt
import json
import math
import collections
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RAW = ROOT / "reports" / "raw"
DATA = ROOT / "samples" / "industrial"

CLASS_NAMES = {0: "背景", 1: "凹坑", 2: "划痕", 3: "实例3", 4: "实例4"}
VOXEL_SIZE = 4.0
MIN_INSTANCE_POINTS = 3
INSTANCE_IOU_THR = 0.10
HITHIT_EPS = 0.02


# ---------------------------------------------------------------------------
# 读取
# ---------------------------------------------------------------------------
def read_points(path: Path):
    pts = []
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#") or line[0].isalpha():
            continue
        a = line.split()
        if len(a) >= 3:
            try:
                pts.append((float(a[0]), float(a[1]), float(a[2])))
            except ValueError:
                continue
    return pts


def read_labels(path: Path):
    out = []
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line:
            out.append(int(line.split(",")[0]))
    return out


def read_preds(path: Path):
    rows = []
    lines = path.read_text(encoding="utf-8").splitlines()
    for line in lines[1:]:
        if not line.strip():
            continue
        a = line.split(",")
        try:
            label = int(float(a[1]))
            score = float(a[2]) if len(a) > 2 and a[2] != "" else 0.0
        except (ValueError, IndexError):
            continue
        rows.append((label, score))
    return rows


# ---------------------------------------------------------------------------
# 逐点指标
# ---------------------------------------------------------------------------
def _div(a, b):
    return a / b if b else None


def binary_prf(gt, pred):
    tp = fp = fn = tn = 0
    for g, p in zip(gt, pred):
        gb, pb = g > 0, p > 0
        if gb and pb:
            tp += 1
        elif not gb and pb:
            fp += 1
        elif gb and not pb:
            fn += 1
        else:
            tn += 1
    precision = _div(tp, tp + fp)
    recall = _div(tp, tp + fn)
    f1 = _div(2 * precision * recall, precision + recall) if precision and recall else None
    return dict(tp=tp, fp=fp, fn=fn, tn=tn, precision=precision, recall=recall, f1=f1,
                gt_positive=tp + fn, pred_positive=tp + fp)


def confusion_matrix(gt, pred, labels):
    idx = {c: i for i, c in enumerate(labels)}
    n = len(labels)
    mat = [[0] * n for _ in range(n)]
    for g, p in zip(gt, pred):
        gi = idx.get(g, 0)
        pi = idx.get(p, 0)
        mat[gi][pi] += 1
    return mat


def per_class_from_matrix(mat, labels):
    out = []
    for i, c in enumerate(labels):
        tp = mat[i][i]
        fn = sum(mat[i]) - tp
        fp = sum(mat[r][i] for r in range(len(labels))) - tp
        support = tp + fn
        precision = _div(tp, tp + fp)
        recall = _div(tp, tp + fn)
        f1 = _div(2 * precision * recall, precision + recall) if precision and recall else None
        out.append(dict(class_id=c, name=CLASS_NAMES.get(c, str(c)), support=support,
                        tp=tp, fp=fp, fn=fn, precision=precision, recall=recall, f1=f1))
    return out


def roc_auc(gt, scores):
    """Rank 法 AUROC（平均秩处理并列）。单一类别或无分数差异时返回 None。"""
    n_pos = sum(1 for g in gt if g > 0)
    n_neg = len(gt) - n_pos
    if n_pos == 0 or n_neg == 0:
        return None
    order = sorted(range(len(scores)), key=lambda i: scores[i])
    ranks = [0.0] * len(scores)
    i = 0
    while i < len(order):
        j = i
        while j + 1 < len(order) and scores[order[j + 1]] == scores[order[i]]:
            j += 1
        avg = (i + j) / 2.0 + 1.0
        for k in range(i, j + 1):
            ranks[order[k]] = avg
        i = j + 1
    rank_sum = sum(r for r, g in zip(ranks, gt) if g > 0)
    auc = (rank_sum - n_pos * (n_pos + 1) / 2.0) / (n_pos * n_neg)
    if not math.isfinite(auc):
        return None
    return auc


def pr_curve(gt, scores, max_points=40):
    """PR 曲线：按分数降序扫描；返回 (points[[recall, precision]...], average_precision)。"""
    order = sorted(range(len(scores)), key=lambda i: -scores[i])
    total_pos = sum(1 for g in gt if g > 0)
    if total_pos == 0:
        return [], None
    pts = [(0.0, 1.0)]
    tp = fp = 0
    prev_score = None
    ap = 0.0
    prev_recall = 0.0
    i = 0
    while i < len(order) and scores[order[i]] > 0:
        s = scores[order[i]]
        while i < len(order) and scores[order[i]] == s and scores[order[i]] > 0:
            if gt[order[i]] > 0:
                tp += 1
            else:
                fp += 1
            i += 1
        precision = tp / (tp + fp)
        recall = tp / total_pos
        pts.append((recall, precision))
        ap += (recall - prev_recall) * precision
        prev_recall = recall
    if len(pts) > max_points:
        step = max(1, len(pts) // max_points)
        pts = pts[::step] + ([pts[-1]] if (len(pts) - 1) % step else [])
    # 保证按 recall 升序采样后曲线仍单调
    pts = sorted(pts)
    return [[round(r, 5), round(p, 5)] for r, p in pts], (round(ap, 5) if pts else None)


# ---------------------------------------------------------------------------
# 实例聚类与匹配
# ---------------------------------------------------------------------------
def cluster_instances(labels, points, voxel=VOXEL_SIZE, min_points=MIN_INSTANCE_POINTS,
                      class_aware=True):
    """体素网格连通分量聚类。

    同一类别（class_aware=True）且在 26 邻域体素内相连的点归为一个实例；
    返回 [{label, pts:set[int], centroid:[x,y,z]}]。
    """
    if not points:
        return []
    buckets = {}
    for i, lab in enumerate(labels):
        if lab <= 0 or i >= len(points):
            continue
        key_cls = lab if class_aware else 1
        x, y, z = points[i]
        cell = (key_cls, int(math.floor(x / voxel)), int(math.floor(y / voxel)),
                int(math.floor(z / voxel)))
        buckets.setdefault(cell, []).append(i)

    parent = {}

    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    def union(a, b):
        ra, rb = find(a), find(b)
        if ra != rb:
            parent[rb] = ra

    for idxs in buckets.values():
        for i in idxs:
            parent[i] = i
    for cell, idxs in buckets.items():
        cls = cell[0]
        cx, cy, cz = cell[1], cell[2], cell[3]
        for dx in (0, 1):
            for dy in (-1, 0, 1) if dx else (0, 1):
                for dz in (-1, 0, 1) if (dx or dy) else (0, 1):
                    nb = (cls, cx + dx, cy + dy, cz + dz)
                    if nb == cell:
                        continue
                    if nb in buckets:
                        union(idxs[0], buckets[nb][0])

    groups = collections.defaultdict(list)
    for cell, idxs in buckets.items():
        root = find(idxs[0])
        groups[root].extend(idxs)

    insts = []
    for idxs in groups.values():
        if len(idxs) < min_points:
            continue
        # 多数类别作为实例标签
        lab = collections.Counter(labels[i] for i in idxs).most_common(1)[0][0]
        xs = [points[i][0] for i in idxs]
        ys = [points[i][1] for i in idxs]
        zs = [points[i][2] for i in idxs]
        insts.append(dict(label=int(lab), pts=set(idxs),
                          centroid=[round(sum(xs) / len(xs), 3), round(sum(ys) / len(ys), 3),
                                    round(sum(zs) / len(zs), 3)]))
    insts.sort(key=lambda it: (-len(it["pts"]), it["centroid"]))
    return insts


def iou(a: set, b: set):
    if not a or not b:
        return 0.0
    inter = len(a & b)
    if inter == 0:
        return 0.0
    return inter / (len(a) + len(b) - inter)


def greedy_instance_match(gt_insts, pred_insts, thr=INSTANCE_IOU_THR, class_aware=True):
    pairs = []
    for gi, g in enumerate(gt_insts):
        for pi, p in enumerate(pred_insts):
            if class_aware and g["label"] != p["label"]:
                continue
            v = iou(g["pts"], p["pts"])
            if v >= thr:
                pairs.append((v, gi, pi))
    pairs.sort(reverse=True)
    used_g, used_p, matches = set(), set(), []
    for v, gi, pi in pairs:
        if gi in used_g or pi in used_p:
            continue
        used_g.add(gi)
        used_p.add(pi)
        matches.append((gi, pi, v))
    records = []
    for gi, pi, v in matches:
        records.append(dict(instance_id=f"gt-{gi + 1:02d}", pred_id=f"pred-{pi + 1:02d}",
                            iou=round(v, 4), match="tp",
                            label=CLASS_NAMES.get(gt_insts[gi]["label"], str(gt_insts[gi]["label"])),
                            source="gt"))
    for gi, g in enumerate(gt_insts):
        if gi not in used_g:
            records.append(dict(instance_id=f"gt-{gi + 1:02d}", pred_id=None, iou=0.0,
                                match="fn",
                                label=CLASS_NAMES.get(g["label"], str(g["label"])), source="gt"))
    for pi, p in enumerate(pred_insts):
        if pi not in used_p:
            records.append(dict(instance_id=f"pred-{pi + 1:02d}", pred_id=None, iou=0.0,
                                match="fp",
                                label=CLASS_NAMES.get(p["label"], str(p["label"])), source="pred"))
    tp = len(matches)
    fp = len(pred_insts) - tp
    fn = len(gt_insts) - tp
    precision = _div(tp, tp + fp)
    recall = _div(tp, tp + fn)
    f1 = _div(2 * precision * recall, precision + recall) if precision and recall else None
    mean_iou = _div(sum(v for _, _, v in matches), len(matches))
    return dict(gt_instances=len(gt_insts), pred_instances=len(pred_insts),
                matched=tp, tp=tp, fp=fp, fn=fn, precision=precision, recall=recall, f1=f1,
                mean_iou=mean_iou, records=records)


def six_way_compare(gt_insts, pred_a_labels, pred_b_labels, points, thr=INSTANCE_IOU_THR):
    mask_a = {i for i, l in enumerate(pred_a_labels) if l > 0}
    mask_b = {i for i, l in enumerate(pred_b_labels) if l > 0}
    cats = dict(hithit=0, hitmiss=0, misshit=0, missmiss=0, hithit_plus=0, hithit_minus=0)
    rows = []
    for gi, g in enumerate(gt_insts):
        ia = iou(g["pts"], mask_a)
        ib = iou(g["pts"], mask_b)
        ha, hb = ia >= thr, ib >= thr
        if ha and hb:
            cats["hithit"] += 1
            if ia - ib > HITHIT_EPS:
                cats["hithit_plus"] += 1
            elif ib - ia > HITHIT_EPS:
                cats["hithit_minus"] += 1
            cat = "hithit"
        elif ha:
            cats["hitmiss"] += 1
            cat = "hitmiss"
        elif hb:
            cats["misshit"] += 1
            cat = "misshit"
        else:
            cats["missmiss"] += 1
            cat = "missmiss"
        rows.append(dict(gt_instance=f"gt-{gi + 1:02d}",
                         label=CLASS_NAMES.get(g["label"], str(g["label"])),
                         points=len(g["pts"]), iou_a=round(ia, 4), iou_b=round(ib, 4),
                         category=cat))
    cats["total"] = len(gt_insts)
    cats["cross_check_ok"] = (cats["hithit"] + cats["hitmiss"] + cats["misshit"] +
                              cats["missmiss"] == len(gt_insts))
    return cats, rows


# ---------------------------------------------------------------------------
# 全量评测（固定样例矩阵）
# ---------------------------------------------------------------------------
PAIRS = [
    dict(key="surface_residual", algo="曲面残差基元基线", algo_id="defect.surface-residual",
         pred="pred_surface_residual.csv", dataset="flange_pipe",
         class_aware=True, multiclass=True),
    dict(key="pointnet2_gt", algo="PointNet++（绑 GT）", algo_id="defect.pointnet2-seg",
         pred="pred_pointnet2_gt.csv", dataset="flange_pipe",
         class_aware=False, multiclass=False,
         note="输出类别号 0/3/4 与 GT 0/1/2 非同一类别体系，只做二值口径"),
    dict(key="anomaly3d", algo="3D 无监督异常", algo_id="defect.anomaly-3d",
         pred="pred_anomaly3d.csv", dataset="flange_pipe",
         class_aware=False, multiclass=False),
    dict(key="normal_anomaly", algo="法向异常", algo_id="defect.normal-anomaly",
         pred="pred_normal_anomaly.csv", dataset="flange_pipe",
         class_aware=False, multiclass=False),
    dict(key="instance", algo="3D 实例分割", algo_id="defect.instance-seg",
         pred="pred_instance.csv", dataset="flange_pipe",
         class_aware=False, multiclass=False),
    dict(key="multimodal", algo="多模态缺陷检测", algo_id="defect.multimodal-seg",
         pred="pred_multimodal.csv", dataset="weld_scan",
         class_aware=False, multiclass=False),
]


def evaluate_all(raw_dir: Path = RAW, data_dir: Path = DATA):
    cache = {}

    def gt_for(ds):
        if ds not in cache:
            cache[ds] = read_labels(data_dir / "gt" / f"{ds}_labels.txt")
        return cache[ds]

    pts_cache = {}

    def pts_for(ds):
        if ds not in pts_cache:
            pts_cache[ds] = read_points(data_dir / f"{ds}.xyz")
        return pts_cache[ds]

    binary_rows, multiclass_rows, instance_rows, exported = [], [], [], {}
    results = {}
    for cfg in PAIRS:
        pred_path = raw_dir / cfg["pred"]
        if not pred_path.exists():
            continue
        preds = read_preds(pred_path)
        gt = gt_for(cfg["dataset"])
        n = min(len(gt), len(preds))
        gt, preds = gt[:n], preds[:n]
        pred_labels = [p[0] for p in preds]
        scores = [p[1] for p in preds]
        b = binary_prf(gt, pred_labels)
        has_scores = any(abs(s) > 1e-12 for s in scores)
        curve, ap = pr_curve(gt, scores) if has_scores else ([], None)
        auc = roc_auc(gt, scores) if has_scores else None
        row = dict(key=cfg["key"], algo=cfg["algo"], algo_id=cfg["algo_id"],
                   dataset=cfg["dataset"], pred_file=cfg["pred"], points=n,
                   note=cfg.get("note", ""), **b,
                   auroc=(round(auc, 4) if auc is not None else None), pr_auc=ap,
                   curve=curve, scores_nonzero=(sum(1 for s in scores if abs(s) > 1e-12)))
        binary_rows.append(row)

        pts = pts_for(cfg["dataset"])
        if len(pts) < n:
            pts = pts[:n]
        gt_insts = cluster_instances(gt, pts, class_aware=cfg["class_aware"])
        pred_insts = cluster_instances(pred_labels, pts, class_aware=cfg["class_aware"])
        inst = greedy_instance_match(gt_insts, pred_insts, class_aware=cfg["class_aware"])
        inst.update(key=cfg["key"], algo=cfg["algo"], dataset=cfg["dataset"],
                    voxel_mm=VOXEL_SIZE, iou_threshold=INSTANCE_IOU_THR,
                    min_points=MIN_INSTANCE_POINTS, class_aware=cfg["class_aware"])
        instance_rows.append({k: v for k, v in inst.items() if k != "records"})
        exported[cfg["key"]] = inst["records"]

        if cfg["multiclass"]:
            labels = sorted(set(gt) | set(pred_labels))
            labels = [c for c in labels if c in (0, 1, 2)] or labels
            mat = confusion_matrix(gt, pred_labels, labels)
            multiclass_rows.append(dict(key=cfg["key"], algo=cfg["algo"], algo_id=cfg["algo_id"],
                                        dataset=cfg["dataset"], labels=labels,
                                        class_names=[CLASS_NAMES.get(c, str(c)) for c in labels],
                                        matrix=mat,
                                        per_class=per_class_from_matrix(mat, labels)))
        results[cfg["key"]] = dict(gt=gt, pred_labels=pred_labels, pred_insts=pred_insts,
                                   gt_insts=gt_insts)

    # 六分类对比：A=surface_residual（含类别），B=pointnet2_gt，同一数据集 flange_pipe
    compare = None
    if "surface_residual" in results and "pointnet2_gt" in results:
        ra, rb = results["surface_residual"], results["pointnet2_gt"]
        pts = pts_for("flange_pipe")[:len(ra["gt"])]
        cats, rows = six_way_compare(ra["gt_insts"], ra["pred_labels"], rb["pred_labels"], pts)
        compare = dict(a_key="surface_residual", b_key="pointnet2_gt",
                       a_name="曲面残差基元基线", b_name="PointNet++（绑 GT）",
                       dataset="flange_pipe", iou_threshold=INSTANCE_IOU_THR,
                       categories=cats, rows=rows)

    return dict(
        schema="pcdv.eval/1",
        generated_at=_dt.datetime.now().isoformat(timespec="seconds"),
        thresholds=dict(instance_iou=INSTANCE_IOU_THR, voxel_mm=VOXEL_SIZE,
                        min_points=MIN_INSTANCE_POINTS, hithit_eps=HITHIT_EPS,
                        positive_rule="label > 0"),
        binary=binary_rows,
        multiclass=multiclass_rows,
        instances=instance_rows,
        compare=compare,
        exported={k: f"reports/raw/instances_{k}.jsonl" for k in exported},
    ), exported


def write_outputs(doc, exported, raw_dir: Path = RAW, out_json: Path | None = None):
    if out_json is None:
        out_json = ROOT / "reports" / "eval.json"
    out_json.parent.mkdir(parents=True, exist_ok=True)
    out_json.write_text(json.dumps(doc, ensure_ascii=False, indent=1), encoding="utf-8")
    for key, records in exported.items():
        p = raw_dir / f"instances_{key}.jsonl"
        lines = []
        for r in records:
            lines.append(json.dumps({
                "schema": "pcdv.instances/1",
                "instance_id": r["instance_id"],
                "pred_id": r["pred_id"],
                "iou": r["iou"],
                "match": r["match"],
                "label": r["label"],
                "source": r["source"],
            }, ensure_ascii=False, separators=(",", ":")))
        p.write_text("\n".join(lines) + ("\n" if lines else ""), encoding="utf-8")
    return out_json


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(ROOT / "reports" / "eval.json"))
    args = ap.parse_args()
    doc, exported = evaluate_all()
    out = write_outputs(doc, exported, out_json=Path(args.out))
    n_bin = len(doc["binary"])
    n_inst = len(doc["instances"])
    print(f"written {out}  ({n_bin} 个算法二值指标 / {n_inst} 组实例评测 / "
          f"导出 {len(exported)} 份 instances_*.jsonl)")
    if doc["compare"]:
        c = doc["compare"]["categories"]
        print(f"六分类对比 A vs B：hithit={c['hithit']} hitmiss={c['hitmiss']} "
              f"misshit={c['misshit']} missmiss={c['missmiss']} "
              f"hithit+={c['hithit_plus']} hithit-={c['hithit_minus']} "
              f"cross_check={c['cross_check_ok']}")


if __name__ == "__main__":
    main()
