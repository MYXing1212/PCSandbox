#!/usr/bin/env python3
"""train_seg_models.py — 训练「智能分割」页签的轻量深度学习模型并导出 ONNX。

模型（全部自研轻量结构，CPU 可训练/推理，ONNX 体积 < 2MB）：
  prompt_unet       PromptUNet   : U-Net 交互分割（输入 RGB+D+正点+负点+区域 7 通道 → 前景概率）
  prompt_aspp       PromptASPP  : 多尺度空洞卷积 ASPP 交互分割（7 通道，不同感受野结构）
  saliency_net      SaliencyNet : FPN 无提示显著性分割（4 通道 RGB+D → 主目标概率，可无提示自动分割）
  boundary_refiner  DeepRefine  : 边界细化网络（RGB+粗掩膜+D → 细化概率，作为分割后处理辅助）

数据：全程序化合成 AOI 风格场景（垫圈/圆盘/矩形/六边形/椭圆/多边形、拉丝/噪声背景、可选深度通道、
灰度图），每次按提示类型（点/矩形/圆/套索/组合）生成 7 通道输入与真值掩膜。训练在 CPU 上运行。

用法（需要 torch/onnx/onnxruntime/numpy，位于 out/dlpkgs 或 D 盘归档目录）：
  PYTHONPATH=<dlpkgs> python tools/train/train_seg_models.py --model all --steps 600
输出：models/segmentation/<file>.onnx + models/segmentation/seg_models.json
"""

from __future__ import annotations

import argparse
import json
import math
import os
import sys
import time

import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT_DIR = os.path.join(ROOT, "models", "segmentation")
RES = 160

# ---------------------------------------------------------------- 合成数据


def _grid(res: int):
    yy, xx = np.mgrid[0:res, 0:res].astype(np.float32)
    return (xx + 0.5) / res, (yy + 0.5) / res


X1, Y1 = _grid(RES)

BG_COLORS = np.array([
    [0.18, 0.20, 0.24], [0.14, 0.16, 0.20], [0.22, 0.24, 0.28], [0.28, 0.30, 0.34],
    [0.42, 0.45, 0.50], [0.50, 0.53, 0.58], [0.36, 0.38, 0.36], [0.56, 0.54, 0.50],
], dtype=np.float32)

OBJ_COLORS = np.array([
    [0.86, 0.50, 0.28], [0.93, 0.47, 0.16], [0.84, 0.28, 0.22], [0.23, 0.42, 0.78],
    [0.36, 0.55, 0.78], [0.20, 0.62, 0.38], [0.14, 0.62, 0.66], [0.90, 0.74, 0.22],
    [0.55, 0.36, 0.78], [0.78, 0.78, 0.80], [0.34, 0.34, 0.36], [0.92, 0.90, 0.86],
    [0.72, 0.36, 0.52], [0.48, 0.66, 0.26],
], dtype=np.float32)


def _dilate(mask: np.ndarray, iters: int = 1) -> np.ndarray:
    m = mask.copy()
    for _ in range(max(0, iters)):
        p = np.pad(m, 1, mode="edge")
        m = (p[:-2, 1:-1] | p[2:, 1:-1] | p[1:-1, :-2] | p[1:-1, 2:] |
             p[:-2, :-2] | p[:-2, 2:] | p[2:, :-2] | p[2:, 2:] | m)
    return m


def _erode(mask: np.ndarray, iters: int = 1) -> np.ndarray:
    return ~_dilate(~mask, iters)


def _blur3(x: np.ndarray) -> np.ndarray:
    p = np.pad(x, 1, mode="edge")
    acc = (p[:-2, :-2] + p[:-2, 1:-1] + p[:-2, 2:] +
           p[1:-1, :-2] + 2.0 * p[1:-1, 1:-1] + p[1:-1, 2:] +
           p[2:, :-2] + p[2:, 1:-1] + p[2:, 2:]) / 10.0
    return acc


def _shape_mask(kind: str, cx: float, cy: float, r: float, x1, y1, rng):
    dx = x1 - cx
    dy = y1 - cy
    if kind == "ring":
        d = np.sqrt(dx * dx + dy * dy)
        rin = r * rng.uniform(0.34, 0.55)
        return (d <= r) & (d >= rin)
    if kind == "disc":
        return (dx * dx + dy * dy) <= r * r
    if kind == "ellipse":
        a = r
        b = r * rng.uniform(0.45, 0.85)
        ang = rng.uniform(0, math.pi)
        u = dx * math.cos(ang) + dy * math.sin(ang)
        v = -dx * math.sin(ang) + dy * math.cos(ang)
        return (u * u) / (a * a) + (v * v) / (b * b) <= 1.0
    if kind == "rect":
        w = r * rng.uniform(1.0, 1.7)
        h = r * rng.uniform(0.55, 1.2)
        return (np.abs(dx) <= w) & (np.abs(dy) <= h)
    if kind == "hex":
        d = np.zeros_like(dx)
        for k in range(6):
            a = math.radians(60 * k)
            d = np.maximum(d, dx * math.cos(a) + dy * math.sin(a))
        return d <= r * 0.9
    if kind == "poly":
        n = int(rng.integers(5, 8))
        # 径向多边形：按到中心距离与角度是否在星形半径内判定
        ang = np.arctan2(dy, dx)
        rad = np.sqrt(dx * dx + dy * dy)
        phase = rng.uniform(0, 2 * math.pi)
        rmax = r * rng.uniform(0.8, 1.0)
        r_bound = rmax * (0.78 + 0.22 * np.cos(n * (ang - phase)) ** 2)
        return rad <= r_bound
    # 兜底
    return (dx * dx + dy * dy) <= r * r


def make_scene(rng: np.random.Generator, res: int = RES, force_depth=None, force_gray=None):
    """生成一个 160x160 合成场景。返回 dict(rgb, depth, has_depth, masks, target)。"""
    bg = BG_COLORS[int(rng.integers(0, len(BG_COLORS)))].copy()
    bg = bg * rng.uniform(0.85, 1.15) + rng.normal(0, 0.02, 3).astype(np.float32)
    grad_dir = rng.uniform(0, 2 * math.pi)
    grad = 0.10 * ((X1 - 0.5) * math.cos(grad_dir) + (Y1 - 0.5) * math.sin(grad_dir))
    rgb = np.empty((res, res, 3), dtype=np.float32)
    rgb[...] = bg[None, None, :]
    rgb += grad[..., None]
    # 拉丝/纹理
    if rng.random() < 0.7:
        freq = rng.uniform(30, 110)
        phase = rng.uniform(0, 6.28)
        brush = 0.012 * np.sin(Y1 * freq + phase) + 0.008 * np.sin(X1 * freq * 0.37 + phase)
        rgb += brush[..., None]
    # 背景低频明暗
    rgb += (0.02 * np.sin(X1 * 6.0 + rng.uniform(0, 6)) * np.cos(Y1 * 5.0)).astype(np.float32)[..., None]

    has_depth = bool(rng.random() < 0.5) if force_depth is None else bool(force_depth)
    gray = bool(rng.random() < 0.28) if force_gray is None else bool(force_gray)
    depth = (0.5 + 0.10 * (X1 - 0.5) + 0.07 * (Y1 - 0.5)).astype(np.float32)

    n_obj = int(rng.integers(1, 6))
    cells = [(i, j) for i in range(3) for j in range(3)]
    rng.shuffle(cells)
    masks = []
    kinds = ["ring", "disc", "rect", "hex", "ellipse", "poly"]
    shape_weights = np.array([0.26, 0.16, 0.20, 0.16, 0.12, 0.10])
    same_color = rng.random() < 0.35
    shared_idx = int(rng.integers(0, len(OBJ_COLORS)))
    shared_depth = rng.uniform(-0.32, 0.32)
    for k in range(n_obj):
        ci, cj = cells[k]
        cx = (ci + 0.5) / 3 + rng.uniform(-0.055, 0.055)
        cy = (cj + 0.5) / 3 + rng.uniform(-0.055, 0.055)
        r = rng.uniform(0.075, 0.145)
        kind = kinds[int(rng.choice(len(kinds), p=shape_weights))]
        # 选一个与背景有对比的颜色
        for _try in range(6):
            col = OBJ_COLORS[int(rng.integers(0, len(OBJ_COLORS)))].copy()
            if abs(float(col.mean()) - float(bg.mean())) > 0.22:
                break
        if same_color and k > 0:
            col = OBJ_COLORS[shared_idx].copy()
        col = col * rng.uniform(0.88, 1.10) + rng.normal(0, 0.015, 3).astype(np.float32)
        m = _shape_mask(kind, cx, cy, r, X1, Y1, rng)
        if m.sum() < 30:
            continue
        # 明暗（径向 + 方向）
        ang = rng.uniform(0, 2 * math.pi)
        t = ((X1 - cx) * math.cos(ang) + (Y1 - cy) * math.sin(ang)) / max(r, 1e-3)
        shade = np.clip(1.0 - 0.20 * t, 0.62, 1.30)
        # 高光环
        highlight = 0.08 * np.exp(-((t + 0.55) ** 2) / 0.05)
        colmap = col[None, None, :] * (shade + highlight)[..., None]
        rgb = np.where(m[..., None], colmap, rgb)
        # 孔洞/倒角暗边（ring 的内孔由 mask 排除，保留背景）
        if kind == "ring":
            d = np.sqrt((X1 - cx) ** 2 + (Y1 - cy) ** 2)
            inner = (d <= r * 0.55) & (d >= r * 0.34) & m
            rgb = np.where(inner[..., None], rgb * 0.82, rgb)
        if has_depth:
            if same_color and k > 0:
                dd = shared_depth
            else:
                dd = rng.uniform(-0.32, 0.32)
            dmap = np.clip(0.5 + dd + 0.05 * ((X1 - cx) + (Y1 - cy)) / max(r, 1e-3), 0.05, 0.95)
            depth = np.where(m, dmap, depth)
        masks.append(m)

    if not masks:
        m = _shape_mask("disc", 0.5, 0.5, 0.16, X1, Y1, rng)
        rgb = np.where(m[..., None], np.array([0.86, 0.5, 0.28], dtype=np.float32), rgb)
        masks.append(m)

    # 噪声 & 对比度抖动
    rgb += rng.normal(0, 0.014, rgb.shape).astype(np.float32)
    rgb = np.clip(rgb * rng.uniform(0.92, 1.08), 0.0, 1.0)
    if gray:
        lum = 0.299 * rgb[..., 0] + 0.587 * rgb[..., 1] + 0.114 * rgb[..., 2]
        lum = np.clip(lum + rng.normal(0, 0.01, lum.shape).astype(np.float32), 0.0, 1.0)
        rgb = np.repeat(lum[..., None], 3, axis=2)

    if has_depth:
        depth += rng.normal(0, 0.008, depth.shape).astype(np.float32)
        if rng.random() < 0.25:
            ix = int(rng.integers(0, res - 12))
            iy = int(rng.integers(0, res - 12))
            depth[iy:iy + int(rng.integers(5, 12)), ix:ix + int(rng.integers(5, 12))] = 0.0
        depth = np.clip(depth, 0.0, 1.0)
    else:
        depth = np.zeros((res, res), dtype=np.float32)

    areas = [int(m.sum()) for m in masks]
    target = int(np.argmax(areas))
    return {"rgb": rgb.astype(np.float32), "depth": depth.astype(np.float32),
            "has_depth": has_depth, "masks": masks, "target": target,
            "gray": gray, "bg_lum": float(bg.mean())}


def _draw_disk(cx, cy, rad, res=RES):
    d2 = (X1 * res - cx) ** 2 + (Y1 * res - cy) ** 2
    return d2 <= rad * rad


def _region_mask(mode: str, target: np.ndarray, rng: np.random.Generator, res=RES):
    ys, xs = np.nonzero(target)
    x0, x1 = xs.min(), xs.max() + 1
    y0, y1 = ys.min(), ys.max() + 1
    cx, cy = (x0 + x1) * 0.5, (y0 + y1) * 0.5
    if mode == "rect":
        mx = rng.uniform(1.0, 7.0)
        my = rng.uniform(1.0, 7.0)
        rx0 = max(0.0, x0 - mx)
        rx1 = min(res - 1.0, x1 + mx)
        ry0 = max(0.0, y0 - my)
        ry1 = min(res - 1.0, y1 + my)
        return ((X1 * res >= rx0) & (X1 * res <= rx1) & (Y1 * res >= ry0) & (Y1 * res <= ry1)), \
               ("rect", rx0, ry0, rx1 - rx0, ry1 - ry0)
    if mode == "circle":
        r = 0.60 * math.hypot(x1 - x0, y1 - y0) + rng.uniform(2.0, 8.0)
        return _draw_disk(cx, cy, r, res), ("circle", cx / res, cy / res, r / res)
    # lasso：径向抖动多边形（凸）
    dx = X1 * res - cx
    dy = Y1 * res - cy
    ang = np.arctan2(dy, dx)
    rad = np.sqrt(dx * dx + dy * dy)
    r0 = 0.60 * max(x1 - x0, y1 - y0) + rng.uniform(3.0, 9.0)
    phase = rng.uniform(0, 6.28)
    r_bound = r0 * (0.92 + 0.10 * np.sin(3 * ang + phase) + 0.05 * np.sin(5 * ang + phase * 0.7))
    return rad <= r_bound, ("lasso",)


def make_sample(rng: np.random.Generator, kind: str, res: int = RES):
    """按模型类型生成一条训练样本 (x: [C,res,res], y: [res,res])。"""
    sc = make_scene(rng, res)
    rgb, depth = sc["rgb"], sc["depth"]
    target = sc["masks"][sc["target"]].astype(np.float32)

    if kind in ("unet", "aspp"):
        pos = np.zeros((res, res), dtype=np.float32)
        neg = np.zeros((res, res), dtype=np.float32)
        region = np.zeros((res, res), dtype=np.float32)
        ys, xs = np.nonzero(target > 0.5)
        mode = rng.random()
        use_region = mode < 0.55
        use_points = mode >= 0.35
        if not use_region and not use_points:
            use_points = True
        if use_points:
            npos = int(rng.integers(1, 3))
            for _ in range(npos):
                p = int(rng.integers(0, len(ys)))
                px, py = xs[p] + 0.5, ys[p] + 0.5
                pos = np.maximum(pos, _draw_disk(px, py, 2.6, res))
            if rng.random() < 0.45:
                other = target < 0.5
                for _ in range(int(rng.integers(1, 3))):
                    # 优先落在其他物体/背景上，且远离目标
                    oy, ox = np.nonzero(other)
                    for _try in range(10):
                        q = int(rng.integers(0, len(oy)))
                        if (ox[q] - xs.mean()) ** 2 + (oy[q] - ys.mean()) ** 2 > 14 ** 2:
                            break
                    neg = np.maximum(neg, _draw_disk(ox[q] + 0.5, oy[q] + 0.5, 2.6, res))
        if use_region:
            rmode = ["rect", "rect", "circle", "lasso"][int(rng.integers(0, 4))]
            rm, _ = _region_mask(rmode, target, rng, res)
            region = rm.astype(np.float32)
            if rng.random() < 0.5:
                for _ in range(int(rng.integers(1, 3))):
                    p = int(rng.integers(0, len(ys)))
                    pos = np.maximum(pos, _draw_disk(xs[p] + 0.5, ys[p] + 0.5, 2.6, res))
        x = np.stack([rgb[..., 0], rgb[..., 1], rgb[..., 2], depth, pos, neg, region], axis=0)
        return x.astype(np.float32), target

    if kind == "saliency":
        # 无提示显著性：目标 = 面积最大的物体（主目标）
        x = np.concatenate([rgb, depth[..., None]], axis=2).transpose(2, 0, 1)
        return x.astype(np.float32), target

    if kind == "refiner":
        coarse = target.copy()
        r = rng.random()
        if r < 0.25:
            coarse = _dilate(coarse > 0.5, int(rng.integers(1, 4))).astype(np.float32)
        elif r < 0.5:
            coarse = _erode(coarse > 0.5, int(rng.integers(1, 4))).astype(np.float32)
        elif r < 0.75:
            coarse = _blur3(_blur3(coarse))
            coarse = (coarse > rng.uniform(0.35, 0.65)).astype(np.float32)
        else:
            dx, dy = int(rng.integers(-3, 4)), int(rng.integers(-3, 4))
            coarse = np.roll(np.roll(coarse, dx, axis=1), dy, axis=0)
            if rng.random() < 0.5:
                coarse = _dilate(coarse > 0.5, 1).astype(np.float32)
        coarse += rng.normal(0, 0.03, coarse.shape).astype(np.float32)
        coarse = np.clip(coarse, 0.0, 1.0)
        x = np.stack([rgb[..., 0], rgb[..., 1], rgb[..., 2], coarse, depth], axis=0)
        return x.astype(np.float32), target

    raise ValueError(kind)


def make_batch(rng, kind: str, batch: int):
    xs, ys = [], []
    for _ in range(batch):
        x, y = make_sample(rng, kind)
        xs.append(x)
        ys.append(y)
    return torch.from_numpy(np.stack(xs)), torch.from_numpy(np.stack(ys))[:, None]


# ---------------------------------------------------------------- 模型


def dsep(cin: int, cout: int, stride: int = 1) -> nn.Sequential:
    return nn.Sequential(
        nn.Conv2d(cin, cin, 3, stride, 1, groups=cin, bias=False),
        nn.BatchNorm2d(cin),
        nn.ReLU(inplace=True),
        nn.Conv2d(cin, cout, 1, bias=False),
        nn.BatchNorm2d(cout),
        nn.ReLU(inplace=True),
    )


class PromptUNet(nn.Module):
    def __init__(self, in_ch: int = 7, base: int = 16):
        super().__init__()
        b = base
        self.stem = nn.Sequential(nn.Conv2d(in_ch, b, 3, 2, 1, bias=False), nn.BatchNorm2d(b), nn.ReLU(inplace=True))
        self.e1 = dsep(b, b * 2, 2)
        self.e2 = dsep(b * 2, b * 3, 2)
        self.e3 = dsep(b * 3, b * 4, 2)
        self.mid = nn.Sequential(dsep(b * 4, b * 4), dsep(b * 4, b * 4))
        self.d1 = nn.Sequential(dsep(b * 4 + b * 3, b * 3), dsep(b * 3, b * 2))
        self.d2 = nn.Sequential(dsep(b * 2 + b * 2, b * 2), dsep(b * 2, b + 8))
        self.d3 = nn.Sequential(dsep(b + 8 + b, b + 8), dsep(b + 8, b))
        self.head = nn.Sequential(nn.Conv2d(b, b, 3, 1, 1), nn.ReLU(inplace=True), nn.Conv2d(b, 1, 1))

    def forward(self, x):
        s = self.stem(x)            # 80
        e1 = self.e1(s)             # 40
        e2 = self.e2(e1)            # 20
        e3 = self.e3(e2)            # 10
        m = self.mid(e3)
        u1 = F.interpolate(m, scale_factor=2, mode="nearest")
        u1 = self.d1(torch.cat([u1, e2], dim=1))
        u2 = F.interpolate(u1, scale_factor=2, mode="nearest")
        u2 = self.d2(torch.cat([u2, e1], dim=1))
        u3 = F.interpolate(u2, scale_factor=2, mode="nearest")
        u3 = self.d3(torch.cat([u3, s], dim=1))
        u4 = F.interpolate(u3, scale_factor=2, mode="nearest")
        return torch.sigmoid(self.head(u4))


class PromptASPP(nn.Module):
    """多尺度空洞卷积 ASPP 编码 + 轻量 FPN 解码（与 U-Net 不同感受野结构）。"""

    def __init__(self, in_ch: int = 7, base: int = 20):
        super().__init__()
        b = base
        self.stem = nn.Sequential(nn.Conv2d(in_ch, b - 4, 3, 2, 1, bias=False), nn.BatchNorm2d(b - 4), nn.ReLU(inplace=True))
        self.enc = dsep(b - 4, b, 2)  # 40x40
        self.b0 = nn.Sequential(nn.Conv2d(b, b, 1, bias=False), nn.BatchNorm2d(b), nn.ReLU(inplace=True))
        self.b1 = nn.Sequential(nn.Conv2d(b, b, 3, 1, 1, groups=b, dilation=1, bias=False), nn.BatchNorm2d(b), nn.ReLU(inplace=True))
        self.b2 = nn.Sequential(nn.Conv2d(b, b, 3, 1, 2, groups=b, dilation=2, bias=False), nn.BatchNorm2d(b), nn.ReLU(inplace=True))
        self.b3 = nn.Sequential(nn.Conv2d(b, b, 3, 1, 4, groups=b, dilation=4, bias=False), nn.BatchNorm2d(b), nn.ReLU(inplace=True))
        self.b4 = nn.Sequential(nn.Conv2d(b, b, 3, 1, 8, groups=b, dilation=8, bias=False), nn.BatchNorm2d(b), nn.ReLU(inplace=True))
        self.fuse = nn.Sequential(nn.Conv2d(b * 6, b * 2, 1, bias=False), nn.BatchNorm2d(b * 2), nn.ReLU(inplace=True))
        self.dec80 = nn.Sequential(dsep(b * 2 + (b - 4), b + 8), dsep(b + 8, b + 8))
        self.head = nn.Sequential(nn.Conv2d(b + 8, b + 8, 3, 1, 1), nn.ReLU(inplace=True), nn.Conv2d(b + 8, 1, 1))

    def forward(self, x):
        s = self.stem(x)            # 80
        e = self.enc(s)             # 40
        g = e.mean(dim=(2, 3), keepdim=True).expand_as(e)
        a = torch.cat([self.b0(e), self.b1(e), self.b2(e), self.b3(e), self.b4(e), g], dim=1)
        f = self.fuse(a)
        u = F.interpolate(f, scale_factor=2, mode="nearest")
        u = self.dec80(torch.cat([u, s], dim=1))
        u = F.interpolate(u, scale_factor=2, mode="nearest")
        return torch.sigmoid(self.head(u))


class SaliencyFPN(nn.Module):
    """无提示显著性 FPN：4 通道（RGB+D）→ 主目标概率。"""

    def __init__(self, in_ch: int = 4, base: int = 16):
        super().__init__()
        b = base
        self.s1 = nn.Sequential(nn.Conv2d(in_ch, b, 3, 2, 1, bias=False), nn.BatchNorm2d(b), nn.ReLU(inplace=True))
        self.c2 = dsep(b, b * 2, 2)
        self.c3 = dsep(b * 2, b * 3, 2)
        self.c4 = dsep(b * 3, b * 4, 2)
        self.l4 = nn.Conv2d(b * 4, b * 2, 1)
        self.l3 = nn.Conv2d(b * 3, b * 2, 1)
        self.l2 = nn.Conv2d(b * 2, b * 2, 1)
        self.l1 = nn.Conv2d(b, b * 2, 1)
        self.p3 = nn.Sequential(nn.Conv2d(b * 2, b * 2, 3, 1, 1, bias=False), nn.BatchNorm2d(b * 2), nn.ReLU(inplace=True))
        self.p2 = nn.Sequential(nn.Conv2d(b * 2, b * 2, 3, 1, 1, bias=False), nn.BatchNorm2d(b * 2), nn.ReLU(inplace=True))
        self.p1 = nn.Sequential(nn.Conv2d(b * 2, b * 2, 3, 1, 1, bias=False), nn.BatchNorm2d(b * 2), nn.ReLU(inplace=True))
        self.head = nn.Sequential(nn.Conv2d(b * 2, b, 3, 1, 1), nn.ReLU(inplace=True), nn.Conv2d(b, 1, 1))

    def forward(self, x):
        c1 = self.s1(x)
        c2 = self.c2(c1)
        c3 = self.c3(c2)
        c4 = self.c4(c3)
        p4 = self.l4(c4)
        p3 = self.p3(self.l3(c3) + F.interpolate(p4, scale_factor=2, mode="nearest"))
        p2 = self.p2(self.l2(c2) + F.interpolate(p3, scale_factor=2, mode="nearest"))
        p1 = self.p1(self.l1(c1) + F.interpolate(p2, scale_factor=2, mode="nearest"))
        out = F.interpolate(p1, scale_factor=2, mode="nearest")
        return torch.sigmoid(self.head(out))


# ---------------------------------------------------------------- 训练 / 导出


SPECS = {
    "prompt_unet": {"file": "prompt_unet.onnx", "gen": "unet", "cls": PromptUNet, "in_ch": 7},
    "prompt_aspp": {"file": "prompt_aspp.onnx", "gen": "aspp", "cls": PromptASPP, "in_ch": 7},
    "saliency_net": {"file": "saliency_net.onnx", "gen": "saliency", "cls": SaliencyFPN, "in_ch": 4},
    "boundary_refiner": {"file": "boundary_refiner.onnx", "gen": "refiner", "cls": PromptUNet, "in_ch": 5},
}


def dice_loss(prob, target):
    inter = (prob * target).sum(dim=(1, 2, 3))
    denom = prob.sum(dim=(1, 2, 3)) + target.sum(dim=(1, 2, 3)) + 1e-6
    return 1.0 - (2.0 * inter + 1e-6) / denom


def evaluate(model, kind: str, val_x, val_y):
    model.eval()
    with torch.no_grad():
        p = model(val_x)
    inter = ((p > 0.5) & (val_y > 0.5)).sum(dim=(1, 2, 3)).float()
    union = ((p > 0.5) | (val_y > 0.5)).sum(dim=(1, 2, 3)).float()
    iou = float(((inter + 1e-6) / (union + 1e-6)).mean())
    model.train()
    return iou


def train_one(name: str, steps: int, batch: int, seed: int, lr: float):
    spec = SPECS[name]
    torch.manual_seed(seed)
    np.random.seed(seed)
    model = spec["cls"](in_ch=spec["in_ch"])
    nparams = sum(p.numel() for p in model.parameters())
    rng = np.random.default_rng(seed)
    vrng = np.random.default_rng(seed + 777)
    val_x, val_y = make_batch(vrng, spec["gen"], 24)
    opt = torch.optim.AdamW(model.parameters(), lr=lr, weight_decay=1e-4)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=steps, eta_min=lr * 0.05)
    t0 = time.time()
    best_iou = -1.0
    best_state = None
    running = 0.0
    for step in range(1, steps + 1):
        xb, yb = make_batch(rng, spec["gen"], batch)
        opt.zero_grad()
        prob = model(xb)
        loss = F.binary_cross_entropy(prob.clamp(1e-5, 1 - 1e-5), yb) + 0.5 * dice_loss(prob, yb).mean()
        loss.backward()
        opt.step()
        sched.step()
        running += float(loss.item())
        if step % 50 == 0 or step == 1:
            iou = evaluate(model, spec["gen"], val_x, val_y)
            if iou > best_iou:
                best_iou = iou
                best_state = {k: v.detach().clone() for k, v in model.state_dict().items()}
            elapsed = time.time() - t0
            print(f"[{name}] step {step}/{steps} loss={running / 50:.4f} val_iou={iou:.3f} "
                  f"best={best_iou:.3f} params={nparams} {elapsed:.0f}s ({elapsed / step:.2f}s/step)", flush=True)
            running = 0.0
    if best_state is not None:
        model.load_state_dict(best_state)
    model.eval()
    os.makedirs(OUT_DIR, exist_ok=True)
    onnx_path = os.path.join(OUT_DIR, spec["file"])
    dummy = torch.zeros(1, spec["in_ch"], RES, RES)
    torch.onnx.export(model, dummy, onnx_path, input_names=["image"], output_names=["prob"],
                      opset_version=13, do_constant_folding=True, dynamo=False)
    size = os.path.getsize(onnx_path)
    # ONNX Runtime 一致性校验
    ort_ok = None
    try:
        import onnxruntime as ort
        sess = ort.InferenceSession(onnx_path, providers=["CPUExecutionProvider"])
        with torch.no_grad():
            pt = model(val_x[:2]).numpy()
        outs = [sess.run(["prob"], {"image": val_x[i:i + 1].numpy()})[0] for i in range(2)]
        o = np.concatenate(outs, axis=0)
        ort_ok = float(np.abs(pt - o).max())
    except Exception as exc:  # pragma: no cover
        print("ort verify skipped:", exc, flush=True)
    print(f"[{name}] exported {onnx_path} ({size} bytes) best_val_iou={best_iou:.3f} ort_maxdiff={ort_ok}", flush=True)
    return {"id": name, "file": spec["file"], "bytes": size, "params": nparams, "in_ch": spec["in_ch"],
            "val_iou": round(best_iou, 4), "input_size": RES}


DEFAULT_META = {
    "prompt_unet": {
        "display": "PromptUNet（U-Net 交互分割）", "short": "PromptUNet", "kind": "prompt",
        "description": "轻量 U-Net 编码-解码 + 跳跃连接：RGB/灰度 + 深度 + 正/负点 + 区域提示 → 前景概率；"
                       "训练域为合成工业场景（垫圈/圆盘/矩形/六边形/椭圆/多边形 + 拉丝背景）。",
    },
    "prompt_aspp": {
        "display": "PromptASPP（多尺度空洞卷积）", "short": "PromptASPP", "kind": "prompt",
        "description": "多尺度空洞卷积（rate 1/2/4/8 + 全局池化）聚合上下文 + 轻量解码：对小目标与多相似目标更稳。",
    },
    "saliency_net": {
        "display": "SaliencyNet（无提示显著性）", "short": "SaliencyNet", "kind": "saliency",
        "description": "FPN 无提示显著性分割（RGB+深度）：预测画面主目标；有提示时按提示挑选主目标，"
                       "无提示时可自动给出候选区域。",
    },
    "boundary_refiner": {
        "display": "DeepRefine（边界细化）", "short": "DeepRefine", "kind": "refiner",
        "description": "边界细化网络（RGB+粗掩膜+深度）：对任意主模型输出的掩膜做边缘贴合修正，作为后处理辅助。",
    },
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--model", default="all", choices=["all", *SPECS.keys()])
    ap.add_argument("--steps", type=int, default=500)
    ap.add_argument("--batch", type=int, default=16)
    ap.add_argument("--seed", type=int, default=20261229)
    ap.add_argument("--lr", type=float, default=2e-3)
    args = ap.parse_args()
    torch.set_num_threads(max(1, min(16, os.cpu_count() or 4)))
    names = list(SPECS.keys()) if args.model == "all" else [args.model]
    infos = {}
    for i, name in enumerate(names):
        infos[name] = train_one(name, args.steps, args.batch, args.seed + i * 101, args.lr)
    meta_path = os.path.join(OUT_DIR, "seg_models.json")
    existing = {"schema": "pcdv.seg.models/1", "models": []}
    if os.path.exists(meta_path):
        try:
            existing = json.load(open(meta_path, encoding="utf-8"))
        except Exception:
            pass
    by_id = {m["id"]: m for m in existing.get("models", [])}
    for name, info in infos.items():
        m = dict(info)
        m.update(DEFAULT_META[name])
        by_id[name] = m
    order = list(SPECS.keys())
    existing["models"] = [by_id[k] for k in order if k in by_id]
    existing["updated"] = time.strftime("%Y-%m-%d %H:%M:%S")
    with open(meta_path, "w", encoding="utf-8") as f:
        json.dump(existing, f, ensure_ascii=False, indent=2)
    print("registry written:", meta_path, flush=True)


if __name__ == "__main__":
    main()
