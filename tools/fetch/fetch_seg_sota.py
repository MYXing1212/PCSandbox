#!/usr/bin/env python3
"""fetch_seg_sota.py — 拉取 / 校验「智能分割」页签开源 SOTA 模型权重（Python 标准库，无第三方依赖）。

背景
----
`models/segmentation/sota/` 下有 5 个开源模型：

  入库（git 跟踪，克隆即有）：
    slimsam      SlimSAM-77 uniform 8bit（SAM 蒸馏，Apache-2.0）         ~13 MB
    dinov3_proto DINOv3 ViT-S/16 8bit（Meta DINOv3，自定义许可）         ~21 MB
    picosam3     PicoSAM3 1.37M CNN 框提示（ETH Zurich，Apache-2.0）      ~5.5 MB
                 （重量由 tools/train/export_picosam3_onnx.py 从 LibrePicoSAM3pico.pt 导出，不在本脚本清单内）
  按需拉取（.gitignore 排除，运行本脚本获取）：
    mobilesam    MobileSAM（TinyViT + SAM 解码器，MIT）                  ~43 MB
    sam2_tiny    SAM 2.1 Hiera-Tiny uint8（Apache-2.0）                 ~61 MB

用法
----
  python tools/fetch/fetch_seg_sota.py                    # 拉取所有缺失文件（已存在且 sha256 正确则跳过）
  python tools/fetch/fetch_seg_sota.py --only mobilesam,sam2_tiny
  python tools/fetch/fetch_seg_sota.py --verify           # 只校验，不下载
  python tools/fetch/fetch_seg_sota.py --endpoint https://hf-mirror.com   # 指定镜像（默认 hf-mirror，失败回退 huggingface.co）
  python tools/fetch/fetch_seg_sota.py --force            # 强制重新下载

下载完成后重启 pcdv.exe，智能分割页签的「主模型」下拉中对应条目自动由「（未就绪）」变为可用。
"""

from __future__ import annotations

import argparse
import hashlib
import os
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MODELS_DIR = ROOT / "models" / "segmentation"

DEFAULT_ENDPOINT = os.environ.get("PCDV_HF_ENDPOINT", "https://hf-mirror.com")
FALLBACK_ENDPOINT = "https://huggingface.co"

# (模型 id, 远端仓库, 远端文件, 本地相对 models/segmentation 的路径, 字节数, sha256)
MANIFEST = [
    ("slimsam", "skillsafe-ai/slimsam-77-uniform-int8", "onnx/vision_encoder_quantized.onnx",
     "sota/slimsam/vision_encoder_quantized.onnx", 8882165,
     "cce23c7b2e5d4f330932738fb67ba518e04b0d99ccdd1cccd22a7da4e01f2971"),
    ("slimsam", "skillsafe-ai/slimsam-77-uniform-int8", "onnx/prompt_encoder_mask_decoder_quantized.onnx",
     "sota/slimsam/prompt_encoder_mask_decoder_quantized.onnx", 4903810,
     "cb90b279f549d2cab7fd6e20c38522438c65d84bdcca3d2a764cff7d857fdce2"),
    ("dinov3_proto", "onnx-community/dinov3-vits16-pretrain-lvd1689m-ONNX", "onnx/model_quantized.onnx",
     "sota/dinov3_s16/model_quantized.onnx", 183889,
     "7686e8c849202c4fdd67d1cd336449c29bdddbcca535d765d3014f50d04d516d"),
    ("dinov3_proto", "onnx-community/dinov3-vits16-pretrain-lvd1689m-ONNX", "onnx/model_quantized.onnx_data",
     "sota/dinov3_s16/model_quantized.onnx_data", 21762048,
     "51572f7fc3c272eb574a70509ea1eeb7e674e5ca2cd96fec1632edb38983d529"),
    ("mobilesam", "comicbox/mobilesam-onnx", "mobile_sam_image_encoder.onnx",
     "sota/mobilesam/mobile_sam_image_encoder.onnx", 28157093,
     "580f5fb648ea1062c0aabc26217aed56921985f03f0cbbd852bba81d760cc749"),
    ("mobilesam", "comicbox/mobilesam-onnx", "sam_mask_decoder_single.onnx",
     "sota/mobilesam/sam_mask_decoder_single.onnx", 16501323,
     "93915fc7c993ab9d59ab8c9ccd3bce37f7509c81ab4150a74abd4d2abbd8570d"),
    ("sam2_tiny", "onnx-community/sam2.1-hiera-tiny-ONNX", "onnx/vision_encoder_uint8.onnx",
     "sota/sam2_tiny/vision_encoder_uint8.onnx", 440595,
     "5317895c0ac4bafbf34b5e1544eecd0b7bdda878f9b21578f474c85da57ee733"),
    ("sam2_tiny", "onnx-community/sam2.1-hiera-tiny-ONNX", "onnx/vision_encoder_uint8.onnx_data",
     "sota/sam2_tiny/vision_encoder_uint8.onnx_data", 52573088,
     "ea1f677596dc82cef0dc317d78135d892f4b26e20a4439f899aa58d84965b324"),
    ("sam2_tiny", "onnx-community/sam2.1-hiera-tiny-ONNX", "onnx/prompt_encoder_mask_decoder_uint8.onnx",
     "sota/sam2_tiny/prompt_encoder_mask_decoder_uint8.onnx", 290022,
     "bfa29b39f515785588ae99d10defed9343a9267373be5286c3a8da8e7a19e3e8"),
    ("sam2_tiny", "onnx-community/sam2.1-hiera-tiny-ONNX", "onnx/prompt_encoder_mask_decoder_uint8.onnx_data",
     "sota/sam2_tiny/prompt_encoder_mask_decoder_uint8.onnx_data", 8662016,
     "4d661fe0aa3a77b4ae4461dfc02b3c5e37ebf52d8cb036293f8aa99786d841f8"),
]


def sha256_of(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def ok_file(path: Path, size: int, digest: str) -> bool:
    if not path.is_file() or path.stat().st_size != size:
        return False
    return sha256_of(path) == digest


def download(url: str, dest: Path, expect_size: int, expect_sha: str) -> bool:
    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_suffix(dest.suffix + ".part")
    if tmp.exists():
        tmp.unlink()
    t0 = time.time()
    try:
        req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0 (pcdv-fetch)"})
        with urllib.request.urlopen(req, timeout=60) as resp, tmp.open("wb") as out:
            total = 0
            last = 0.0
            while True:
                chunk = resp.read(256 * 1024)
                if not chunk:
                    break
                out.write(chunk)
                total += len(chunk)
                if total - last >= 8 * 1024 * 1024:
                    last = total
                    mb = total / 1048576.0
                    sec = max(0.001, time.time() - t0)
                    print(f"      {mb:6.1f} MB  ({mb / sec:5.2f} MB/s)", flush=True)
    except (urllib.error.URLError, urllib.error.HTTPError, TimeoutError, OSError) as exc:
        print(f"      下载失败：{exc}")
        try:
            tmp.unlink()
        except OSError:
            pass
        return False
    got = sha256_of(tmp)
    if tmp.stat().st_size != expect_size or got != expect_sha:
        print(f"      校验失败：size={tmp.stat().st_size}（期望 {expect_size}） sha256={got[:16]}…（期望 {expect_sha[:16]}…）")
        try:
            tmp.unlink()
        except OSError:
            pass
        return False
    tmp.replace(dest)
    print(f"      完成 {dest.name}（{expect_size / 1048576.0:.1f} MB，{(time.time() - t0):.0f}s）")
    return True


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description="拉取 / 校验分割页签开源 SOTA 模型权重")
    ap.add_argument("--models-dir", default=str(MODELS_DIR), help="模型仓库目录（默认 models/segmentation）")
    ap.add_argument("--only", default="", help="只处理指定模型 id（逗号分隔：slimsam,dinov3_proto,mobilesam,sam2_tiny）")
    ap.add_argument("--endpoint", default=DEFAULT_ENDPOINT, help="首选镜像（默认 hf-mirror，失败回退 huggingface.co）")
    ap.add_argument("--verify", action="store_true", help="只校验 sha256，不下载")
    ap.add_argument("--force", action="store_true", help="已存在也重新下载")
    args = ap.parse_args(argv)

    models_dir = Path(args.models_dir)
    only = {s.strip() for s in args.only.split(",") if s.strip()}
    endpoints = [args.endpoint.rstrip("/")]
    fb = FALLBACK_ENDPOINT.rstrip("/")
    if fb != endpoints[0]:
        endpoints.append(fb)

    missing_ok = True
    for mid, repo, remote, rel, size, digest in MANIFEST:
        if only and mid not in only:
            continue
        dest = models_dir / rel
        label = f"[{mid}] {rel}"
        if not args.force and ok_file(dest, size, digest):
            print(f"OK      {label}（{size / 1048576.0:.1f} MB）")
            continue
        if args.verify:
            state = "缺失" if not dest.is_file() else "校验失败"
            print(f"BAD     {label}：{state}")
            missing_ok = False
            continue
        print(f"FETCH   {label}（{size / 1048576.0:.1f} MB）")
        done = False
        for ep in endpoints:
            url = f"{ep}/{repo}/resolve/main/{remote}"
            print(f"      ← {url}")
            if download(url, dest, size, digest):
                done = True
                break
        if not done:
            print(f"        跳过（{mid} 暂时不可用；其余文件继续）")
            missing_ok = False

    if not missing_ok:
        print("部分权重未就绪：对应模型在界面里会显示「（未就绪）」并被禁用。")
        return 1
    print("全部 SOTA 权重已就绪。重启 pcdv.exe 后即可在「智能分割 → 主模型」中选择。")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
