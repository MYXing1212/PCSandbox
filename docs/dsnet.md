# DSNet 渐进路由点云去噪 — 接入说明与验证记录（v1.9，`denoise.dsnet`）

> 上游项目：[`cz-61/DSNet`](https://github.com/cz-61/DSNet) — *Routing on Demand: DSNet for Efficient
> Progressive Point Cloud Denoising*（用「法向相似噪声判别器 + 反向单调对数决策函数」为每个局部补丁
> 路由到 4 个渐进去噪阶段的一个子集，阶段之间重评估路由，允许跨级跳过）。
>
> 本文记录：上游现状与接入策略、上游流程与本工程 C++ 实现的逐项对照、新增参数/指标/注册链、
> 迭代加固过程与实测验证数据、已知局限。

---

## 1. 上游仓库现状（决定接入方式）

克隆 `https://github.com/cz-61/DSNet`（`D:\pcdv-models\src\DSNet`）后的核查结论：

| 项 | 现状 | 对集成的影响 |
|---|---|---|
| 代码 | `models/`、`datasets/`、`utils/`、`train*.py`、`test.py`、`evaluate.py`，约 2.4k 行 Python/PyTorch Lightning | 可读可对照，但依赖 PyTorch / PyTorch3D / PyG / `torch_cluster` |
| 自定义算子 | `pointops/`（KNN/聚合/插值/采样 CUDA 扩展）、`Chamfer3D/`（CUDA 扩展） | Linux + CUDA 工具链编译，无法导出普通 ONNX 图；也不适合本机 Windows/MSVC 运行期 |
| 权重 | README 明确：`checkpoints` 与 `router_ckpt` **不随 Git 发布**，下载链接「待发布资产确定后补充」；`checkpoints/download_ckpts.sh` 只下载 SAM 2.1 教师权重 | **没有可用的训练权重** → 无法运行学习型判别器 `ScaleNet` 与 4 个 `FeatureExtraction` 去噪模块 |
| 许可 | 仓库 README：DSNet 自有源码的 license「尚未选择」；仅 `Chamfer3D`（MIT）与 `pointops`（无许可声明）有第三方说明 | **不能拷贝上游源码**入库；本工程只按论文/公开流程用自有 C++ 复现算法与常量 |

**接入决策**：把 DSNet 的**方法框架**（整体流程 + 两个核心机制：法向相似判别 ρ 与反向单调对数决策 Γ +
渐进路由 + 补丁拼接）以**无权重解析实现**移植进 `pcdv_denoise.dll`，注册为第 6 个去噪算法
`denoise.dsnet`。学习型「噪声判别器 / 4 个去噪模块 / 多级监督」在 C++ 中以等价的解析算子承担
（见 §3 对照表），并保留将来替换为 ONNX 权重后端的位置（§8）。

- 没有拷贝 `cz-61/DSNet` 的任何源码或权重；本实现为原创 C++（`algorithms/pcdv_denoise/AlgoDsNet.*`）。
- `denoise.dsnet` 的 `type` 标为 `classic`、`backend` 标为 `open3d`（原生 CPU 路径）、无外部权重文件；
  **不伪造 DL 回退**：它是确定性算法，不会走「DL 不可用 → 回退 SOR」的路径。

---

## 2. 上游流程速览（本实现复现的对象）

`test.py` → `DenoiseNetCD.patch_based_denoise` → `denoise_langevin_dynamics`：

1. `NormalizeUnitSphere`：bbox 中心居中 + 最大半径缩放到单位球；推理后反归一化。
2. 补丁：`num_patches = int(seed_k·N / patch_size)`（`seed_k` 默认 5，`test.py` 6），FPS 选种子，
   `knn_points(seeds, X, K=patch_size)`（默认 1000 点）取补丁并以种子为中心。
3. 拼接：补丁内点到种子的距离除以该补丁最大距离（到第 K 近邻）→ `w = exp(-d_norm)`，
   每个原始点取 `argmax w` 的补丁里的去噪位置（`patch_dists/patch_dists[:,-1]` 段）。
4. 判别器 `ScaleNet(k=frame_knn)`：4 层 `DynamicEdgeConv`（k=32 动态图，取 `k+1` 邻域去自环）→
   `Linear(256→128→64→1)` + 均值池化 + `sigmoid`，输出可恢复性因子 ρ∈(0,1)。
   训练目标 `calculate_rho_pow4_factor`：`ρ = mean_i exp(-angle(n_i^noisy, n_i^clean)^4 / 0.003)`
   （法向由 `estimate_pointcloud_normals(k=16)` 给出，法向先对齐符号）。
5. 决策函数 `get_layer_depth(rho, L, N_min, gamma)`（`L=4, N_min=1, gamma=0.1`）：
   `λ = round(L − (L−N_min)·log(γ·ρ+1)/log(γ+1))`，裁剪到 `[N_min, L]`。
   ρ 越高（越干净）→ 起始层越低 → 用到的阶段越少；ρ→0（越脏）→ 从最高层 L 起步。
6. 路由执行：`for layer in [4,3,2,1]`，第 `layer-1` 个 `FeatureExtraction` 模块对补丁做一次位移预测
   （`feature_nets[layer-1](patch)`，`patch += pred_disp`），处理完若 `layer>1` 再算一次 ρ 并
   `next = get_layer_depth(ρ, layer-1, ...)`，加入下一轮对应层（层号严格下降，故可跨级跳过）。
7. 训练侧（了解即可）：`noise_decay=4`，第 step 轮目标噪声 `std / noise_decay^step`，层 1 目标为干净点云，
   逐层位移损失 + InfoCD Chamfer 监督（需要权重训练数据，本工程未复训）。

---

## 3. 本工程实现（`AlgoDsNet.cpp`）

算法 id `denoise.dsnet`，调用链：`pcdv_cli run --algo denoise.dsnet` / UI 去噪页签下拉 /
Agent / MCP 全部走 `pcdv_algo_execute`。流程与上游逐段对应：

| 上游（Python） | 本实现（C++/Eigen，`AlgoDsNet.cpp`） | 说明 |
|---|---|---|
| `NormalizeUnitSphere.normalize` | `runDsNet` 内单位球归一 | `center=(lo+hi)/2`，`scale=max‖p−center‖`，输出前反归一化 |
| `farthest_point_sampling(..., random_start=False)` | `farthestPointSample` | 确定性起点 index 0，结果与机器无关 |
| `num_patches = int(seed_k·N/patch_size)` | 同 | `N < patch_size` 时 `K=min(patch_size,N)`；`N<8` 原样返回 |
| `pytorch3d.knn_points(seeds, X, K)` | `KdTree::knn`（`common/KdTree.h`） | 补丁以种子为中心；记录成员点到种子的距离用于拼接 |
| `patch_dists / d_max → exp(-d_norm) → argmax` | 指数权拼接 + `radiusCap` 钳制（§5） | 每原始点取其权重最大补丁中的去噪坐标，点数/顺序不变 |
| `ScaleNet`（学习型判别器，权重未发布） | `normalSimilarityRho` | 每点由 k=16 邻域 PCA 法向；对邻居法向对 `exp(-θ⁴/0.003)` 取均值 → ρ |
| `calculate_rho_pow4_factor`（四次方角惩罚 γ=0.003） | 同上，`kDiscGamma=0.003` | 常量与上游一致 |
| `get_layer_depth(rho, L, N_min, gamma)` | `layerDepth` | 逐字复现：`round(L-(L-N_min)·log(γρ+1)/log(γ+1))` 并裁剪 `[N_min,L]` |
| 4×`FeatureExtraction`（PointNet++ 风格，权重未发布） | `jetStage(patch, level)` | 层 ℓ：邻域 `k_ℓ=stage_knn·1.5^(ℓ−1)`、迭代 ℓ 次的 **MLS 二次曲面（jet）投影**，沿局部法向把点移到拟合面上；层号越高支撑越大/迭代越多 = 越强 |
| 层间重算 ρ、`get_layer_depth(ρ, layer−1, …)` | `routePatch` 内 while 循环 | `next=min(Γ(ρ,layer−1), layer−1)`；层号严格下降，可跨级跳过；最大 5 轮防死循环 |
| `patch_based_denoise` 分批 `patch_step` | 逐补丁顺序处理 | `seed_k_alpha=10` 只影响上游 GPU 分批步长，本实现无分批 |
| `test.py` `--niters` 多遍迭代 | 不暴露 | 默认 1 遍（补丁拼接后即可再次外部调用） |

### 3.1 法向相似判别 ρ 的解析替代（本实现定义）

上游 `ScaleNet` 学习预测「noisy 法向与 clean 法向之间的四次方角惩罚均值」；无权重时本实现用
**法向自相似度**作为同一物理量的代理（干净曲面局部法向一致 → ρ→1；噪声越大邻近法向越乱 → ρ↓）：

```
n_i = PCA 最小特征向量（补丁内 i 的 k_disc=16 近邻，排除自身）
ρ   = (1/(K·k)) Σ_i Σ_{j∈N(i)} exp( −θ_ij⁴ / γ_ρ ),  θ_ij = arccos(|n_i·n_j|), γ_ρ = 0.003
```

与上游 `calculate_rho_pow4_factor` 使用相同的四次方角惩罚与 `γ=0.003`，只是把「noisy↔clean 法向差」
换成「同补丁内邻居法向差」。实测映射（合成网格，间距 0.5 / 单位球归一前）：

| 噪声 σ（per-axis） | σ/间距 | 初始 ρ 均值 | 起始层 `Γ(ρ)` | 实际层路径（典型） |
|---|---|---|---|---|
| 0（干净） | 0 | 1.000 | 1 | `[1]` |
| 0.12 | 0.24 | 0.968 | 1 | `[1]` |
| 0.25 | 0.5 | 0.704 | 2 | `[2] → 1`（`stage_mean=2.00`） |
| 真实法兰 σ=0.10 | 0.19 | ≈0.79 | 1–2 | `stage_mean≈1.56`（几何折痕使部分补丁低估 ρ） |

### 3.2 多级去噪算子（MLS 二次曲面 / jet 投影）

对补丁内每个点 `i`（固定拓扑邻域 `N(i)` 取前 `k_ℓ` 个）：

1. 距离权重 `w_j = exp(−d_ij²/(2(σ·r_k)²))`，`r_k` = 到第 k 邻居距离，`σ=kernel_sigma=0.8`；
2. 加权质心 `c`，加权协方差最小特征向量为法向 `n`，最大两个为切向基 `e1,e2`；法向翻转到指向点自身一侧；
3. 在归一化的切平面坐标 `(u,v)` 上拟合二次曲面 `z = β0u²+β1uv+β2v²+β3u+β4v+β5`（加权最小二乘，
   相对岭正则 `1e-6·tr`）；
4. 点沿法向移动到拟合面高度：`p_i ← p_i + (h(u_i,v_i) − w_i)·r_k·n`（切向坐标不变，只做法向修正）；
5. 重复 `ℓ` 次（层 ℓ 支撑更大、迭代更多 → 去噪更强）。

### 3.3 保边与鲁棒加固（针对真实工业件，见 §5）

| 加固项 | 公式/规则 | 目的 |
|---|---|---|
| 法向门控 `gate` | `w_j ← w_j · exp(−angle(n0_i,n0_j)²/(2·0.25²))`，`n0` 由 k=12 邻域 PCA 估计（每阶段算一次） | 跨折痕/孔缘的邻居不再参与本点拟合（保边） |
| 色散阻尼 `damp` | `damp_i = exp(−(disp_i/0.6)²)`，`disp_i` = 与 k=12 邻居的平均法向夹角 | 折痕、孔缘、离群点附近法向色散大 → 位移整体缩小 |
| 支撑域守卫 | `u_i²+v_i² > 1.5²` → 本点不移动 | 点落在邻域切向支撑之外（离群点/锐边外插）时拒绝外插 |
| 单步位移上限 | `|Δ| ≤ 0.35·r_k` | 防止退化邻域/离群点被多级迭代连续甩飞 |
| 补丁半径上限（拼接权重） | `w=exp(−d / min(d_max, 2·median(d_max)))` | 稀疏/离群种子的大半径补丁不再「抢走」附近表面点 |

---

## 4. 接入登记（文件清单）

| 位置 | 改动 |
|---|---|
| `algorithms/pcdv_denoise/AlgoDsNet.h/.cpp` | 算法实现（单位球归一、FPS、补丁、ρ、Γ、jet 投影、路由、拼接、统计） |
| `algorithms/pcdv_denoise/DenoiseProvider.cpp` | `list_algorithms` 增加 `denoise.dsnet`；`param_schema` 返回 `denoise.dsnet/v1`；`execute` 分发；指标追加 `rho_mean/stage_mean`；`log_text` 输出路由直方图；selftest 文本 6 algos |
| `algorithms/pcdv_denoise/CMakeLists.txt` | 源文件加入 `pcdv_denoise` 目标 |
| `models/denoise.dsnet/1.0.0/model.json` | 模型元信息（backend=open3d、无权重、metrics_def 含 6 项、license MIT 本项目原创解析移植） |
| `models/algorithms.manifest.json` | 新增 `denoise.dsnet` 任务级条目（classic/cpu/denoise 族，fallback 空） |
| `inference/ModelRegistry.cpp` | `validAlgoIds()` 增 `denoise.dsnet`（并补齐此前缺失的 `measure.reverse-model`） |
| `tests/test_algo_registry.cpp` / `test_manifest.cpp` | 算法总数 20 → **21**，denoise 列表增 `denoise.dsnet` |
| `tests/test_provider_execute.cpp` | 新增 `ProviderExecute.DenoiseDsNetRoutingDenoise`（6 段断言，见 §7） |

### 4.1 参数（`denoise.dsnet/v1`）

| key | 类型 | 默认 | 范围 | 含义（上游对应） |
|---|---|---|---|---|
| `patch_size` | int | 1000 | 64–8192 | 补丁点数 K（`--patch_size`） |
| `seed_k` | int | 5 | 1–40 | 种子密度系数：`num_patches=max(1, floor(seed_k·N/patch_size))`（上游默认 5 / test.py 6） |
| `num_modules` | int | 4 | 1–4 | 最大路由层数 L（`--num_modules`） |
| `min_depth` | int | 1 | 1–4 | 最小处理深度 N_min（上游硬编码 1） |
| `gamma` | double | 0.1 | 0.01–2.0 | 决策曲线形状 γ（上游硬编码 0.1） |
| `stage_knn` | int | 16 | 8–64 | 第 1 级 jet 邻域点数 `k_1`（每升一级 ×1.5，上限 96） |
| `kernel_sigma` | double | 0.8 | 0.3–1.5 | jet 拟合高斯核宽（× 到第 k 邻居距离） |

固定常量：`kDiscKnn=16`、`kDiscGamma=0.003`、`kStageGrowth=1.5`、`kGateKnn=12`、`kGateSigma=0.25`、
`kDampSigma=0.6`、单步位移上限 `0.35·r_k`、补丁半径上限 `2·median(d_max)`。

### 4.2 指标与日志

- 复用去噪族指标：`chamfer`（mm，对称最近距之和）、`p2p_mse`（mm²，双向最近距平方均值）、
  `point_ratio`（恒 1，点数保持）、`elapsed_ms`。
- 新增只读指标（`report_only`，不参与判定）：`rho_mean`（各补丁初始 ρ 均值，ratio）、
  `stage_mean`（平均实际执行层数，layer）。
- `log_text` 示例：`DSNet 解析移植：补丁=186 层分布 L1=27/L2=34/L3=105/L4=20 平均层数=2.45 平均rho=0.551
  跨级跳过=28 归一尺度=78.410`（`device={"backend":"classic","device":"cpu"}`）。
- 可取消：每个补丁边界轮询 `cancel_flag`，置位返回 `PCDV_ERR_ABORTED`；进度回调 `dsnet-patch`。

---

## 5. 开发—审计—加固迭代记录

初版直接按上游流程移植（含 ML 级联的解析替代）。上线前用本仓库真实工业样例
`samples/industrial/flange_pipe.xyz`（37 180 点，σ=0.03 合成噪声 + 180 个离群点，间距 0.52 mm）与
`D:\pcdv-tmp\flange_iso010/iso020.xyz`（额外各轴 σ=0.10/0.20 高斯加噪）做审计，发现并修复了 5 个问题：

| 轮 | 现象（证据） | 根因 | 修复与复测 |
|---|---|---|---|
| 1 | 真实法兰干净输入出现 61.9 mm 位移（`>0.2mm` 占 13.65%），离群点被逐级放大的法向位移「甩飞」 | 离群/稀疏种子补丁的 `r_k` 达 8–20 mm，单步限幅 `2·r_k` 且多级迭代连续同向 | 支撑域守卫 `u²+v²≤2.25` + 单步限幅 `2·r_k → 0.35·r_k`：最大位移 61.9→**2.5 mm**（离群点均值 8.4→3.9 mm），随后再加色散阻尼 → 离群点均值 **0.74 mm**、表面 p99 0.265 mm |
| 2 | 表面点也被稀疏离群补丁抢走（拼接权重按大 `d_max` 归一化后 outlier 补丁的 `d_norm` 反而很小） | 自适应归一化对稀疏补丁失效 | 拼接分母 `min(d_max, 2·median(d_max))` |
| 3 | 折痕/孔缘处被跨折痕平均（L 型折痕合成场景干净漂移 0.069，平面锯齿） | jet 拟合把折痕两侧邻居混合 | 法向门控（k=12，σ=0.25）→ 折痕漂移 0.069→**0.020**；加色散阻尼后法兰加噪表面 RMSE 由劣化 0.193 变为改善 0.162（σ=0.10） |
| 4 | 初版在 `flange_iso010` 上表面 RMSE 0.1738→**0.2483（变差）** | 折痕位移大于噪声本身 | 综合轮 1–3 后：σ=0.10 → **0.1619（−6.8%）**，σ=0.20 → **0.3069（−11.6%）**；合成网格 σ=0.12 → 0.0640（−47%）、σ=0.25 → 0.0785（−68%） |
| 5 | `num_modules=2` 参数生效断言写错：测试原想验证「该配置不会出现 L3 层」，断言日志**不含** `L3=`；但日志固定格式输出 `L3=0`（确有 0 个补丁路由到 L3）→ 误判失败 | 日志字段语义理解偏差 | 改为断言 `L3=0`；并保留「干净 → stage_mean=1.00、ρ=1.000」与「强噪声 stage_mean=2.00」两条方向性断言 |

> 说明：真实法兰上的改善幅度低于合成网格，原因是法兰含大量折痕/孔缘（约 3 成点落在折痕支撑内，
> 会被色散阻尼压低去噪强度）且其固有噪声 σ=0.03 mm 已很小；这是解析级（无学习权重）的预期边界，
> 而非流程错误——路由统计（ρ、层分布、跨级跳过）与上游语义一致。

---

## 6. 验证结果（2026-12-31）

环境：Windows 11 + MSVC 2022，`sh scripts/build.sh --clean` 全量 167 目标 0 错。

| 关卡 | 结果 |
|---|---|
| `pcdv_tests.exe --gtest_brief=1` | **94 / 94 PASS**（v1.8 为 93，新增 1 项 DSNet；另更新注册表/清单计数 20→21） |
| `pcdv.exe --uitest` | 44 PASS / 0 FAIL（空）；`--uitest --open=samples/cube_rgb.asc` → 45 PASS / 0 FAIL |
| `pcdv.exe --selftest` | exit 0；`denoise provider: 6 algos (… denoise.dsnet)` |
| `pcdv_cli list-algos` | 含 `denoise.dsnet  denoise  DSNet 渐进路由去噪` |
| `pcdv_cli param-schema denoise.dsnet` | 返回 7 参数 schema（§4.1） |

**新增单测 `ProviderExecute.DenoiseDsNetRoutingDenoise`（2000 点平面网格，`makeGrid()`）**：

| 段 | 断言要点 | 实测输出 |
|---|---|---|
| 1 干净输入 | `backend=classic/device=cpu`、点数 2000 保持、`log` 含「DSNet 解析移植/层分布」且无「回退」、ρ≥0.95、`stage_mean≤1.2`、漂移<0.02 mm | `rho=1.000 stage=1.00 drift=0.00314` |
| 2 中度噪声 σ=0.12 | ρ 低于干净、RMSE 下降 | `rho=0.968 stage=1.00 rmse 0.1202→0.0640 (47%)` |
| 3 强噪声 σ=0.25 | ρ 更低、`stage_mean > clean+0.3`、RMSE 至少降 8%、点数保持、`log` 含「平均层数」 | `rho=0.704 stage=2.00 rmse 0.2488→0.0785 (68%)` |
| 4 确定性 | 同输入同参数两次执行 `out_xyz` 逐字节一致（`memcmp`） | 通过 |
| 5 参数生效 | `{"patch_size":500,"seed_k":2,"num_modules":2}` 成功、点数保持、`L3=0` | 通过 |
| 6 取消令牌 | `cancel_flag=1` → `PCDV_ERR_ABORTED` | 通过 |

**真实样例（`pcdv_cli run --algo denoise.dsnet`，37 180 点法兰管件）**：

| 输入 | 表面（前 37 000 点）RMSE vs 干净 | 改善 | 耗时（含读盘与指标） |
|---|---|---|---|
| 干净（固有 σ=0.03） | 位移均值 0.034 / p90 0.065 / p99 0.265 / max 1.05 mm | —（保形） | ≈1.40 s |
| 加噪 σ=0.10/轴 | 0.1738 → **0.1619 mm** | **−6.8%** | ≈1.42 s |
| 加噪 σ=0.20/轴 | 0.3473 → **0.3069 mm** | **−11.6%** | ≈1.46 s |

> 点位与输入一一对应（算法保持点数与顺序），因此可直接按索引计算 RMSE；不依赖 Chamfer 指标。

---

## 7. 已知局限与后续

- **不是学习型 DSNet**：上游 `ScaleNet` 与 4 个 `FeatureExtraction` 权重未公开、许可未选定；本实现是
  流程与机制层面的解析复现，不能声称复现论文精度（论文在 PUNet/Kinect 上的 Chamfer 数字不可比）。
  一旦上游发布权重与许可，可新增 `denoise.dsnet-onnx`（或 `stage_backend=onnx` 参数）把 `jetStage`
  替换为 ONNX 模块，同时保留路由/拼接代码。
- **判别器混叠**：解析 ρ（法向自相似）会把真实折痕/孔缘当成噪声（低估 ρ → 倾向更多级）；已用
  色散阻尼与法向门控缓解，但尖锐特征处的去噪强度仍低于平滑区域。
- **改善幅度**：对噪声已很小（σ≈0.03 mm 即间距 6%）的密集点云，主要变化是 `≤0.1 mm` 级整形；
  对 σ≈0.2×间距 的噪声（合成网格）才有 40%+ 的 RMSE 下降。大噪声时默认 `stage_mean` 上升
  （路由生效）但也会平滑细节，建议配合外壳/参数扫描验证。
- **离群点**：算法不做剔除（点数保持，与 DMR 同定位），离群点会被拉回表面约 0.7 mm；需要严格剔除
  离群点时请用 `denoise.sor` / `denoise.ror` 先处理。
- **性能**：37k 点约 1.1–1.5 s（单线程 CPU，`patch_size=1000` 下补丁数 = `seed_k·N/patch_size`），
  250k 点会线性变慢；后续可按补丁并行或缩小 `seed_k`。

---

## 8. 复现命令

```bash
# 构建（改头文件后需 --clean）
sh scripts/build.sh --clean

# 单测（DSNet 专项 / 全量）
out/bin/pcdv_tests.exe --gtest_filter="ProviderExecute.DenoiseDsNetRoutingDenoise"
out/bin/pcdv_tests.exe --gtest_brief=1

# CLI 冒烟（真实样例）
export PATH="/d/SoftwareData/Qt6_5_3/6.5.3/msvc2019_64/bin:/e/Hexagon/TubeInspectSimu/3rdparty/OpenCV:$PATH"
out/bin/pcdv_cli.exe list-algos | grep dsnet
out/bin/pcdv_cli.exe param-schema denoise.dsnet
out/bin/pcdv_cli.exe run --algo denoise.dsnet --input samples/industrial/flange_pipe.xyz --json
```
