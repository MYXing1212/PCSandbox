#!/usr/bin/env python3
"""export_picosam3_onnx.py — 把 PicoSAM3 权重导出为 ONNX（写入 models/segmentation/sota/picosam3/）。

PicoSAM3（pbonazzi/picosam3，ETH Zurich，IEEE Sensors Journal 2026）是 1.37M 参数的纯 CNN
ROI 框提示分割网络（无 Transformer）。上游仓库只给训练代码，发布权重位于
LibreYOLO/LibrePicoSAM3（LibrePicoSAM3pico.pt，LibreYOLO 打包格式，含 state_dict）。

本脚本：
  1. 克隆上游源码（只用 `model_compression/model.py` 的 `PicoSAM3` 结构定义，不改动它）；
  2. 从 LibrePicoSAM3pico.pt 取出 `model` state_dict（键名与上游 PicoSAM3 完全一致，strict 加载）；
  3. 以 96×96（ImageNet 归一化输入）导出 ONNX（opset 17，输入 `image` [1,3,96,96]，输出 `logits` [1,1,96,96]）；
  4. 用 onnxruntime 复核 PyTorch 与 ORT 输出最大绝对误差（应 < 1e-4）。

用法（需 torch + onnx + onnxruntime；本机 CPU 版 torch 即可）：
    python tools/train/export_picosam3_onnx.py \
        --repo D:/pcdv-models/src/picosam3 \
        --ckpt D:/pcdv-models/sota/picosam3/LibrePicoSAM3pico.pt \
        --out  models/segmentation/sota/picosam3/picosam3_96.onnx

权重获取（hf-mirror 可用，直连 huggingface 不通时加前缀）：
    LibreYOLO/LibrePicoSAM3 → LibrePicoSAM3pico.pt（5.3 MB）
上游源码：
    git clone --depth 1 https://github.com/pbonazzi/picosam3.git
"""

from __future__ import annotations

import argparse
import os
import sys

import numpy as np
import torch


def main() -> int:
    ap = argparse.ArgumentParser(description="导出 PicoSAM3 为 ONNX")
    ap.add_argument("--repo", required=True, help="pbonazzi/picosam3 源码目录（含 model_compression/model.py）")
    ap.add_argument("--ckpt", required=True, help="LibrePicoSAM3pico.pt 路径")
    ap.add_argument("--out", required=True, help="输出 ONNX 路径")
    ap.add_argument("--size", type=int, default=96, help="输入边长（模型训练域 96）")
    args = ap.parse_args()

    sys.path.insert(0, os.path.abspath(args.repo))
    from model_compression.model import PicoSAM3  # noqa: E402

    model = PicoSAM3()
    obj = torch.load(args.ckpt, map_location="cpu", weights_only=False)
    state = obj["model"] if isinstance(obj, dict) and "model" in obj else obj
    model.load_state_dict(state, strict=True)  # 键名/形状与上游结构逐项一致
    model.eval()
    n_params = sum(p.numel() for p in model.parameters())
    print(f"PicoSAM3 参数量: {n_params:,}（上游论文 1.37M）")

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    S = args.size
    dummy = torch.randn(1, 3, S, S)
    with torch.no_grad():
        torch.onnx.export(
            model,
            dummy,
            args.out,
            input_names=["image"],
            output_names=["logits"],
            opset_version=17,
            do_constant_folding=True,
            dynamo=False,  # torch 2.x 旧导出器输出最简静态图（与仓库其它 ONNX 一致）
        )
    print(f"已导出 {args.out}（{os.path.getsize(args.out):,} 字节）")

    # 数值对齐复核
    try:
        import onnxruntime as ort

        so = ort.SessionOptions()
        so.intra_op_num_threads = 4
        sess = ort.InferenceSession(args.out, so, providers=["CPUExecutionProvider"])
        x = torch.randn(1, 3, S, S)
        with torch.no_grad():
            y_t = model(x).numpy()
        y_o = sess.run(None, {"image": x.numpy()})[0]
        diff = float(np.abs(y_t - y_o).max())
        print(f"torch/ort 输出形状 {y_t.shape} 最大绝对误差 {diff:.2e}")
        if diff > 1e-4:
            print("警告：数值误差偏大，请检查 opset 与权重", file=sys.stderr)
            return 1
    except ImportError:
        print("未安装 onnxruntime，跳过数值复核", file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
