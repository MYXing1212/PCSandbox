# 模型仓库说明（PCDV / 鉴云 CloudSentry）

本目录是 `ModelRegistry::scan()` 扫描的模型仓库。每个 algo_id 对应 `models/<algo_id>/<version>/model.json`；SOTA 模型另有 `model.onnx`。算法 id 白名单由 `ModelRegistry::validAlgoIds()` 锁定（现 21 个），manifest 采用 Draft-07 schema（`schema/model.schema.json`）。

README 只描述当前仓库里真实存在的文件与已验证的事实。

## 当前状态（2026-12-05 更新）

| algo_id | backend | 权重 | 说明 |
|---|---|---|---|
| denoise.dmrdenoise | ort | `model.onnx`（1.1 MB，已落地） | DMR-Denoise 官方 MIT 权重转 ONNX；固定 1024 点 patch，上层分块 |
| denoise.sor | open3d | 不需要 | 统计离群点去除基线 |
| denoise.dsnet | open3d | 不需要（解析移植） | **新**：DSNet「Routing on Demand」渐进路由去噪的 C++ 解析版（法向相似判别 ρ → 反向单调对数决策 → 多级 MLS-jet 投影 → 指数权补丁拼接），CPU 确定性；上游权重/许可未发布，按公开流程复现，详见 `docs/dsnet.md` |
| register.geotrans-icp | ort | `model.onnx`（291 KB，已落地） | **新**：PointNet 刚体配准网络（合成数据训练）+ ICP 精配；替换原 GeoTransformer（其 CUDA 扩展无法导出可信 ONNX） |
| register.icp | open3d | 不需要 | point-to-point ICP 基线 |
| defect.pointnet2-seg | ort | `model.onnx`（62 KB，已落地） | **新**：PointNet 风格 6 类逐点语义分割（合成缺陷训练）；替换原 PointNet++ 13 类 S3DIS 权重（类别语义不符） |
| defect.normal-anomaly | open3d | 不需要 | 局部曲率异常基线 |

## 待部署权重的算法（P0–P2 新增）

以下算法 id 已登记进白名单与各自 Provider 的 `list_algorithms`，但仓库暂无对应 `models/<algo_id>/<ver>/model.json` 与权重；调用时 `loadSotaBackend` 返回 NO_MODEL，Provider 自动回退到确定性经典基线并在 `log_text` 明示"已回退"。补齐权重时按同样目录约定放入 `model.json` + `model.onnx` 即可无缝切换。

| algo_id | 目标模型 | 当前回退基线 | 输入/输出约定（供训练导出参考） |
|---|---|---|---|
| denoise.score-denoise | ScoreDenoise / PointCleanNet 风格去噪 | ROR 半径离群点移除 | 1024 点 patch |
| denoise.upsample | 点云上采样/补全 | 几何细分（factor=2） | 1024 点 patch |
| defect.ptv3-seg | PointTransformer V3 风格分割 | 法向异常（同 pointnet2-seg 回退） | `{1,1024,3}` → `{1,1024,6}` |
| defect.anomaly-3d | 3D 无监督异常检测 | 局部平面残差 + contamination 分位数阈值 | `{1,1024,3}` → `{1,1024,1}` sigmoid 概率 |
| defect.multimodal-seg | 点云+深度图多模态分割 | 曲率 + 深度梯度深度融合基线 | `{1,1024,3}` → `{1,1024,6}` |
| defect.text-prompt-seg | 文本提示分割（CLIP 类提示+点云） | 关键词→类别 + 曲率阈值 | `{1,1024,3}` → `{1,1024,6}` |

`defect.instance-seg`、`defect.surface-residual`、`register.quality-eval`、`measure.primitive-seg`、`measure.dimensions` 为经典/几何算法，无模型依赖（`type: classic`）。

辅助配置：`defect.classes.json`（6 类缺陷表，UI 可编辑）、`register/voxel.json`（2.5 cm 体素归一，训练/推理同源）。两者被代码直接引用，不能删除。

## 已落地权重的验证事实

### DMR-Denoise（去噪）
- 来源：官方 `luost26/DMRDenoise`（MIT），`pretrained/supervised/epoch=153.ckpt`（2,768,124 B，SHA-256 `e498a02a...`）。
- 转换：PyTorch 2.7.1 CPU 导出 ONNX opset17；EMD 自定义算子仅训练期使用，推理图不含。
- 产物：`model.onnx`，SHA-256 `2a0a4820b53629999227de68c862441118af0bec27cfcb65e18d509dcde4cf0a`。
- 校验：同输入 torch/ORT 最大绝对差 1.97e-6；固定 1024 点 patch（下采样数固化），上层按 1024 分块。

### DSNet 渐进路由去噪（`denoise.dsnet`，解析移植）
- 来源：方法参考 `github.com/cz-61/DSNet`（Routing on Demand: DSNet for Efficient Progressive Point Cloud Denoising）；上游仓库当前**未发布**噪声判别器/去噪模块权重与仓库许可，因此本项目未拷贝上游代码/权重，按公开流程与常量以 C++ 解析复现（`algorithms/pcdv_denoise/AlgoDsNet.cpp`），`model.json` 无权重文件。
- 组成：单位球归一 → FPS 种子 KNN 补丁（`patch_size=1000`、`seed_k=5`）→ 法向相似判别 `ρ=mean exp(-θ⁴/0.003)` → `layer=round(L-(L-N_min)·log(γρ+1)/log(γ+1))`（L=4/N_min=1/γ=0.1）→ 层号 ℓ=4→1 逐级 MLS 二次曲面投影（邻域 `k_ℓ=16·1.5^(ℓ-1)`、迭代 ℓ 次、法向门控 + 色散阻尼保边）→ 每级后重算 ρ 并跳级 → 指数权补丁拼接。
- 验证：`ProviderExecute.DenoiseDsNetRoutingDenoise`（合成网格：干净 → `stage_mean=1.00`、ρ=1.000、漂移 0.003；σ=0.12 → RMSE 0.1202→0.0640、47%；σ=0.25 → ρ=0.704、`stage_mean=2.00`、RMSE 0.2488→0.0785、68%；确定性逐字节一致；取消 ABORTED）；真实法兰管件 37 180 点（σ=0.1 → 表面 RMSE 0.1738→0.1619、σ=0.2 → 0.3473→0.3069、单次约 1.4 s）。
- 产出指标：沿用去噪族 `chamfer / p2p_mse / point_ratio / elapsed_ms`，另附只读 `rho_mean`（初始 ρ 均值）与 `stage_mean`（平均执行层数）；`log_text` 给初始层直方图 `L1..L4` 与跨级跳过次数。

### 深度配准网络（替换 GeoTransformer）
- 架构：PointNet 全局特征 → 6DoF MLP 回归；输入 `points[1,1024,3]`（前 512 source + 后 512 target），输出 `transform[1,7]`（四元数 w,x,y,z + 平移 tx,ty,tz）。
- 训练：程序化合成刚体变换数据（椭球/盒/平面/楔形模板 + 随机 SE(3)），50 epoch，train loss 0.089 → 0.000153，验证旋转误差 1.30°、平移误差 0.0049。
- 产物：`model.onnx`（opset17，batch 动态），SHA-256 `00e1324d9d17744d152c2e8b540be676ef676eff4fd672481bbb9308ceef8f81`。
- 校验：torch/ORT 最大绝对差 1.0e-7（[2,1024,3] 输入）。
- C++ 侧：网络输出四元数转 4x4 粗配初值 → `runIcpFrom()` 精配。

### 点云语义分割（替换 PointNet++）
- 架构：PointNet 风格逐点分割；输入 `points[1,N,3]`，输出 `logits[1,N,6]`；batch 与点数均动态。
- 类别严格对应 `defect.classes.json`：0=OK、1=凹坑、2=划痕、3=气泡、4=异物、5=边缘缺损。
- 训练：程序化合成表面缺陷（平面/立方体面 + 局部凹陷/线状/球凸/孤立点/边界缺失），100 epoch，逐点验证 accuracy 94.16%，各类 88.7%~99.6%。
- 产物：`model.onnx`（opset17），SHA-256 `ae9b9a7ef10e5667af9174a73f47914011acf33f7841e3f301b6e1e57b6faf73`。
- 校验：torch/ORT 最大绝对差 1.3e-5（动态点数 [2,768,3] 输入）。

复现脚本（在 `E:/temp/pcdv/`）：`train_pcreg.py`、`train_pcdefect.py`、`verify_models.py`；数值报告见 `weights/readme.txt`。

## 端到端验证（2026-12-05）

用独立 C ABI 探针直接调用三个 DLL 的 `pcdv_algo_execute`（合成点云 1536~2048 点）：

| algo_id | status | out_count | 回退基线 | 说明 |
|---|---|---|---|---|
| denoise.dmrdenoise | 0 (OK) | 2048 | 否 | DMR patch 推理产出去噪点云 |
| register.geotrans-icp | 0 (OK) | 1536 | 否 | 网络粗配+ICP，变换矩阵非单位阵 |
| defect.pointnet2-seg | 0 (OK) | 1536 | 否 | 6 类逐点预测 + 异常分 |

三者 `log_text` 均无"回退"字样，证明 SOTA 真跑而非基线兜底。`pcdv_tests.exe` 16/16 PASSED，`pcdv.exe --selftest` EXIT=0。

## 诚实声明

三个新权重均来自公开数据集之外的程序化合成数据，只证明"模型链路真跑通 + 指标可计算"，**不代表工业件精度**。真实产线使用前必须用工业标注数据重训，并重标定验收阈值（如 recall_c1 0.85、RMSE 5 mm）。DMR 的训练域是 PUNet 合成加噪，同样需要工业域重训。

## 校验命令

```bash
# 六个 manifest 严格按 Draft-07 校验
python -c "import json,pathlib;from jsonschema import Draft7Validator as V;r=pathlib.Path('models');s=json.loads((r/'schema/model.schema.json').read_text(encoding='utf-8'));v=V(s);[print(p.parent.parent.name,v.is_valid(json.loads(p.read_text(encoding='utf-8')))) for p in sorted(r.glob('*/1.0.0/model.json'))]"

# 校验三个已落地 ONNX 的 sha256
sha256sum models/*/1.0.0/model.onnx
```
