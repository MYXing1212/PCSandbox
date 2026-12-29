#!/usr/bin/env python3
"""gen_seg_samples.py — 生成「智能分割」样例图像（RGB / 灰度 / 深度+RGB）。

只依赖 numpy 与标准库（zlib/struct 手写 PNG，不依赖 Pillow/OpenCV）。
2x 超采样绘制后下采样得到抗锯齿边缘，叠加轻微传感器噪声模拟工业相机。

用法：
    PYTHONPATH=out/dlpkgs python tools/synth/gen_seg_samples.py
输出（samples/seg/）：
    panel_rgb.png    960x640 RGB  铜垫圈 x6（相似目标）+ 蓝六角螺栓 x2 + 绿色 PCB
    panel_gray.png   800x600 灰度 浅灰圆盘 x4 + 深灰方块 x2 + 亮白椭圆
    parts_rgb.png    800x600 RGB  橙色方块 x4（近景 3 + 远景 1）+ 蓝色方块 x1
    parts_depth.png  800x600 16bit 深度图（mm = raw * 0.02 + 200）
    parts_depth.json 标定 sidecar {"scale":0.02,"offset":200}
"""

from __future__ import annotations

import json
import os
import struct
import zlib

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT_DIR = os.path.join(ROOT, "samples", "seg")

SS = 2  # 超采样倍数


def write_png(path: str, arr: np.ndarray) -> None:
    arr = np.ascontiguousarray(arr)
    if arr.dtype == np.uint8 and arr.ndim == 2:
        color_type, bit = 0, 8
        rows = [arr[y].tobytes() for y in range(arr.shape[0])]
    elif arr.dtype == np.uint8 and arr.ndim == 3 and arr.shape[2] == 3:
        color_type, bit = 2, 8
        rows = [arr[y].tobytes() for y in range(arr.shape[0])]
    elif arr.dtype == np.uint16 and arr.ndim == 2:
        color_type, bit = 0, 16
        be = arr.astype(">u2")
        rows = [be[y].tobytes() for y in range(arr.shape[0])]
    else:
        raise ValueError(f"不支持的图像数组: {arr.dtype} {arr.shape}")

    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(
            ">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    h, w = arr.shape[0], arr.shape[1]
    ihdr = struct.pack(">IIBBBBB", w, h, bit, color_type, 0, 0, 0)
    raw = b"".join(b"\x00" + r for r in rows)
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
           + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(png)


class Canvas:
    """2x 超采样的浮点 RGB 画布（值域 0..255）。"""

    def __init__(self, w: int, h: int):
        self.w, self.h = w, h
        self.W, self.H = w * SS, h * SS
        yy, xx = np.mgrid[0:self.H, 0:self.W].astype(np.float32)
        self.X = (xx + 0.5) / SS
        self.Y = (yy + 0.5) / SS
        self.img = np.zeros((self.H, self.W, 3), dtype=np.float32)

    def background_gradient(self, top, bottom, noise_amp=0.0, seed=1):
        v = (self.Y / self.h).astype(np.float32)[..., None]
        top = np.array(top, dtype=np.float32)
        bottom = np.array(bottom, dtype=np.float32)
        self.img[...] = top * (1 - v) + bottom * v

    def blend(self, alpha: np.ndarray, color) -> None:
        a = np.clip(alpha, 0.0, 1.0).astype(np.float32)[..., None]
        c = np.asarray(color, dtype=np.float32)
        self.img = self.img * (1 - a) + c * a

    def disc_alpha(self, cx, cy, r, inner=0.0, edge=0.8):
        d = np.sqrt((self.X - cx) ** 2 + (self.Y - cy) ** 2)
        outer = np.clip((r - d) / edge + 0.5, 0.0, 1.0)
        if inner > 0:
            hole = np.clip((d - inner) / edge + 0.5, 0.0, 1.0)
            return outer * hole
        return outer

    def rect_alpha(self, x0, y0, x1, y1, edge=0.8):
        ax = np.clip((self.X - x0) / edge + 0.5, 0, 1) * np.clip((x1 - self.X) / edge + 0.5, 0, 1)
        ay = np.clip((self.Y - y0) / edge + 0.5, 0, 1) * np.clip((y1 - self.Y) / edge + 0.5, 0, 1)
        return ax * ay

    def hex_alpha(self, cx, cy, r, edge=0.8):
        # 尖顶六边形（内积法，近似 AA）
        d = np.zeros_like(self.X)
        for k in range(6):
            ang = np.deg2rad(60 * k)
            d = np.maximum(d, (self.X - cx) * np.cos(ang) + (self.Y - cy) * np.sin(ang) - r * 0.866)
        return np.clip(-d / edge + 0.5, 0.0, 1.0)

    def shade_color(self, base, cx, cy, radius, strength=0.28):
        nx = (self.X - cx) / max(radius, 1.0)
        ny = (self.Y - cy) / max(radius, 1.0)
        s = np.clip(1.0 - strength * (nx * 0.55 + ny * 0.75), 0.55, 1.35)[..., None]
        return np.asarray(base, dtype=np.float32) * s

    def finish_rgb(self, noise=3.0, seed=7):
        h, w = self.h, self.w
        img = self.img.reshape(h, SS, w, SS, 3).mean(axis=(1, 3))
        if noise > 0:
            rng = np.random.default_rng(seed)
            img = img + rng.normal(0.0, noise, img.shape).astype(np.float32)
        return np.clip(np.rint(img), 0, 255).astype(np.uint8)


def gen_panel_rgb() -> None:
    """铜垫圈 x6（相似目标）+ 蓝六角螺栓 x2 + 绿色 PCB x1，深灰拉丝输送带背景。"""
    W, H = 960, 640
    c = Canvas(W, H)
    c.background_gradient((46, 52, 62), (30, 35, 43))
    # 拉丝纹理：横向细纹 + 低频明暗
    brush = 2.2 * np.sin(c.Y * 1.7) + 1.4 * np.sin(c.Y * 0.53 + 1.1) + 1.1 * np.sin(c.Y * 4.1)
    low = 4.0 * np.sin(c.X * 0.012) * np.cos(c.Y * 0.01)
    c.img += (brush + low)[..., None]

    # 背景上的轻微油渍/阴影斑（增加分割难度，避免"纯色背景"作弊）
    rng0 = np.random.default_rng(11)
    for _ in range(12):
        sx, sy = rng0.uniform(0, W), rng0.uniform(0, H)
        sr = rng0.uniform(40, 110)
        a = 0.05 * np.exp(-((c.X - sx) ** 2 + (c.Y - sy) ** 2) / (2 * sr * sr))
        c.img *= (1.0 - a)[..., None]

    # 铜垫圈（外径 42，内孔 17）
    washers = [(170, 160), (380, 140), (600, 172), (800, 152), (282, 470), (626, 462)]
    for i, (cx, cy) in enumerate(washers):
        R, r = 42.0, 17.0
        ring = c.disc_alpha(cx, cy, R, inner=r, edge=1.0)
        col = c.shade_color((206, 128, 72), cx, cy, R, 0.30)
        # 顶部高光弧
        ang = np.arctan2(c.Y - cy, c.X - cx)
        hl = 0.16 * np.exp(-((ang + 2.25) ** 2) / 0.22) * c.disc_alpha(cx, cy, R - 5, inner=r + 4)
        col = col + hl[..., None] * np.array([70, 55, 35], dtype=np.float32)
        c.blend(ring, col)
        # 外缘倒角暗边 + 内孔亮边
        edge_dark = c.disc_alpha(cx, cy, R, inner=R - 2.4, edge=0.9)
        c.blend(edge_dark * 0.45, (96, 58, 32))
        inner_lip = c.disc_alpha(cx, cy, r + 3.0, inner=r, edge=0.9)
        c.blend(inner_lip * 0.50, (238, 186, 132))
        # 内孔阴影（壁面，非背景）：只压暗靠内孔的一圈
        bore = c.disc_alpha(cx, cy, r, inner=max(0.0, r - 3.5), edge=0.6)
        c.blend(bore * 0.35, (60, 36, 22))

    # 蓝六角螺栓 x2（尖顶六边形 + 中心圆）
    for cx, cy in [(92, 342), (846, 362)]:
        R = 40.0
        hexa = c.hex_alpha(cx, cy, R, edge=1.2)
        col = c.shade_color((72, 112, 176), cx, cy, R, 0.24)
        c.blend(hexa, col)
        rim = np.clip(c.hex_alpha(cx, cy, R, edge=1.2) - c.hex_alpha(cx, cy, R - 3.2, edge=1.0), 0, 1)
        c.blend(rim * 0.55, (36, 58, 96))
        core = c.disc_alpha(cx, cy, 13.0, edge=0.9)
        c.blend(core, c.shade_color((132, 164, 210), cx, cy, 14, 0.25))
        c.blend(c.disc_alpha(cx, cy, 13.0, inner=11.0, edge=0.6) * 0.6, (40, 62, 102))

    # 绿色 PCB（矩形 + 金色焊盘 + 芯片）
    x0, y0, x1, y1 = 432, 424, 578, 504
    board = c.rect_alpha(x0, y0, x1, y1, edge=1.0)
    c.blend(board, c.shade_color((46, 132, 86), (x0 + x1) / 2, (y0 + y1) / 2, 90, 0.16))
    border = np.clip(c.rect_alpha(x0, y0, x1, y1) - c.rect_alpha(x0 + 4, y0 + 4, x1 - 4, y1 - 4), 0, 1)
    c.blend(border * 0.5, (188, 214, 168))
    chip = c.rect_alpha(470, 446, 522, 486, edge=0.8)
    c.blend(chip, (38, 40, 46))
    for px in (478, 492, 506):
        for py in (450, 480):
            c.blend(c.rect_alpha(px, py - 2, px + 6, py + 2, edge=0.6), (214, 182, 78))
    for px in (476, 500, 524):
        c.blend(c.disc_alpha(px + 6, 434, 4.0, edge=0.6), (218, 190, 86))

    img = c.finish_rgb(noise=3.2, seed=3)
    write_png(os.path.join(OUT_DIR, "panel_rgb.png"), img)


def gen_panel_gray() -> None:
    """灰度图：4 个浅灰圆盘（相似）+ 2 个深灰方块 + 1 个亮白椭圆。"""
    W, H = 800, 600
    c = Canvas(W, H)
    c.background_gradient((58, 58, 58), (34, 34, 34))
    c.img += (2.4 * np.sin(c.Y * 1.3) + 1.5 * np.cos(c.X * 0.02))[..., None]

    discs = [(150, 150), (350, 135), (560, 165), (200, 430)]
    for cx, cy in discs:
        R = 46.0
        alpha = c.disc_alpha(cx, cy, R, edge=1.0)
        col = c.shade_color((196, 196, 196), cx, cy, R, 0.30)
        c.blend(alpha, col)
        rim = c.disc_alpha(cx, cy, R, inner=R - 3.0, edge=0.8)
        c.blend(rim * 0.45, (110, 110, 110))
        # 中心小孔（深色）
        c.blend(c.disc_alpha(cx, cy, 11.0, inner=8.0, edge=0.7) * 0.85, (48, 48, 48))

    for cx, cy in [(610, 430), (710, 320)]:
        a = c.rect_alpha(cx - 32, cy - 32, cx + 32, cy + 32, edge=1.0)
        c.blend(a, c.shade_color((86, 86, 86), cx, cy, 45, 0.22))

    # 亮白椭圆（干扰项）
    ex, ey = 470, 480
    d = np.sqrt(((c.X - ex) / 58.0) ** 2 + ((c.Y - ey) / 26.0) ** 2)
    ell = np.clip((1.0 - d) * 30.0 + 0.5, 0.0, 1.0)
    c.blend(ell, c.shade_color((232, 232, 232), ex, ey, 58, 0.15))

    img = c.finish_rgb(noise=2.6, seed=5)
    gray = np.clip(np.rint(img @ np.array([0.299, 0.587, 0.114], dtype=np.float32)), 0, 255).astype(np.uint8)
    write_png(os.path.join(OUT_DIR, "panel_gray.png"), gray)


def gen_parts_depth_rgb() -> None:
    """深度+RGB：4 个同色橙色方块（近景 3 + 远景 1）+ 蓝色方块；深度图 16bit。

    期望：点选近景橙块 → 相似目标只找另外 2 个近景橙块（排除远景橙块/蓝色块）；
    若深度权重置 0，则远景橙块会被当作相似目标（4 个橙色实例）。
    """
    W, H = 800, 600
    c = Canvas(W, H)
    c.background_gradient((116, 126, 140), (86, 96, 110))
    c.img += (2.0 * np.sin(c.X * 0.02) + 1.2 * np.cos(c.Y * 0.025))[..., None]

    blocks = [  # (x0,y0,x1,y1,color,depth_mm)
        (92, 108, 192, 174, (224, 118, 48), 300.0),
        (300, 96, 400, 162, (224, 118, 48), 302.0),
        (556, 112, 656, 178, (224, 118, 48), 298.0),
        (338, 392, 438, 458, (224, 118, 48), 486.0),   # 远景同色（深度不同）
        (614, 386, 714, 452, (62, 108, 186), 304.0),   # 蓝色干扰
    ]
    depth = np.full((c.H, c.W), 0.0, dtype=np.float32)
    # 背景平面：随 X/Y 缓变的倾斜面（mm）
    depth[...] = 600.0 + 0.05 * (c.X - W / 2) + 0.03 * (c.Y - H / 2)

    for (x0, y0, x1, y1, color, dm) in blocks:
        a = c.rect_alpha(x0, y0, x1, y1, edge=1.0)
        col = c.shade_color(color, (x0 + x1) / 2, (y0 + y1) / 2, 60, 0.18)
        c.blend(a, col)
        # 倒角亮边与投影
        edge = np.clip(c.rect_alpha(x0, y0, x1, y1) - c.rect_alpha(x0 + 3, y0 + 3, x1 - 3, y1 - 3), 0, 1)
        c.blend(edge * 0.35, tuple(int(v * 1.25) for v in color))
        depth = depth * (1 - a) + dm * a

    # 深度噪声（raw 单位 0.02mm：±3 raw ≈ ±0.06mm；再叠加 0.3mm 系统噪声）
    rng = np.random.default_rng(21)
    depth_full = depth.reshape(H, SS, W, SS).mean(axis=(1, 3))
    depth_full += rng.normal(0.0, 0.6, depth_full.shape).astype(np.float32)
    scale, offset = 0.02, 200.0
    raw = np.rint((depth_full - offset) / scale)
    raw = np.clip(raw, 1, 65535)
    # 一小块无效像素（0 = 无效）
    raw[540:572, 30:70] = 0
    # 圆形无效斑（模拟吸光/反光）
    yy, xx = np.mgrid[0:H, 0:W]
    raw[((xx - 520) ** 2 + (yy - 260) ** 2) < 18 ** 2] = 0
    depth_u16 = raw.astype(np.uint16)

    img = c.finish_rgb(noise=2.8, seed=9)
    write_png(os.path.join(OUT_DIR, "parts_rgb.png"), img)
    write_png(os.path.join(OUT_DIR, "parts_depth.png"), depth_u16)
    with open(os.path.join(OUT_DIR, "parts_depth.json"), "w", encoding="utf-8") as f:
        json.dump({"scale": scale, "offset": offset, "unit": "mm",
                   "note": "depth_mm = raw * scale + offset; raw==0 表示无效"}, f, ensure_ascii=False, indent=2)


def main() -> None:
    os.makedirs(OUT_DIR, exist_ok=True)
    gen_panel_rgb()
    gen_panel_gray()
    gen_parts_depth_rgb()
    for name in sorted(os.listdir(OUT_DIR)):
        p = os.path.join(OUT_DIR, name)
        print(f"{name:20s} {os.path.getsize(p):>8d} bytes")


if __name__ == "__main__":
    main()
