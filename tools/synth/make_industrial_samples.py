#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
make_industrial_samples.py — 生成工业检测典型点云测试数据（纯标准库，无第三方依赖）。

产出（默认写入 samples/industrial/）：
  flange_pipe.xyz               法兰管件（法兰盘 + 8 螺栓孔 + 管体 + 角焊缝 + 凹坑 + 划痕 + 噪声 + 飞点）
  flange_pipe_8k.pcd            同一管件的 8k 降采样 PCD（格式覆盖测试用）
  sheet_bracket.ply             钣金折弯支架（12 孔阵列 + U 形切槽 + 折弯圆角 + 划痕 + 凹坑）
  register_bracket_ref.xyz      配准参考点云（稀疏支架，位姿 A）
  register_bracket_src.xyz      配准待配准点云（同一工件经已知刚体变换 T_gt + 噪声 + 遮挡）
  weld_seam_depth.png           640x480 16bit 焊缝深度图（焊缝脊 + 气孔 + 咬边 + 噪声）
  weld_seam_depth.json          深度图标定 sidecar（scale / offset）
  weld_scan.xyz                 由深度图反投影得到的焊缝点云（多模态缺陷检测用）
  gt/*.txt                      逐点真值标签（每行一个 label，0=OK，1/2=缺陷类型）
  ground_truth.json             全量真值元数据（点数、几何参数、缺陷定义、T_gt 矩阵）

用法：
  python tools/synth/make_industrial_samples.py
  python tools/synth/make_industrial_samples.py --out samples/industrial --seed 20261217
"""

import argparse
import json
import math
import os
import random
import struct
import sys
import zlib

SEED_DEFAULT = 20261217
TWO_PI = 2.0 * math.pi


def clamp(v, lo, hi):
    return lo if v < lo else (hi if v > hi else v)


def wrap_pi(a):
    """Wrap angle to (-pi, pi]."""
    return (a + math.pi) % TWO_PI - math.pi


def write_text(path, lines):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("".join(lines))


def write_xyz_intensity(path, rows, comments, header="x y z intensity"):
    """rows: list of (x, y, z, intensity, label). 坐标保留 3 位小数（1um），强度 1 位。"""
    lines = ["# " + c + "\n" for c in comments]
    if header:
        # 列名必须注释掉：标准 .xyz 没有表头，CloudCompare / Open3D / 本仓库读取器之外的
        # 工具遇到裸 "x y z intensity" 行会解析失败（本仓库 AsciiReader 会跳过非数字行）。
        lines.append("# " + header + "\n")
    lines.extend("%.3f %.3f %.3f %.1f\n" % (x, y, z, inten)
                 for (x, y, z, inten, _lab) in rows)
    write_text(path, lines)


def write_ply_ascii(path, rows, comment):
    """PLY ascii + float intensity 标量列（CloudCompare 自定义列惯例）。"""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    head = [
        "ply\n",
        "format ascii 1.0\n",
        "comment %s\n" % comment,
        "element vertex %d\n" % len(rows),
        "property float x\n",
        "property float y\n",
        "property float z\n",
        "property float intensity\n",
        "end_header\n",
    ]
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("".join(head))
        f.writelines("%.3f %.3f %.3f %.2f\n" % (x, y, z, inten)
                     for (x, y, z, inten, _lab) in rows)


def write_pcd_ascii(path, rows):
    """PCL PCD v0.7 ascii（仅 x y z）。"""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    head = [
        "# .PCD v0.7 - Point Cloud Data file format\n",
        "VERSION 0.7\n",
        "FIELDS x y z\n",
        "SIZE 4 4 4\n",
        "TYPE F F F\n",
        "COUNT 1 1 1\n",
        "WIDTH %d\n" % len(rows),
        "HEIGHT 1\n",
        "VIEWPOINT 0 0 0 1 0 0 0\n",
        "POINTS %d\n" % len(rows),
        "DATA ascii\n",
    ]
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("".join(head))
        f.writelines("%.3f %.3f %.3f\n" % (x, y, z) for (x, y, z, _i, _l) in rows)


def write_labels(path, rows):
    # 内部标签 3 表示注入的扫描飞点；缺陷/去噪 GT 文件里统一记为 0，飞点掩码另写
    write_text(path, ["%d\n" % (0 if lab == 3 else lab) for (_x, _y, _z, _i, lab) in rows])


def write_outlier_mask(path, rows):
    write_text(path, ["%d\n" % (1 if lab == 3 else 0) for (_x, _y, _z, _i, lab) in rows])


def histogram(rows):
    hist = {}
    for (_x, _y, _z, _i, lab) in rows:
        key = str(0 if lab == 3 else lab)
        hist[key] = hist.get(key, 0) + 1
    return hist


def rodrigues(axis, angle):
    ax, ay, az = axis
    n = math.sqrt(ax * ax + ay * ay + az * az)
    ax, ay, az = ax / n, ay / n, az / n
    c, s = math.cos(angle), math.sin(angle)
    t = 1.0 - c
    return [
        [t * ax * ax + c, t * ax * ay - s * az, t * ax * az + s * ay],
        [t * ax * ay + s * az, t * ay * ay + c, t * ay * az - s * ax],
        [t * ax * az - s * ay, t * ay * az + s * ax, t * az * az + c],
    ]


# ============================================================================
#  1) 法兰管件 flange_pipe
# ============================================================================

R_PIPE_OUT = 30.0
R_PIPE_IN = 22.0
PIPE_Z0 = 14.0
PIPE_Z1 = 90.0
R_FLANGE = 55.0
FLANGE_T = 14.0
BOLT_N = 8
BOLT_PCD = 42.5          # 螺栓孔分布圆半径
BOLT_R = 3.2
BOLT_ANG0 = math.radians(22.5)

PIT_TH = math.radians(30.0)
PIT_Z = 55.0
PIT_R = 6.0
PIT_D = 1.5

SCR_TH = math.radians(200.0)
SCR_Z0 = 35.0
SCR_Z1 = 65.0
SCR_HALF = 0.7
SCR_D = 0.4

BOLT_CENTERS = [
    (BOLT_PCD * math.cos(BOLT_ANG0 + k * TWO_PI / BOLT_N),
     BOLT_PCD * math.sin(BOLT_ANG0 + k * TWO_PI / BOLT_N))
    for k in range(BOLT_N)
]


def in_bolt_hole(x, y):
    for (cx, cy) in BOLT_CENTERS:
        if (x - cx) ** 2 + (y - cy) ** 2 < BOLT_R * BOLT_R:
            return True
    return False


def sample_flange(rng, outliers=180, noise=0.03):
    rows = []

    def add(x, y, z, inten, label):
        rows.append((x + rng.gauss(0.0, noise), y + rng.gauss(0.0, noise),
                     z + rng.gauss(0.0, noise),
                     clamp(inten + rng.gauss(0.0, 2.5), 0.0, 100.0), label))

    # ---- 管外壁（含凹坑 / 划痕两种埋设缺陷）----
    for _ in range(11000):
        th = rng.uniform(0.0, TWO_PI)
        z = rng.uniform(PIPE_Z0, PIPE_Z1)
        r = R_PIPE_OUT
        label = 0
        inten = 56.0 + 12.0 * math.sin(z * 0.09 + th * 2.0) + 8.0 * math.cos(th * 3.0)
        u = wrap_pi(th - PIT_TH) * R_PIPE_OUT
        v = z - PIT_Z
        d = math.hypot(u, v)
        if d < PIT_R:
            r -= PIT_D * (1.0 - (d / PIT_R) ** 2) ** 2
            label = 1
            inten -= 22.0
        us = wrap_pi(th - SCR_TH) * R_PIPE_OUT
        if abs(us) < SCR_HALF and SCR_Z0 <= z <= SCR_Z1:
            r -= SCR_D * (1.0 - (us / SCR_HALF) ** 2)
            label = 2
            inten -= 18.0
        add(r * math.cos(th), r * math.sin(th), z, inten, label)

    # ---- 管内壁 ----
    for _ in range(5500):
        th = rng.uniform(0.0, TWO_PI)
        z = rng.uniform(PIPE_Z0, PIPE_Z1)
        inten = 42.0 + 8.0 * math.sin(z * 0.08 + th)
        add(R_PIPE_IN * math.cos(th), R_PIPE_IN * math.sin(th), z, inten, 0)

    # ---- 法兰上端面（z=14，环形 + 8 螺栓孔挖空）----
    def flange_face(n, z, base):
        made = 0
        while made < n:
            r = math.sqrt(rng.uniform(R_PIPE_IN ** 2, R_FLANGE ** 2))
            th = rng.uniform(0.0, TWO_PI)
            x, y = r * math.cos(th), r * math.sin(th)
            if in_bolt_hole(x, y):
                continue
            inten = base + 8.0 * math.sin(r * 0.12) + 4.0 * math.cos(th)
            add(x, y, z, inten, 0)
            made += 1

    flange_face(6000, FLANGE_T, 64.0)
    flange_face(3500, 0.0, 54.0)

    # ---- 法兰外圆柱面 ----
    for _ in range(3600):
        th = rng.uniform(0.0, TWO_PI)
        z = rng.uniform(0.0, FLANGE_T)
        add(R_FLANGE * math.cos(th), R_FLANGE * math.sin(th), z,
            58.0 + 6.0 * math.sin(th * 2.0), 0)

    # ---- 管口端面（z=90 环形）----
    for _ in range(1200):
        r = math.sqrt(rng.uniform(R_PIPE_IN ** 2, R_PIPE_OUT ** 2))
        th = rng.uniform(0.0, TWO_PI)
        add(r * math.cos(th), r * math.sin(th), PIPE_Z1, 60.0, 0)

    # ---- 8 个螺栓孔孔壁 ----
    for _ in range(1800):
        cx, cy = BOLT_CENTERS[rng.randrange(BOLT_N)]
        a = rng.uniform(0.0, TWO_PI)
        z = rng.uniform(0.0, FLANGE_T)
        add(cx + BOLT_R * math.cos(a), cy + BOLT_R * math.sin(a), z, 46.0, 0)

    # ---- 法兰内孔壁 ----
    for _ in range(1200):
        th = rng.uniform(0.0, TWO_PI)
        z = rng.uniform(0.0, FLANGE_T)
        add(R_PIPE_IN * math.cos(th), R_PIPE_IN * math.sin(th), z, 44.0, 0)

    # ---- 管壁与法兰交界的环向角焊缝（凸起 4mm x 4mm 剖面）----
    for _ in range(3200):
        th = rng.uniform(0.0, TWO_PI)
        u = rng.uniform(0.0, 1.0)
        r = R_PIPE_OUT + 4.0 * u
        z = 18.0 - 4.0 * u + 1.2 * math.sin(math.pi * u)
        add(r * math.cos(th), r * math.sin(th), z, 50.0, 0)

    # ---- 扫描飞点（悬浮在管身与法兰外径之间的空域，不撑大包围盒）----
    for _ in range(outliers):
        th = rng.uniform(0.0, TWO_PI)
        r = rng.uniform(33.0, 50.0)
        z = rng.uniform(22.0, 84.0)
        add(r * math.cos(th), r * math.sin(th), z, rng.uniform(20.0, 80.0), 3)

    return rows


# ============================================================================
#  2) 钣金折弯支架 sheet_bracket
# ============================================================================

PLATE_X = 80.0
PLATE_Y = 45.0
PLATE_T = 2.0
BEND_H = 35.0           # 竖板高（z 从 2 到 37）
BEND_T = 2.0
BEND_FILLET = 2.0
HOLE_R = 4.0
BRACKET_HOLES = [(x, y) for x in (-45.0, -15.0, 15.0, 45.0) for y in (-22.0, 0.0, 22.0)]
SLOT_X = -68.0          # 槽底 x（槽口在 x=-80，深 12mm，宽 10mm）
SLOT_HALF_W = 5.0
SCR_A = (-30.0, -10.0)
SCR_B = (-5.0, 8.0)
BR_PIT = (25.0, 12.0)
BR_PIT_R = 4.0
BR_PIT_D = 0.8
BR_SCR_HALF = 0.6
BR_SCR_D = 0.25


def in_bracket_hole(x, y):
    for (hx, hy) in BRACKET_HOLES:
        if (x - hx) ** 2 + (y - hy) ** 2 < HOLE_R * HOLE_R:
            return True
    return False


def in_bracket_slot(x, y):
    return x <= SLOT_X and abs(y) <= SLOT_HALF_W


def bracket_scratch_dist(x, y):
    ax, ay = SCR_A
    bx, by = SCR_B
    vx, vy = bx - ax, by - ay
    vv = vx * vx + vy * vy
    t = clamp(((x - ax) * vx + (y - ay) * vy) / vv, 0.0, 1.0)
    px, py = ax + t * vx, ay + t * vy
    return math.hypot(x - px, y - py)


def sample_bracket(rng, scale=1.0, outliers=100, noise=0.025, with_defects=True):
    """钣金折弯支架。scale 缩放各面采样密度（配准对用 0.55）。"""
    rows = []

    def add(x, y, z, inten, label):
        rows.append((x + rng.gauss(0.0, noise), y + rng.gauss(0.0, noise),
                     z + rng.gauss(0.0, noise),
                     clamp(inten + rng.gauss(0.0, 2.5), 0.0, 100.0), label))

    def n_of(base):
        return max(1, int(round(base * scale)))

    # ---- 底板上表面 z=2（含划痕与凹坑）----
    for _ in range(n_of(8000)):
        while True:
            x = rng.uniform(-PLATE_X, PLATE_X)
            y = rng.uniform(-PLATE_Y, PLATE_Y - BEND_FILLET)
            if in_bracket_hole(x, y) or in_bracket_slot(x, y):
                continue
            break
        z = PLATE_T
        label = 0
        inten = 68.0 + 9.0 * math.sin(x * 0.07) + 6.0 * math.cos(y * 0.09)
        if with_defects:
            d = bracket_scratch_dist(x, y)
            if d < BR_SCR_HALF:
                z -= BR_SCR_D * (1.0 - (d / BR_SCR_HALF) ** 2)
                label = 2
                inten -= 18.0
            dd = math.hypot(x - BR_PIT[0], y - BR_PIT[1])
            if dd < BR_PIT_R:
                z -= BR_PIT_D * (1.0 - (dd / BR_PIT_R) ** 2) ** 2
                label = 1
                inten -= 20.0
        add(x, y, z, inten, label)

    # ---- 底板下表面 z=0（约 50% 可见，模拟遮挡）----
    for _ in range(n_of(4000)):
        while True:
            x = rng.uniform(-PLATE_X, PLATE_X)
            y = rng.uniform(-PLATE_Y, PLATE_Y)
            if in_bracket_hole(x, y) or in_bracket_slot(x, y):
                continue
            break
        add(x, y, 0.0, 46.0 + 5.0 * math.sin(x * 0.05), 0)

    # ---- 竖板外侧 y=47 ----
    for _ in range(n_of(3600)):
        x = rng.uniform(-PLATE_X, PLATE_X)
        z = rng.uniform(PLATE_T, PLATE_T + BEND_H)
        add(x, PLATE_Y + BEND_T, z, 58.0 + 8.0 * math.cos(x * 0.05), 0)

    # ---- 竖板内侧 y=45 ----
    for _ in range(n_of(2400)):
        x = rng.uniform(-PLATE_X, PLATE_X)
        z = rng.uniform(PLATE_T + BEND_FILLET, PLATE_T + BEND_H)
        add(x, PLATE_Y, z, 44.0 + 6.0 * math.sin(x * 0.06), 0)

    # ---- 竖板顶边 z=37 ----
    for _ in range(n_of(400)):
        x = rng.uniform(-PLATE_X, PLATE_X)
        y = rng.uniform(PLATE_Y, PLATE_Y + BEND_T)
        add(x, y, PLATE_T + BEND_H, 62.0, 0)

    # ---- 折弯内圆角（R=2，圆心 (y=43,z=4)）----
    for _ in range(n_of(400)):
        x = rng.uniform(-PLATE_X, PLATE_X)
        a = rng.uniform(-math.pi / 2.0, 0.0)
        y = (PLATE_Y - BEND_FILLET) + BEND_FILLET * math.cos(a)
        z = (PLATE_T + BEND_FILLET) + BEND_FILLET * math.sin(a)
        add(x, y, z, 50.0, 0)

    # ---- x = +80 / -80 两个 L 形端面 ----
    def l_end(x, n, cut_slot):
        made = 0
        while made < n:
            y = rng.uniform(-PLATE_Y, PLATE_Y + BEND_T)
            z = rng.uniform(0.0, PLATE_T + BEND_H)
            ok = (z <= PLATE_T) or (PLATE_Y <= y <= PLATE_Y + BEND_T)
            if not ok:
                continue
            if cut_slot and z <= PLATE_T and abs(y) <= SLOT_HALF_W:
                continue
            add(x, y, z, 60.0, 0)
            made += 1

    l_end(PLATE_X, n_of(260), False)
    l_end(-PLATE_X, n_of(260), True)

    # ---- 前边 y=-45 ----
    for _ in range(n_of(260)):
        x = rng.uniform(-PLATE_X, PLATE_X)
        z = rng.uniform(0.0, PLATE_T)
        add(x, -PLATE_Y, z, 55.0, 0)

    # ---- U 形槽壁（槽底 x=-68 + 两侧壁 y=±5）----
    for _ in range(n_of(200)):
        y = rng.uniform(-SLOT_HALF_W, SLOT_HALF_W)
        z = rng.uniform(0.0, PLATE_T)
        add(SLOT_X, y, z, 48.0, 0)
    for sign in (-1.0, 1.0):
        for _ in range(n_of(220)):
            x = rng.uniform(-PLATE_X, SLOT_X)
            z = rng.uniform(0.0, PLATE_T)
            add(x, sign * SLOT_HALF_W, z, 48.0, 0)

    # ---- 12 个孔孔壁 ----
    for _ in range(n_of(1440)):
        hx, hy = BRACKET_HOLES[rng.randrange(len(BRACKET_HOLES))]
        a = rng.uniform(0.0, TWO_PI)
        z = rng.uniform(0.0, PLATE_T)
        add(hx + HOLE_R * math.cos(a), hy + HOLE_R * math.sin(a), z, 42.0, 0)

    # ---- 飞点（底板上空，不撑大包围盒）----
    for _ in range(outliers):
        x = rng.uniform(-60.0, 60.0)
        y = rng.uniform(-35.0, 25.0)
        z = rng.uniform(8.0, 28.0)
        add(x, y, z, rng.uniform(20.0, 80.0), 3)

    return rows


# ============================================================================
#  3) 焊缝深度图 weld_seam_depth.png + 反投影点云 weld_scan.xyz
# ============================================================================

DEPTH_W, DEPTH_H = 640, 480
DEPTH_SCALE = 0.02
DEPTH_OFFSET = 50.0
DEPTH_MM_PER_PX = 0.35
WELD_X0 = 320
PORE = (320, 165, 4.0, 6.5)          # cx, cy, 深 mm, sigma px
UNDERCUT_X = 297
UNDERCUT_Y0, UNDERCUT_Y1 = 240, 360


def depth_mm_at(x, y):
    """焊缝扫描深度模型（mm，相机坐标，值越大越远）。"""
    d = 240.0 + 0.04 * (x - 320) + 0.012 * (y - 240)
    dx = x - WELD_X0
    # 焊缝余高（更靠近相机 → 深度更小），沿 y 略有起伏
    d -= 9.0 * math.exp(-(dx * dx) / (2.0 * 13.0 * 13.0)) * (1.0 + 0.08 * math.sin(y * 0.07))
    # 气孔（凹坑 → 更深）
    d += PORE[2] * math.exp(-(((x - PORE[0]) ** 2 + (y - PORE[1]) ** 2) / (2.0 * PORE[3] ** 2)))
    # 咬边（沿焊缝的窄凹槽）
    if UNDERCUT_Y0 <= y <= UNDERCUT_Y1:
        wy = math.sin((y - UNDERCUT_Y0) / float(UNDERCUT_Y1 - UNDERCUT_Y0) * math.pi)
        d += 2.4 * math.exp(-((x - UNDERCUT_X) ** 2) / (2.0 * 3.0 ** 2)) * wy
    return d


def write_png_gray16(path, w, h, rows):
    raw = bytearray()
    pack_row = struct.Struct(">%dH" % w).pack
    for row in rows:
        raw.append(0)  # filter type 0 (None)
        raw += pack_row(*row)

    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 16, 0, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 6))
    png += chunk(b"IEND", b"")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(png)


def sample_weld_depth(rng):
    """返回 (rows_16bit, depth_rows_mm, weld_scan_rows, weld_scan_labels)."""
    raw_rows = []
    mm_rows = []
    for y in range(DEPTH_H):
        raw_row = []
        mm_row = []
        for x in range(DEPTH_W):
            d = depth_mm_at(x, y) + rng.gauss(0.0, 0.10)
            raw = int(round((d - DEPTH_OFFSET) / DEPTH_SCALE))
            raw = int(clamp(raw, 0, 65535))
            raw_row.append(raw)
            mm_row.append(raw * DEPTH_SCALE + DEPTH_OFFSET)
        raw_rows.append(raw_row)
        mm_rows.append(mm_row)

    # 反投影点云：每 4 像素取 1 点（160x120 = 19200 点）
    scan = []
    labels = []
    step = 4
    for py in range(2, DEPTH_H, step):
        for px in range(2, DEPTH_W, step):
            d = mm_rows[py][px]
            X = (px - DEPTH_W / 2.0) * DEPTH_MM_PER_PX
            Y = (py - DEPTH_H / 2.0) * DEPTH_MM_PER_PX
            Z = d
            label = 0
            # GT：气孔（像素圆域）/ 咬边（窄条）
            if (px - PORE[0]) ** 2 + (py - PORE[1]) ** 2 < 8.0 ** 2:
                label = 1
            elif UNDERCUT_Y0 <= py <= UNDERCUT_Y1 and abs(px - UNDERCUT_X) <= 4:
                label = 2
            inten = 58.0 + 18.0 * math.sin(X * 0.08) + 10.0 * math.cos(Y * 0.06)
            if label > 0:
                inten -= 20.0
            scan.append((X, Y, Z, clamp(inten, 0.0, 100.0), label))
            labels.append(label)
    return raw_rows, mm_rows, scan, labels


# ============================================================================
#  主流程
# ============================================================================

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=None, help="output dir (default: <repo>/samples/industrial)")
    ap.add_argument("--seed", type=int, default=SEED_DEFAULT)
    args = ap.parse_args()

    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.abspath(os.path.join(here, "..", ".."))
    out = os.path.abspath(args.out) if args.out else os.path.join(root, "samples", "industrial")
    gt_dir = os.path.join(out, "gt")
    os.makedirs(gt_dir, exist_ok=True)

    rng = random.Random(args.seed)
    gt = {
        "generator": "tools/synth/make_industrial_samples.py",
        "seed": args.seed,
        "unit": "mm",
        "note": "synthetic industrial inspection samples for CloudSentry functional testing; "
                "geometry is procedural, labels are exact by construction",
        "datasets": {},
    }

    # ---- 法兰管件 ----
    flange = sample_flange(rng)
    write_xyz_intensity(
        os.path.join(out, "flange_pipe.xyz"), flange,
        ["CloudSentry industrial test sample — flanged pipe spool (synthetic, unit mm)",
         "defect label 1: pit at theta=30deg z=55mm R=6mm depth=1.5mm",
         "defect label 2: scratch at theta=200deg z=35..65mm width=1.4mm depth=0.4mm"],
        header="x y z intensity")
    write_labels(os.path.join(gt_dir, "flange_pipe_labels.txt"), flange)
    write_outlier_mask(os.path.join(gt_dir, "flange_pipe_outliers.txt"), flange)
    gt["datasets"]["flange_pipe"] = {
        "path": "samples/industrial/flange_pipe.xyz",
        "format": "XYZ + intensity",
        "point_count": len(flange),
        "geometry": {
            "pipe_outer_radius": R_PIPE_OUT, "pipe_inner_radius": R_PIPE_IN,
            "pipe_z_range": [PIPE_Z0, PIPE_Z1],
            "flange_radius": R_FLANGE, "flange_thickness": FLANGE_T,
            "bolt_hole_count": BOLT_N, "bolt_pcd_radius": BOLT_PCD,
            "bolt_hole_radius": BOLT_R, "fillet_weld_leg": 4.0,
        },
        "defects": [
            {"label": 1, "type": "凹坑", "center_theta_deg": 30.0, "center_z": PIT_Z,
             "radius": PIT_R, "depth": PIT_D},
            {"label": 2, "type": "划痕", "theta_deg": 200.0, "z_range": [SCR_Z0, SCR_Z1],
             "width": 2 * SCR_HALF, "depth": SCR_D},
        ],
        "noise_sigma": 0.03, "outliers": 180,
        "gt_labels": "samples/industrial/gt/flange_pipe_labels.txt",
        "outlier_mask": "samples/industrial/gt/flange_pipe_outliers.txt",
        "gt_histogram": histogram(flange),
    }

    # ---- 8k PCD（同管件下采样，格式覆盖）----
    dec = rng.sample(flange, 8000)
    dec.sort(key=lambda r: (r[0], r[1], r[2]))
    write_pcd_ascii(os.path.join(out, "flange_pipe_8k.pcd"), dec)
    gt["datasets"]["flange_pipe_8k"] = {
        "path": "samples/industrial/flange_pipe_8k.pcd",
        "format": "PCD v0.7 ascii (x y z)",
        "point_count": len(dec),
        "note": "8000-point random subsample of flange_pipe.xyz, re-sorted by x",
    }

    # ---- 钣金支架 ----
    bracket = sample_bracket(rng)
    write_ply_ascii(os.path.join(out, "sheet_bracket.ply"), bracket,
                    "CloudSentry industrial test sample - stamped sheet-metal bracket (synthetic, mm)")
    write_labels(os.path.join(gt_dir, "sheet_bracket_labels.txt"), bracket)
    write_outlier_mask(os.path.join(gt_dir, "sheet_bracket_outliers.txt"), bracket)
    gt["datasets"]["sheet_bracket"] = {
        "path": "samples/industrial/sheet_bracket.ply",
        "format": "PLY ascii (x y z intensity)",
        "point_count": len(bracket),
        "geometry": {
            "plate_size": [2 * PLATE_X, 2 * PLATE_Y, PLATE_T],
            "bend_height": BEND_H, "bend_thickness": BEND_T,
            "hole_count": len(BRACKET_HOLES), "hole_radius": HOLE_R,
            "slot": {"depth": 12.0, "width": 2 * SLOT_HALF_W},
            "bbox_expected": [2 * PLATE_X, 2 * PLATE_Y + BEND_T, PLATE_T + BEND_H],
        },
        "defects": [
            {"label": 1, "type": "凹坑", "center_xy": list(BR_PIT), "radius": BR_PIT_R,
             "depth": BR_PIT_D},
            {"label": 2, "type": "划痕", "start_xy": list(SCR_A), "end_xy": list(SCR_B),
             "width": 2 * BR_SCR_HALF, "depth": BR_SCR_D},
        ],
        "noise_sigma": 0.025, "outliers": 100,
        "gt_labels": "samples/industrial/gt/sheet_bracket_labels.txt",
        "outlier_mask": "samples/industrial/gt/sheet_bracket_outliers.txt",
        "gt_histogram": histogram(bracket),
    }

    # ---- 配准对（稀疏支架 + 已知刚体变换）----
    reg_ref = sample_bracket(rng, scale=0.55, outliers=30, noise=0.03, with_defects=False)
    axis = (0.25, 0.45, 0.86)
    rot_deg = 10.0
    R = rodrigues(axis, math.radians(rot_deg))
    t = (6.0, -4.5, 8.0)
    cx = sum(p[0] for p in reg_ref) / len(reg_ref)
    cy = sum(p[1] for p in reg_ref) / len(reg_ref)
    cz = sum(p[2] for p in reg_ref) / len(reg_ref)
    c = (cx, cy, cz)
    # T_gt: p_src = R (p_ref - c) + c + t
    tx = c[0] - (R[0][0] * c[0] + R[0][1] * c[1] + R[0][2] * c[2]) + t[0]
    ty = c[1] - (R[1][0] * c[0] + R[1][1] * c[1] + R[1][2] * c[2]) + t[1]
    tz = c[2] - (R[2][0] * c[0] + R[2][1] * c[1] + R[2][2] * c[2]) + t[2]
    T_gt = [
        [R[0][0], R[0][1], R[0][2], tx],
        [R[1][0], R[1][1], R[1][2], ty],
        [R[2][0], R[2][1], R[2][2], tz],
        [0.0, 0.0, 0.0, 1.0],
    ]
    reg_src = []
    for (x, y, z, inten, _lab) in reg_ref:
        if rng.random() < 0.18:          # 视角遮挡，丢弃 18%
            continue
        px = x - c[0]
        py = y - c[1]
        pz = z - c[2]
        qx = R[0][0] * px + R[0][1] * py + R[0][2] * pz + c[0] + t[0]
        qy = R[1][0] * px + R[1][1] * py + R[1][2] * pz + c[1] + t[1]
        qz = R[2][0] * px + R[2][1] * py + R[2][2] * pz + c[2] + t[2]
        reg_src.append((qx + rng.gauss(0, 0.03), qy + rng.gauss(0, 0.03),
                        qz + rng.gauss(0, 0.03), inten, 0))
    write_xyz_intensity(os.path.join(out, "register_bracket_ref.xyz"), reg_ref,
                        ["CloudSentry registration pair - reference (target), sparse bracket",
                         "same object, pose A (unit mm)"], header="x y z intensity")
    write_xyz_intensity(os.path.join(out, "register_bracket_src.xyz"), reg_src,
                        ["CloudSentry registration pair - source (to be aligned)",
                         "pose B = T_gt * pose A, 18% occluded, sigma 0.03mm"], header="x y z intensity")
    gt["datasets"]["register_pair"] = {
        "ref": "samples/industrial/register_bracket_ref.xyz",
        "src": "samples/industrial/register_bracket_src.xyz",
        "ref_points": len(reg_ref), "src_points": len(reg_src),
        "rotation_axis": list(axis), "rotation_deg": rot_deg, "translation": list(t),
        "rotation_center": [cx, cy, cz],
        "T_gt_row_major": T_gt,
        "occlusion_ratio": 0.18, "noise_sigma": 0.03,
        "note": "T_gt maps source(reference frame A) to target; p_src = R*(p_ref-c)+c+t",
    }

    # ---- 焊缝深度图 + 反投影点云 ----
    raw_rows, mm_rows, scan, scan_labels = sample_weld_depth(rng)
    write_png_gray16(os.path.join(out, "weld_seam_depth.png"), DEPTH_W, DEPTH_H, raw_rows)
    with open(os.path.join(out, "weld_seam_depth.json"), "w", encoding="utf-8") as f:
        json.dump({"scale": DEPTH_SCALE, "offset": DEPTH_OFFSET,
                   "unit": "mm",
                   "note": "depth(mm) = raw * scale + offset; 640x480 16bit, synthetic weld seam"},
                  f, ensure_ascii=False)
        f.write("\n")
    write_xyz_intensity(os.path.join(out, "weld_scan.xyz"), scan,
                        ["CloudSentry weld seam scan - back-projected from weld_seam_depth.png (step 4 px, 0.35 mm/px)",
                         "defect label 1: pore near px(320,165); label 2: undercut at px x=297 y=240..360"],
                        header="x y z intensity")
    write_labels(os.path.join(gt_dir, "weld_scan_labels.txt"), scan)
    flat = [v for row in mm_rows for v in row]
    gt["datasets"]["weld_depth"] = {
        "path": "samples/industrial/weld_seam_depth.png",
        "sidecar": "samples/industrial/weld_seam_depth.json",
        "format": "PNG 16bit gray, 640x480",
        "scale": DEPTH_SCALE, "offset": DEPTH_OFFSET,
        "depth_mm_range": [min(flat), max(flat)],
        "weld_center_px": [WELD_X0, 240], "weld_ridge_height_mm": 9.0,
        "defects": [
            {"label": 1, "type": "气孔", "center_px": [PORE[0], PORE[1]],
             "radius_px": 8.0, "depth_mm": PORE[2]},
            {"label": 2, "type": "咬边", "x_px": UNDERCUT_X,
             "y_range_px": [UNDERCUT_Y0, UNDERCUT_Y1], "depth_mm": 2.4},
        ],
    }
    gt["datasets"]["weld_scan"] = {
        "path": "samples/industrial/weld_scan.xyz",
        "format": "XYZ + intensity (back-projected from weld_seam_depth.png)",
        "point_count": len(scan), "mm_per_px": DEPTH_MM_PER_PX,
        "gt_labels": "samples/industrial/gt/weld_scan_labels.txt",
        "gt_histogram": histogram(scan),
    }

    with open(os.path.join(out, "ground_truth.json"), "w", encoding="utf-8") as f:
        json.dump(gt, f, ensure_ascii=False, indent=2)
        f.write("\n")

    # ---- 控制台摘要 ----
    print("generated -> %s" % out)
    for name in ("flange_pipe", "flange_pipe_8k", "sheet_bracket", "register_pair",
                 "weld_depth", "weld_scan"):
        ds = gt["datasets"][name]
        if "point_count" in ds:
            print("  %-16s %7d pts   %s" % (name, ds["point_count"], ds["path"]))
        elif "ref_points" in ds:
            print("  %-16s %7d / %7d pts   %s" % (name, ds["ref_points"], ds["src_points"], ds["ref"]))
        else:
            print("  %-16s %dx%d   %s" % (name, DEPTH_W, DEPTH_H, ds["path"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
