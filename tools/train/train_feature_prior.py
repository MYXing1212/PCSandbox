"""train_feature_prior.py - train a tiny local-patch shape prior net and export ONNX.

Purpose: give measure.feature-extract a learned prior over 5 local shape classes:
  0=plane  1=cylinder/hole  2=sphere  3=edge (dihedral crease)  4=other/noise

Input per point: kNN(K=48) local patch in PCA canonical frame (smallest eigenvector =
normal oriented toward the farthest neighbour; farthest point in-plane direction = x axis),
scale-normalized by RMS radius, then augmented with quadratic monomials:
  [x, y, z, x^2, y^2, z^2, xy, xz, yz]  ->  [B, 48, 9]
Model: shared MLP (9->96->96->192, ReLU) + max-pool over K + FC(192->5).
All training data is procedurally synthesized (no external download), fixed seed.
Curvature range (normalized cylinder/sphere radius 1.2..14) and sensor noise
(sigma 0.008..0.020 of patch RMS) are matched to industrial scan statistics so the
prior transfers to real point clouds (see docs/feature-extraction.md).

Deps: torch (CPU ok), numpy, onnx (+ onnxruntime for verification).
Usage on this machine (cache lives in out/dlpkgs, never C:):
  PYTHONPATH=E:/Hexagon/ni_ai/out/dlpkgs python tools/train/train_feature_prior.py
Outputs: models/measure.feature-extract/1.0.0/model.onnx + model.json
"""

import argparse
import hashlib
import json
import math
import os

import numpy as np


K = 48
CLASSES = 5
DIN = 9


def canonicalize(p: np.ndarray) -> np.ndarray:
    """p: [B,K,3] float64 local coords (center point = 0). Returns canonical normalized coords."""
    b = p.shape[0]
    cov = np.einsum("bki,bkj->bij", p, p) / float(p.shape[1])
    _, vecs = np.linalg.eigh(cov)  # ascending eigenvalues
    n = vecs[:, :, 0].copy()
    d = np.linalg.norm(p, axis=2)
    far_i = d.argmax(axis=1)
    f = p[np.arange(b), far_i]
    fn = np.einsum("bi,bi->b", f, n)
    n *= np.where(fn < 0.0, -1.0, 1.0)[:, None]
    fp = f - np.einsum("bi,bi->b", f, n)[:, None] * n
    nf = np.linalg.norm(fp, axis=1)
    e1 = np.zeros_like(n)
    ok = nf > 1e-9
    e1[ok] = fp[ok] / nf[ok, None]
    if not np.all(ok):
        v2 = vecs[~ok, :, 2].copy()
        v2 = v2 - np.einsum("bi,bi->b", v2, n[~ok])[:, None] * n[~ok]
        v2 /= np.maximum(np.linalg.norm(v2, axis=1, keepdims=True), 1e-12)
        e1[~ok] = v2
    e2 = np.cross(n, e1)
    x = np.einsum("bki,bi->bk", p, e1)
    y = np.einsum("bki,bi->bk", p, e2)
    z = np.einsum("bki,bi->bk", p, n)
    q = np.stack([x, y, z], axis=2)
    s = np.sqrt(np.mean(np.sum(q * q, axis=2), axis=1))
    s = np.maximum(s, 1e-9)
    return q / s[:, None, None]


def augment(q: np.ndarray) -> np.ndarray:
    """q: [B,K,3] -> [B,K,9] quadratic monomials (x,y,z,x2,y2,z2,xy,xz,yz). float32."""
    x, y, z = q[..., 0], q[..., 1], q[..., 2]
    return np.stack([x, y, z, x * x, y * y, z * z, x * y, x * z, y * z], axis=-1).astype(np.float32)


def sample_plane(rng: np.random.Generator, count: int, K: int, noise) -> np.ndarray:
    k = K - 1
    r = 0.95 * np.sqrt(rng.random((count, k)))
    th = rng.random((count, k)) * 2.0 * math.pi
    p = np.stack([r * np.cos(th), r * np.sin(th), np.zeros_like(r)], axis=2)
    sig = rng.uniform(noise[0], noise[1], (count, 1, 1))
    p += rng.normal(0.0, 1.0, p.shape) * sig
    out = np.zeros((count, K, 3))
    out[:, 1:] = p
    return out


def sample_cylinder(rng: np.random.Generator, count: int, K: int, noise, rlo, rhi) -> np.ndarray:
    """Cylinder patch: surface points uniform inside the 3D chord ball r<=0.95 (kNN density)."""
    out = np.zeros((count, K, 3))
    for i in range(count):
        R = math.exp(rng.uniform(math.log(rlo), math.log(rhi)))
        sig = rng.uniform(noise[0], noise[1])
        pts = []
        tries = 0
        while len(pts) < K - 1 and tries < (K - 1) * 800:
            tries += 1
            rr = 1.02 * math.sqrt(rng.random())
            th = rng.random() * 2.0 * math.pi
            s_arc = rr * math.cos(th)
            t = rr * math.sin(th)
            phi = s_arc / R
            chord = 2.0 * R * abs(math.sin(phi / 2.0))
            if math.sqrt(chord * chord + t * t) > 0.95:
                continue
            pts.append(np.array([R * math.cos(phi) - R, R * math.sin(phi), t]))
        while len(pts) < K - 1:
            pts.append(np.zeros(3))
        p = np.array(pts)
        p += rng.normal(0.0, sig, p.shape)
        out[i, 1:] = p
    return out


def sample_sphere(rng: np.random.Generator, count: int, K: int, noise, rlo, rhi) -> np.ndarray:
    """Sphere patch: surface points uniform inside the 3D chord ball r<=0.95."""
    out = np.zeros((count, K, 3))
    base = np.array([1.0, 0.0, 0.0])
    for i in range(count):
        R = math.exp(rng.uniform(math.log(rlo), math.log(rhi)))
        sig = rng.uniform(noise[0], noise[1])
        pts = []
        tries = 0
        while len(pts) < K - 1 and tries < (K - 1) * 1500:
            tries += 1
            rr = 1.02 * math.sqrt(rng.random())
            th = rng.random() * 2.0 * math.pi
            sx = rr * math.cos(th)
            sy = rr * math.sin(th)
            sl = math.sqrt(sx * sx + sy * sy)
            if sl < 1e-9:
                continue
            theta = sl / R
            if 2.0 * R * math.sin(theta / 2.0) > 0.95:
                continue
            g = np.array([math.cos(theta), math.sin(theta) * sx / sl, math.sin(theta) * sy / sl])
            pts.append(R * g - R * base)
        while len(pts) < K - 1:
            pts.append(np.zeros(3))
        p = np.array(pts)
        p += rng.normal(0.0, sig, p.shape)
        out[i, 1:] = p
    return out


def sample_edge(rng: np.random.Generator, count: int, K: int, noise) -> np.ndarray:
    out = np.zeros((count, K, 3))
    k = K - 1
    beta = rng.uniform(math.pi / 6.0, 5.0 * math.pi / 6.0, count)
    side = rng.random((count, k)) < 0.5
    r = np.sqrt(rng.random((count, k)))
    ang = rng.random((count, k)) * math.pi  # half disk (v >= 0)
    x = r * np.cos(ang) * 0.95
    v = r * np.sin(ang) * 0.95
    y = np.where(side, v, v * np.cos(beta)[:, None])
    z = np.where(side, np.zeros_like(v), v * np.sin(beta)[:, None])
    p = np.stack([x, y, z], axis=2)
    sig = rng.uniform(noise[0], noise[1], (count, 1, 1))
    p += rng.normal(0.0, 1.0, p.shape) * sig
    out[:, 1:] = p
    return out


def sample_other(rng: np.random.Generator, count: int, K: int, noise) -> np.ndarray:
    out = np.zeros((count, K, 3))
    k = K - 1
    half = rng.random(count) < 0.5
    # saddle / free-form patch
    r = 0.95 * np.sqrt(rng.random((count, k)))
    th = rng.random((count, k)) * 2.0 * math.pi
    x = r * np.cos(th)
    y = r * np.sin(th)
    amp = rng.uniform(0.2, 0.8, (count, 1))
    p1 = np.stack([x, y, amp * (x * x - y * y)], axis=2)
    # volumetric clump / noise
    g = rng.normal(size=(count, k, 3))
    g /= np.maximum(np.linalg.norm(g, axis=2, keepdims=True), 1e-9)
    rr = rng.random((count, k)) ** (1.0 / 3.0) * 0.95
    p2 = g * rr[:, :, None] * np.array([1.0, 0.8, 0.55])[None, None, :]
    p = np.where(half[:, None, None], p1, p2)
    sig = rng.uniform(noise[0], noise[1], (count, 1, 1))
    p += rng.normal(0.0, 1.0, p.shape) * sig
    out[:, 1:] = p
    return out


def make_dataset(rng: np.random.Generator, n_per_class: int, K: int, noise, rlo, rhi):
    xs, ys = [], []
    gens = [
        lambda r, c: sample_plane(r, c, K, noise),
        lambda r, c: sample_cylinder(r, c, K, noise, rlo, rhi),
        lambda r, c: sample_sphere(r, c, K, noise, rlo, rhi),
        lambda r, c: sample_edge(r, c, K, noise),
        lambda r, c: sample_other(r, c, K, noise),
    ]
    for cls, gen in enumerate(gens):
        raw = gen(rng, n_per_class)
        x = augment(canonicalize(raw))
        xs.append(x)
        ys.append(np.full((n_per_class,), cls, dtype=np.int64))
    x = np.concatenate(xs, axis=0)
    y = np.concatenate(ys, axis=0)
    perm = rng.permutation(x.shape[0])
    return x[perm], y[perm]


def make_net(din: int, hidden: int):
    import torch.nn as nn

    class Net(nn.Module):
        def __init__(self):
            super().__init__()
            self.fc1 = nn.Linear(din, hidden)
            self.fc2 = nn.Linear(hidden, hidden)
            self.fc3 = nn.Linear(hidden, hidden * 2)
            self.fc4 = nn.Linear(hidden * 2, CLASSES)

        def forward(self, p):
            b, k, _ = p.shape
            h = p.reshape(b * k, din)
            h = self.fc1(h).relu()
            h = self.fc2(h).relu()
            h = self.fc3(h).relu()
            h = h.reshape(b, k, hidden * 2).max(dim=1).values
            return self.fc4(h)

    return Net()


def train(x: np.ndarray, y: np.ndarray, epochs: int, seed: int, hidden: int):
    import torch
    import torch.nn as nn

    torch.manual_seed(seed)
    np.random.seed(seed)
    n = x.shape[0]
    n_val = max(800, n // 10)
    xt = torch.from_numpy(x[: n - n_val])
    yt = torch.from_numpy(y[: n - n_val])
    xv = torch.from_numpy(x[n - n_val:])
    yv = torch.from_numpy(y[n - n_val:])

    model = make_net(x.shape[-1], hidden)
    opt = torch.optim.Adam(model.parameters(), lr=2e-3)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=epochs)
    loss_fn = nn.CrossEntropyLoss()
    bs = 512
    for ep in range(epochs):
        model.train()
        perm = torch.randperm(xt.shape[0])
        total_loss = 0.0
        for i in range(0, xt.shape[0], bs):
            idx = perm[i:i + bs]
            opt.zero_grad()
            out = model(xt[idx])
            loss = loss_fn(out, yt[idx])
            loss.backward()
            opt.step()
            total_loss += float(loss) * idx.shape[0]
        sched.step()
        if (ep + 1) % 5 == 0 or ep == epochs - 1:
            model.eval()
            with torch.no_grad():
                pred = model(xv).argmax(dim=1)
                acc = float((pred == yv).float().mean())
            print(f"epoch {ep + 1:3d}/{epochs} loss={total_loss / xt.shape[0]:.4f} val_acc={acc:.4f}")
    model.eval()
    with torch.no_grad():
        pred = model(xv).argmax(dim=1)
        conf = np.zeros((CLASSES, CLASSES), dtype=np.int64)
        for t, p in zip(yv.numpy(), pred.numpy()):
            conf[t, p] += 1
        acc = float((pred == yv).float().mean())
    return model, acc, conf


def export_onnx(model, out_path: str, din: int):
    import onnx
    from onnx import TensorProto, helper, numpy_helper

    def init(name, arr):
        return numpy_helper.from_array(arr.astype(np.float32), name=name)

    sd = model.state_dict()
    W1 = sd["fc1.weight"].cpu().numpy().T  # [din,H]
    W2 = sd["fc2.weight"].cpu().numpy().T  # [H,H]
    W3 = sd["fc3.weight"].cpu().numpy().T  # [H,2H]
    W4 = sd["fc4.weight"].cpu().numpy().T  # [2H,5]
    inits = [
        init("W1", W1), init("b1", sd["fc1.bias"].cpu().numpy()),
        init("W2", W2), init("b2", sd["fc2.bias"].cpu().numpy()),
        init("W3", W3), init("b3", sd["fc3.bias"].cpu().numpy()),
        init("W4", W4), init("b4", sd["fc4.bias"].cpu().numpy()),
    ]
    nodes = [
        helper.make_node("MatMul", ["points", "W1"], ["m1"]),
        helper.make_node("Add", ["m1", "b1"], ["a1"]),
        helper.make_node("Relu", ["a1"], ["h1"]),
        helper.make_node("MatMul", ["h1", "W2"], ["m2"]),
        helper.make_node("Add", ["m2", "b2"], ["a2"]),
        helper.make_node("Relu", ["a2"], ["h2"]),
        helper.make_node("MatMul", ["h2", "W3"], ["m3"]),
        helper.make_node("Add", ["m3", "b3"], ["a3"]),
        helper.make_node("Relu", ["a3"], ["h3"]),
        helper.make_node("ReduceMax", ["h3"], ["g"], axes=[1], keepdims=0),
        helper.make_node("MatMul", ["g", "W4"], ["m4"]),
        helper.make_node("Add", ["m4", "b4"], ["output"]),
    ]
    graph = helper.make_graph(
        nodes, "pcdv_feature_prior",
        [helper.make_tensor_value_info("points", TensorProto.FLOAT, ["batch", K, din])],
        [helper.make_tensor_value_info("output", TensorProto.FLOAT, ["batch", CLASSES])],
        inits,
    )
    onnx_model = helper.make_model(
        graph, opset_imports=[helper.make_opsetid("", 17)],
        producer_name="pcdv-feature-prior",
    )
    onnx_model.ir_version = 8
    onnx.checker.check_model(onnx_model)
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    onnx.save(onnx_model, out_path)


def verify_onnx(model, onnx_path: str, noise, rlo, rhi):
    import onnxruntime as ort
    import torch

    rng = np.random.default_rng(99)
    raw = np.concatenate([
        sample_plane(rng, 16, K, noise),
        sample_cylinder(rng, 16, K, noise, rlo, rhi),
        sample_sphere(rng, 16, K, noise, rlo, rhi),
        sample_edge(rng, 16, K, noise),
        sample_other(rng, 16, K, noise),
    ], axis=0)
    x = augment(canonicalize(raw))
    with torch.no_grad():
        ref = model(torch.from_numpy(x)).numpy()
    sess = ort.InferenceSession(onnx_path, providers=["CPUExecutionProvider"])
    got = sess.run(None, {"points": x})[0]
    diff = float(np.max(np.abs(ref - got)))
    print(f"onnx check: max_abs_diff={diff:.3e} shape={got.shape}")
    if diff > 1e-4:
        raise SystemExit("ONNX output mismatch vs torch")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out-dir", default="models/measure.feature-extract/1.0.0")
    ap.add_argument("--n-per-class", type=int, default=3000)
    ap.add_argument("--epochs", type=int, default=40)
    ap.add_argument("--hidden", type=int, default=96)
    ap.add_argument("--noise", type=float, nargs=2, default=[0.008, 0.020])
    ap.add_argument("--rlo", type=float, default=1.2)
    ap.add_argument("--rhi", type=float, default=14.0)
    ap.add_argument("--seed", type=int, default=20261225)
    args = ap.parse_args()

    rng = np.random.default_rng(args.seed)
    noise = tuple(args.noise)
    x, y = make_dataset(rng, args.n_per_class, K, noise, args.rlo, args.rhi)
    print(f"dataset: {x.shape} classes={np.bincount(y).tolist()}")
    model, acc, conf = train(x, y, args.epochs, args.seed, args.hidden)
    print("val_acc=%.4f" % acc)
    print("confusion (rows=true, cols=pred):")
    print(conf)

    os.makedirs(args.out_dir, exist_ok=True)
    onnx_path = os.path.join(args.out_dir, "model.onnx")
    export_onnx(model, onnx_path, DIN)
    verify_onnx(model, onnx_path, noise, args.rlo, args.rhi)
    sha = hashlib.sha256(open(onnx_path, "rb").read()).hexdigest()
    size = os.path.getsize(onnx_path)
    print(f"wrote {onnx_path} ({size} bytes) sha256={sha}")

    spec = {
        "algo_id": "measure.feature-extract",
        "version": "1.0.0",
        "backend": "ort",
        "input_schema": {
            "input_kinds": ["pointcloud"],
            "max_points": 250000,
            "needs_secondary": False,
            "input_names": ["points"],
            "output_names": ["output"],
            "notes": (
                "局部块形状先验：每点 kNN(K=48) 局部坐标经 PCA 规范坐标系与 RMS 归一化后，"
                "追加二次单项式 [x,y,z,x2,y2,z2,xy,xz,yz] 得到 [batch,48,9]，"
                "输出 5 类 logits [batch,5]（0=平面,1=圆柱/圆孔,2=球面,3=棱边,4=复杂/噪声）；"
                "曲率范围 R_norm 1.2..14、噪声 sigma 0.008..0.020 与工业扫描统计匹配；"
                "采样、规范坐标系与 softmax 在 C++ 侧完成"
            ),
        },
        "metrics_def": [
            {"key": "dl_mean_support", "unit": "ratio", "higher_is_better": True, "report_only": True,
             "label": "DL 先验一致率（特征内点与网络判类一致的概率均值）"},
            {"key": "elapsed_ms", "unit": "ms", "higher_is_better": False, "report_only": True, "label": "耗时"},
        ],
        "license": {
            "spdx": "MIT",
            "source": "PCDV 自研 PointNet 风格局部块形状先验网络（合成几何基元数据训练，tools/train/train_feature_prior.py）",
            "commercial_ok": True,
            "attribution": "PCDV feature prior net, MIT",
        },
        "model_files": {"onnx": "model.onnx", "sha256": sha},
        "description": (
            "5 类局部形状先验（平面/圆柱/球面/棱边/复杂）：PointNet 风格 max-pool 小网络，"
            "输入为 PCA 规范化局部块坐标的二次增强 [K=48,9]；与 measure.feature-extract 的经典 "
            "RANSAC 几何拟合融合，用于置信度加权与未归属边界点补全。训练域为程序化合成几何"
            "（曲率与噪声按工业扫描统计标定），真实工业件可用真实标注微调；"
            f"验证集准确率 {acc:.3f}。"
        ),
    }
    with open(os.path.join(args.out_dir, "model.json"), "w", encoding="utf-8") as f:
        json.dump(spec, f, ensure_ascii=False, indent=2)
        f.write("\n")
    print("wrote", os.path.join(args.out_dir, "model.json"))


if __name__ == "__main__":
    main()
