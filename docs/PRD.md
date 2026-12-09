# 鉴云 CloudSentry（内部代号 PCDV）点云深度学习算法验证平台 — 产品需求文档（PRD）

> 版本：v1.2（用户最终裁决增量）| 作者：许清楚（PM）| 日期：2026-12-03
> 上游输入：`docs/UIUX.md`（设计方向基线）、`docs/decisions/OPEN-DECISIONS.md`（Phase 0 已决项）、`docs/ARCHITECTURE.md` v2.0 + ADR-001..016、team-lead 本轮下发的新决策
> 版本沿革：v1.0 → v1.1（4 项新决策）→ v2.1（PM 一致性修正标记，恢复三项已拍板裁决）→ v1.2（本轮用户最终裁决，按 team-lead 编号）。变更全记录见 §10。未决问题见 §9。
> 变更性质：以 v1.0 全文为基线做增量更新。v1.2 依据用户裁决「明确禁止商用的别选」锁定算法选型为 DMR-Denoise / GeoTransformer / PointNet++，PointCleanNet 与 PointCore 均排除。

---

## 1. 产品定位与目标

### 1.1 定位

鉴云 CloudSentry（内部代号 PCDV）是一款**面向工业级 AOI（自动光学检测）软件的点云/Mesh 深度学习算法验证桌面平台**（Windows）。它不是又一个点云编辑器，而是一个**算法实验台**：让算法工程师在真实工业数据（千万级点云 + 深度图）上快速跑通"选择 SOTA 算法 → 推理 → 与经典基线对比 → 量化评估 → 迭代训练"的完整闭环，验证通过后以独立算法 DLL 形态交付给 AOI 主软件集成。

### 1.2 目标用户

| 角色 | 场景 | 核心诉求 |
|---|---|---|
| **算法工程师**（主用户） | 复现/验证点云去噪、配准、缺陷检测的 SOTA 深度学习算法 | 免搭环境：导入数据即跑；一键对比 SOTA vs 经典基线；量化指标直接给出 |
| **计量/检测工程师**（次用户） | 评估算法在实际工件数据上的效果 | 不需要懂模型内部；导入 → 跑 → 看高亮结果 → 出报告 |
| **AOI 主软件集成方**（间接受益） | 消费验证通过的算法 DLL | 稳定的 DLL 接口与明确的精度指标背书 |

### 1.3 产品目标（3 个正交目标）

1. **G1 验证效率**：从"拿到一份新点云数据"到"得到三种算法方向的可量化评估结果"，单次工作流 ≤ 30 分钟（含导入、推理、指标计算），避免工程师自建 Python 脚本环境的数天成本。
2. **G2 对比可信**：任何深度学习算法在平台上都能与 1 个经典基线在相同数据、相同指标口径下对比，指标以"达标/超标"状态色直接呈现，杜绝"看起来挺好"的主观判断。
3. **G3 工业规模可用**：10M~50M 点数据在 RTX 4070 Ti SUPER 16GB 上流畅交互（LOD 渲染 ≥ 30 FPS）且推理不 OOM；无 CUDA 机器可 CPU 回退完成全部功能（性能不保证）。

### 1.4 非目标（Out of Scope）

- 不做通用点云建模/编辑（不是 CloudCompare 替代品，渲染对标 CloudCompare 仅指视口体验）；
- 不做算法 DLL 的工业现场部署运行时优化（验证通过后的集成性能优化属于 AOI 主软件项目）；
- MVP 不做浅色主题（UIUX.md §2 已裁决 Dark-only）。

---

## 2. 用户故事

### 角色A：算法工程师

- **US-01（导入→去噪→对比）**：作为算法工程师，我想导入一份 48M 点的工件 PLY，选择 DMR-Denoise 去噪并执行，然后与 SOR 基线在双视口分屏中滑动对比，并看到两者的 Chamfer 距离指标，以判断该深度学习算法是否值得继续投入。
- **US-02（配准→误差评估）**：作为算法工程师，我想对同一工件的两次扫描点云执行 GeoTransformer 几何变换配准（无 RANSAC，直接输出 4×4 变换），看到 RMSE、旋转/平移误差与重叠率指标，并用红绿叠加视图检查配准失败区域，以验证配准算法对低重叠率数据的鲁棒性。
- **US-03（缺陷检测→高亮与报告）**：作为算法工程师，我想在缺陷检测页签对点云执行 PointNet++ 有监督语义分割推理，缺陷点用红色脉冲高亮、指标面板显示每类召回/误检率（有 GT 时附 AUROC）与分类着色，并一键导出 CSV 指标报告，向主管证明该算法的检出能力。
- **US-04（训练新模型）**：作为算法工程师，我想用"公开数据集预训练 + 自有 AOI 数据微调"的双通道数据策略在平台内发起训练任务，训练过程中状态栏显示进度、完成后新模型可直接出现在算法下拉列表中，以将我的领域数据转化为算法精度提升。
- **US-05（基线对照）**：作为算法工程师，我想在任何页签一键切换到经典基线算法（SOR/ICP/法向异常）重复同一实验，以获得同数据同指标口径的公平对照。

### 角色B：计量/检测工程师

- **US-06**：作为计量工程师，我想导入深度图（16bit TIFF）+ 点云混合数据执行缺陷检测，不接触任何模型参数（使用默认值），直接看到"OK/NG"结论与缺陷位置高亮，以完成工件的质检判断。
- **US-07**：作为计量工程师，我想框选点云局部区域查看点数/包围盒/标量场统计信息，并用测量工具量取缺陷区域尺寸，以编写检测报告。

### 角色C：集成方

- **US-08**：作为 AOI 集成工程师，我想获得验证通过的算法 DLL 及其精度指标清单（含达标阈值），以评估是否将其接入主软件产品线。

---

## 3. 需求池（P0/P1/P2）

> 优先级定义：**P0 = MVP 必须**（首个可用版本缺一不可）；**P1 = 应该有**（MVP 后第一迭代）；**P2 = 可以有**（视资源排期）。
> 编号前缀：F=文件/框架、E=渲染引擎、D=去噪、R=配准、B=缺陷检测、T=训练、G=通用/评估。

### 3.1 P0 — MVP 必须

| 编号 | 需求 | 验收要点 |
|---|---|---|
| **P0-F-01** | 四页签 Ribbon 框架（文件/点云去噪/点云配准/缺陷检测），复用 TubeInspectSimu 的 Qt 6.5.3 + SARibbon，Dark-only 主题 | 页签切换右侧属性面板上下文化；快捷键 1/2/3/4 切换 |
| **P0-F-02** | 四区布局：DB Tree（280px，可折叠）+ 属性/参数面板（320px，可折叠）+ 多视口区 + Console 日志面板 | 默认布局与 UIUX.md §5.1 一致；所有 DockWidget 可停靠/浮动 |
| **P0-F-03** | 点云导入：PLY / PCD / LAS / LAZ（Open3D）+ OBJ / STL（CloudIO 只读复用，Mesh 仅 IO/显示） | 10M 点文件 ≤ 30s 加载完成；加载进度与点数写入 Console |
| **P0-F-04** | 深度图导入：16bit PNG / TIFF | 深度图以灰度/伪彩渲染显示，元数据（尺寸/位深/数值范围）进属性面板 |
| **P0-F-05** | 导出：去噪/配准结果点云（PLY/PCD）、指标 CSV | 导出文件可被 CloudCompare 打开验证 |
| **P0-F-06** | 状态栏：运行状态灯 + 当前任务进度条 + GPU 名称/显存占用 + FPS | 训练/推理任务全程实时刷新（≥1Hz） |
| **P0-E-01** | OpenGL/GLSL 自研渲染引擎：LOD 八叉树渲染，交互对标 CloudCompare | 10M 点加载后旋转/平移/缩放 ≥ 30 FPS（4070 Ti SUPER）；LOD 级别 HUD 显示当前渲染点数 |
| **P0-E-02** | 相机交互：左键旋转、中键平移、滚轮缩放、六视图 + 等轴测 + 贴合包围盒（F 键）、网格/坐标轴开关（G 键） | 与 UIUX.md §8 交互表一致 |
| **P0-E-03** | 着色模式：RGB、法线着色、高度/标量场（viridis）、强度灰度；ColorMap 颜色标尺贴视口右缘联动 | ColorMap 以 256 项 LUT 纹理入 shader；NaN 显示中灰 |
| **P0-E-04** | 渲染控制：点大小滑条（1~8px）、视口背景双档（默认/中性）、多视口布局切换（单/双/四）与相机链接 | 双视口为去噪/配准页签默认布局 |
| **P0-E-05** | 框选与点选：Alt+左键框选统计点数/包围盒；Ctrl+左键点选读坐标入属性面板 | 点选 6px accent 圆环脉冲反馈 |
| **P0-D-01** | 去噪算法 DLL（denoise）：DMR-Denoise 推理（MVP 每方向唯一开源 SOTA，MIT 可商用） | ONNX Runtime 后端；输出去噪点云进 DB Tree "结果"分组 |
| **P0-D-03** | 去噪经典基线：统计离群点移除（SOR，Open3D 实现） | 与深度学习方法同指标口径评估 |
| **P0-D-04** | 去噪评估指标：Chamfer 距离、P2P MSE、去噪前后点数变化（§5 指标口径） | 指标面板 mono 字体展示，附达标/超标状态色 |
| **P0-D-05** | 去噪分屏对比视图：原始 | 原始/结果左右视口 + 滑动分割条，相机默认同步 |
| **P0-R-01** | 配准算法 DLL（registration）：GeoTransformer 几何变换配准（无 RANSAC，MVP 唯一开源 SOTA，MIT 可商用） | 输出配准后点云 + 4×4 变换矩阵（可导出）；输入需按训练体素尺度归一 |
| **P0-R-03** | 配准经典基线：ICP 精配（Point-to-Plane） | 同上 |
| **P0-R-04** | 配准评估指标：RMSE、旋转误差、平移误差、重叠率、配准耗时（§5 口径） | 红绿叠加视图按钮：源红目标绿叠加显示 |
| **P0-R-05** | 源/目标点云选择：从 DB Tree 拖入槽位 | 未指定源/目标时执行按钮 disabled + 提示 |
| **P0-B-01** | 缺陷检测算法 DLL（defect）：PointNet++ 有监督语义分割推理（MVP 唯一 SOTA，自有实现无第三方 license） | 输出逐点缺陷类别标量场 + 每类召回/误检率，有 GT 时附 AUROC（见 §5.3） |
| **P0-B-03** | 缺陷检测经典基线：法向量异常检测 | 无监督，输出异常标量场 |
| **P0-B-04** | 缺陷高亮：缺陷点 --defect-ng 红色脉冲标记（800ms 循环），OK/NG 结论显示 | 高亮可开关；缺陷计数按类别列出 |
| **P0-G-01** | 推理后端抽象层：**四种后端全支持（4 选 1 全局生效）**：libtorch / ONNX Runtime GPU / TensorRT / Open3D 内置 ML；设备选择（GPU/CPU 自动检测）+ 就绪查询 + 回退链 | 四种后端按模型声明选择，某后端不可用走回退链（第四后端默认可能降级，见 §8 / 架构 ADR-006）；无 CUDA 机器全部功能可用；后端与设备显示在状态栏 |
| **P0-G-02** | 推理任务异步执行 + 可中止（Esc / 按钮） | 长任务 UI 不冻结，中止立即生效（≤2s） |
| **P0-G-03** | Console 日志：操作日志、算法输出、警告/错误分级着色 | INFO/WARN/ERROR 三级；时间戳 mono 字体 |

**P0 共 24 条**（v1.0 为 27 条；v1.1 每方向各去掉 1 个第二 SOTA：P0-D-02 / P0-R-02 / P0-B-02 移入 P1）。

> **PM 判断：经典基线保留作为对比项（每方向 1 个）。** 理由：①G2「对比可信」是平台核心价值，SOTA 指标脱离基线无效力；②经典基线（SOR/ICP/法向异常）Open3D 已原生实现，边际成本近零、无 license 风险；③经典基线由 open3d 后端承载，作为无模型文件时的免配置对照路径，基线只是第四后端上的一条零配置分支，非其存在理由（第四后端已在 MVP 源码编译 Open3D-ML 具备真实 PyTorch ML 算子能力，见架构 §12.1）；④与架构师 ADR-016 结论一致。实现约束：基线不得引入第二套推理逻辑，统一经同一 IInferenceBackend 契约调用，与 SOTA 走同一请求/输出契约。

### 3.2 P1 — 应该有

| 编号 | 需求 | 说明 |
|---|---|---|
| **P1-T-01** | 训练管道：Python 训练子进程 + 平台内任务管理（发起/进度/中止/完成后模型入库）——**P1 待排期；v1.0 已裁决「训练+推理都要」保留，非「明确不做」** | 沿用 TubeInspectSimu 内嵌 CPython 3.14 + QProcess + JSON-lines 协议（版本细节由架构师裁决）；对应 OPEN-DECISIONS 第 3/24 项 |
| **P1-T-02** | 训练数据准备 UI：训练集/验证集划分、合成噪声参数（去噪）、增广参数 | 去噪页签"数据准备"组落地 |
| **P1-T-03** | 三方向各支持 1 种 SOTA 的完整训练（去噪：DMR-Denoise；配准：GeoTransformer；缺陷：PointNet++ 语义分割） | 公开数据集预训练 → 自有数据微调 |
| **P1-F-07** | 报告导出：单次实验的算法名/参数/数据/指标/截图 一键导出 HTML/PDF 报告 | 计量工程师交付物 |
| **P1-F-08** | E57 格式导入 | 见 P2 说明——若 Open3D/PCL 支持成本低则提前 |
| **P1-E-06** | 分屏对比完整细节：四视口布局、相机断开同步、误差残差 coolwarm 着色、测量工具 | UIUX §8 中除双视口外的对比细节 |
| **P1-E-07** | 缺陷置信度 turbo 热力着色 + 视口叠加 HUD（坐标/FPS/点数）完善 | UIUX §7 |
| **P1-D-05** | 去噪第二算法：深度学习隐式曲面去噪（IMLS 网络思路）——原 P0-D-02，v1.1 降为 P1 | 视架构评审增加 |
| **P1-R-05** | 配准第二算法：PointDSC/DCPCR 思路（特征匹配 + 一致性过滤）——原 P0-R-02，v1.1 降为 P1 | 视架构评审增加 |
| **P1-B-05** | 缺陷检测第二算法：深度图 CNN 缺陷分类（16bit 深度图）——原 P0-B-02，v1.1 降为 P1 | 视架构评审增加 |
| **P1-G-04** | 指标历史记录：每次实验的指标自动入本地 SQLite，支持横向多次对比 | "验证平台"核心价值延伸 |
| **P1-G-05** | 备选 SOTA 的调研与许可证核实（用于 P1/P2 算法替换决策） | 见 §11 调研结论；PointCore 已排除出 MVP，P1 待授权（GitHub API 无 LICENSE） |

**P1 共 12 条。**

### 3.3 P2 — 可以有

| 编号 | 需求 | 说明 |
|---|---|---|
| **P2-F-09** | 批处理：目录级批量推理 + 批量指标汇总 CSV | 产线数据回归验证 |
| **P2-F-10** | 脚本化：命令行模式 / 简单批处理脚本执行全流程 | CI 集成 |
| **P2-E-08** | 相机动画录制（绕轴旋转视频导出 MP4） | 汇报素材 |
| **P2-G-05** | 浅色主题（Token 架构已预留） | UIUX 明确 MVP 不做 |
| **P2-B-06** | 缺陷类别自定义训练（用户编辑类别表 + 标注工具入口） | 需要标注工具配套，成本高 |
| **P2-F-11** | Mesh（三角网格）输入支持 | Phase 0 提及 Mesh，MVP 以点云为主 |

**P2 共 6 条。**

---

## 4. 三方向算法清单（v1.2 最终裁决：1 个 SOTA + 1 个经典基线，三方向均无 license 风险）

> 组合原则（v1.1 变更，v1.2 锁定）：**每方向只落 1 个 SOTA + 保留 1 个经典基线**。SOTA 保证"验证 SOTA 价值"，经典基线保证"公平对照锚点"（PM 判断见 §3.1，架构 ADR-016 同结论）。第二 SOTA 候选降为 P1。v1.2 依据用户裁决「明确禁止商用的别选」，仅替换去噪（PointCleanNet→DMR-Denoise，CC BY-NC 禁商用）与配准（FCGF→GeoTransformer，工程路径更短），缺陷方向 PointNet++ 保持不变（自有实现，无第三方 license）。PointCore 因仓库 LICENSE 404、无授权不可商用而排除，降为 P1 待授权候选。详见 §10.3 与 §11.2。

### 4.1 点云去噪（Denoise DLL）

| # | 算法 | 类型 | 一句话理由 |
|---|---|---|---|
| D1 | **DMR-Denoise**（MIT） | DL-SOTA（MVP 唯一） | 可微流形重建去噪，MIT 实测可商用，有官方预训练权重与现成推理入口；代价是 2020 方法非绝对 SOTA（见 §11.2） |
| D3 | **统计离群点移除 SOR + 半径滤波** | 经典基线（保留） | 无训练成本、毫秒级执行，是工业现用方法的代表，作为"必须打赢"的下限锚点 |
| D2（P1） | PointCleanNet / 隐式曲面去噪（IMLS） | 备选 SOTA | PointCleanNet 为 CC BY-NC 4.0 禁商用（v2.1 退出 MVP）；IMLS 对 AOI 光滑曲面契合，二者列 P1 |

### 4.2 点云配准（Registration DLL）

| # | 算法 | 类型 | 一句话理由 |
|---|---|---|---|
| R1 | **GeoTransformer**（MIT） | DL-SOTA（MVP 唯一） | CVPR 2022，无 RANSAC 直接输出 4×4 变换（约 100× 加速），低重叠鲁棒，MIT 实测可商用；需尺度归一到训练体素 |
| R3 | **ICP 精配（Point-to-Plane）** | 经典基线（保留） | 工业配准事实标准，作为对照锚点与精配组件复用 |
| R2（P1） | FCGF / PointDSC（特征匹配 + 一致性过滤） | 备选 SOTA | FCGF 为 MIT（v2.1 退出 MVP，MinkowskiEngine Windows 安装风险）；PointDSC 针对低重叠高离群场景 |

### 4.3 缺陷检测（Defect DLL）

| # | 算法 | 类型 | 一句话理由 |
|---|---|---|---|
| B1 | **PointNet++ 语义分割**（自有实现） | DL-SOTA（MVP 唯一） | 逐点缺陷分割，自有实现无第三方 license 风险、工程风险最低；文献与预训练资源最多 |
| B3 | **法向量异常检测** | 经典基线（保留） | 无监督、零标注成本，是当前 AOI 行业常用的传统方法，作为"免标注下限"锚点 |
| B2（P1） | PointCore / 深度图 CNN | 备选 SOTA | PointCore 无 LICENSE（API 404）、需书面授权或论文复现方可商用，v1.2 排除出 MVP；深度图 CNN 消化"深度图输入"形态，2D CNN 生态成熟 |

> 可选增强（P1）：注意力机制分割网络（如 Point Transformer 思路）作为 B 方向第三算法。

---

## 5. 评估指标清单（与 UIUX.md §12 对齐）

> 所有指标在评估面板以 **mono 字体数值 + 状态色（success 达标 / danger 超标 / muted 无参考）** 呈现。阈值示例基于典型 AOI 场景给出默认值，**全部可在设置中按项目修改**——阈值本质是"用户实验的判断标尺"，平台提供缺省值。

### 5.1 去噪指标

| 指标 | 定义/口径 | 默认达标阈值 | 说明 |
|---|---|---|---|
| Chamfer 距离 (CD) | 双向最近邻距离均值（对去噪结果 vs 参考干净点云；无参考时 vs 原始点云的残差口径） | ≤ 噪声 σ 的 50% | 主指标；有 GT 时用对称 CD |
| P2P MSE | 去噪点到参考曲面点集的均方误差 | ≤ 1e-6（按工件尺度归一化） | 精度主指标 |
| 噪声残差 std | 去噪结果相对原始点云偏差的标准差 | 报告值（无阈值） | 无 GT 时表征平滑强度 |
| 点数保持率 | N_out / N_in | 90% ~ 110% | 防止算法靠"大量删点"刷低 CD |
| 耗时 | 推理墙钟时间 | 报告值 | 与 SOR 基线对比呈现 |

### 5.2 配准指标

| 指标 | 定义/口径 | 默认达标阈值 | 说明 |
|---|---|---|---|
| RMSE | 配准后重叠区最近点距离均方根（单位：mm，随数据尺度） | ≤ 0.1 × 点云平均点间距 | 主指标 |
| 旋转误差 | 估计旋转与真值旋转的夹角（有 GT 时）；无 GT 时用两次运行一致性 | ≤ 0.5° | 粗配质量 |
| 平移误差 | 平移向量误差范数 | ≤ 2 × 点间距 | 粗配质量 |
| 重叠率 | 内点（< 阈值距离）点占比 | ≥ 60% | AOI 部分重叠场景的关键 |
| 收敛性 | 是否收敛 + 迭代次数 | 必须收敛 | 未收敛 → danger + 警告 |
| 耗时 | 粗配+精配总时间 | 报告值 | vs ICP 基线对比 |

### 5.3 缺陷检测指标

> v1.2 锁定：缺陷 MVP SOTA = PointNet++ 有监督语义分割，主指标为每类召回率/误检率，有 GT 时附 AUROC；PointCore 的无监督 AUROC/AUPR 口径作为 P1 待授权算法预留。

| 指标 | 定义/口径 | 默认达标阈值 | 说明 |
|---|---|---|---|
| mIoU / mAP | 逐类 IoU 均值（分割）/ AP 均值（分类），需标注 GT | mIoU ≥ 0.6 | 主指标（有 GT，PointNet++ 口径） |
| 每类召回率 Recall | TP / (TP + FN)，逐缺陷类别 | ≥ 90%（关键类如凹坑） | 漏检是 AOI 最贵错误 |
| 每类误检率 FPR | FP / (FP + TN)，逐缺陷类别 | ≤ 5% | 过杀成本指标 |
| 对象级 / 点级 AUROC | 有 GT 时逐件/逐点区分度 | 报告值 | 附加报告值（PointNet++ 有 GT 时附；无监督 AUROC/AUPR 主指标口径预留给 P1 PointCore 待授权算法） |
| OK/NG 判定 | 无 GT 时按置信度阈值 + 最小缺陷面积输出 OK/NG | 置信度 ≥ 0.5 且面积 ≥ 阈值 | 计量工程师模式 |
| 缺陷计数 | 每类别缺陷点数/连通域数 | 报告值 | 面板直接呈现 |

### 5.4 通用规则

- 每次评估自动记录：算法名 + 版本 + 参数快照 + 数据标识 + 指标 + 设备（GPU/CPU、后端），保证可复现；
- "达标/超标"状态色复用 Token：`--success` / `--danger`（UIUX §3 已校准对比度）。

---

## 6. 训练数据策略（对应 OPEN-DECISIONS 第 4 项）

**双通道策略：公开数据集冷启动 + 用户自有 AOI 数据微调。**

| 通道 | 用途 | 说明 |
|---|---|---|
| 通道 1：公开数据集 | 预训练/初始权重 + 平台功能验证 | 平台内置下载脚本与目录约定，开箱即可跑通训练管道 |
| 通道 2：用户自有 AOI 数据 | 领域微调 → 实际精度 | 用户数据经文件页签导入后登记为训练集；标注格式约定需与架构师确认（建议沿用点云分割通用格式 + 平台内转换器） |

各方向起步数据集：

| 方向 | 起步公开数据集 | 理由 |
|---|---|---|
| 去噪 | **PUNet / PCN / ShapeNet**（合成加噪：高斯 σ + 离群率可控） | DMR-Denoise 官方在 PUNet 训练评测并给出预训练权重，GT 天然存在，训练数据可控生成 |
| 配准 | **3DMatch / ModelNet40**（室内 RGB-D 场景对 + 合成物体对） | GeoTransformer 官方提供 3DMatch/KITTI/ModelNet40 预训练权重，配准特征学习的标准基准 |
| 缺陷检测 | **ModelNet40 / ShapeNet-Part**（分割预训练）+ 公开表面缺陷数据（DAGM/NEU 2D 缺陷纹理迁移到深度图） | PointNet++ 用 Part 级标注预训练；工业真实缺陷数据稀缺，2D 缺陷纹理合成深度图是低成本起步路径；Real3D-AD 归档为 P1 无监督候选数据集 |
| 平台整体回归 | **ModelNet40 + 自合成 AOI 工件（CAD 采样 + 噪声/缺陷注入）** | 提供带 GT 的端到端回归测试集，供 QA 使用 |

> 风险提示（需用户知悉）：公开数据集（室内场景/CAD 模型）与 AOI 工件（高精度金属曲面 + 特定缺陷形态）存在域差距，公开数据集只能保证"管道跑通 + 相对排名可信"，绝对精度必须以通道 2 用户数据为准。

---

## 7. 项目名称（已裁决，RESOLVED）

**正式产品名：鉴云 CloudSentry；内部工程代号：PCDV（保留用于仓库名、CMake target 前缀、vcpkg manifest）。**

> 该裁决由用户在 Phase 0 从三个候选中拍板选定，已登记于 `docs/decisions/OPEN-DECISIONS.md`。本轮用户再次明确沿用此名，禁止新建别名（如曾出现的 "AOICloudLab" 为非授权别名，已废弃）。原名候选点瞳 PointPupil、析衡 PointLab 归档不再使用。

---

## 8. 技术约束摘要（来自 Phase 0 已决项，PRD 引用）

| 约束 | 内容 |
|---|---|
| 平台 | Windows 桌面，Qt 6.5.3 + SARibbon（复用 TubeInspectSimu），OpenGL/GLSL 自研渲染（用户明确选原生 QOpenGLWidget + GLSL，不复用 MagnumGLWidget；v1.0 已是此路线，本轮无变化） |
| 数据规模 | 10M~50M 点，LOD 八叉树渲染 + 分块驻留（实现路径按架构 §9 W8：分块 + LOD 视口驻留，50M 全量 GPU 常驻会 OOM；指标口径不变） |
| 推理后端 | **四种全支持（v1.1 变更）**：libtorch / ONNX Runtime GPU / TensorRT / Open3D 内置 ML，4 选 1 全局生效；CUDA 加速，无 CUDA 时 CPU 回退；按模型声明选后端、某后端不可用走回退链（详情见架构 ADR-002/006/013/014/015/020） |
| IO（v1.2 收敛为单一口径，依架构 §1.3） | P0 读：PLY/PCD（Open3D）、LAS/LAZ（Open3D；LAZ 走 LASzip，与 LAS 共用 ReaderDescriptor，仅扩展名 .laz）、OBJ/STL（复用 TubeInspectSimu CloudIO 只读引用不改原工程；Mesh 仅做 IO/显示，几何内核不在 MVP）。P0 写：PLY/PCD 自研 Writer（携带任意标量场/labels 字段）、STL 可写。深度图 16bit PNG/TIFF 走 OpenCV 独立通道、不进格式注册表。E57 不进 P0，用户已裁决留 P1（走 IO 格式扩展点，不引入 libE57Format 到 MVP 依赖） |
| 算法交付 | 三方向独立算法 DLL（denoise / registration / defect），每方向 1 个开源 SOTA + 1 个经典基线 |
| 训练 | 训练 + 推理都要；训练走 Python 子进程（QProcess + JSON-lines 协议），产物导出 ONNX/TorchScript 进推理闭环（继承 v1.0 / OPEN-DECISIONS） |
| 依赖 | OpenCV / Open3D 允许配置最新版本，**具体版本由架构师裁决，PRD 不写死版本号**（v1.1 变更） |
| 硬件基线 | RTX 4070 Ti SUPER 16GB（CUDA compute_89/sm_89 目标，版本由架构裁决） |
| UI/UX | 遵循 UIUX.md：Dark-only、四页签、四区布局、Token 化颜色、Lucide 图标（统一 SVG 图标库，禁止 emoji 作功能图标，禁止紫→粉渐变） |

---

## 9. 待确认问题（需用户拍板）

> v1.1 关闭项：Q1 项目名称已由用户拍板"鉴云 CloudSentry"（见 §7）；Q4 缺陷类别由用户裁定用可编辑默认示例类别表（凹坑/划痕/气泡/异物/边缘缺损）；Q3 自有标注数据用户确认暂无，训练先用公开数据集冷启动。以上均已登记 OPEN-DECISIONS，不再作为未决项。

| # | 问题 | PM 建议 | 影响 |
|---|---|---|---|
| Q2 | **评估指标默认阈值**：§5 中各项默认阈值是否符合贵司实际 AOI 验收标准？ | 阈值设计为可配置，先用 PRD 缺省值 | 评估面板字段与状态色逻辑 |
| Q5 | **E57 优先级**：MVP 是否真实需要 E57（P1）？ | 已收敛：OBJ/STL/LAZ 全部进 P0（依架构 §1.3）；E57 不进 P0、留 P1 走格式扩展点，用户已裁决，无需再确认 | P0/P1 格式范围（已关闭） |
| Q6 | **训练设备**：训练是否固定在本机（4070 Ti SUPER 16GB）？ | 16GB 对 DMR-Denoise / GeoTransformer 级微调够用，batch 可按需减小；训练为 P1 待排期 | 训练管道资源规划 |
| Q7（v1.1 新增，v1.2 部分关闭） | **第四后端能力预期**：Open3D 内置 ML 非独立推理引擎，默认预编译包常不含 ML ops（架构 ADR-006） | 已裁决：MVP 对 Open3D 源码编译（BUILD_PYTORCH_OPS=ON）使其具备真实 PyTorch ML 算子能力；同时保留"按模型声明选后端 + 回退链"，第四后端承载经典基线的免配置对照路径。Q7 能力边界已收敛，不再待用户裁决 | 四后端能力边界（已收敛） |

---

## 10. 变更记录

> 规则：v1.0 已裁决项全部继承，只做增量更新。以下逐条记录变更来源与证据，供 team-lead / 架构 / 设计对齐。

### 10.1 v2.1（本轮一致性修正，先于 v1.1 内容生效）

> 背景：此前一次误写曾把 PRD 覆盖为 v2.0（错误改动产品名/规模/训练管道）。v2.1 依据 Phase 1 一致性检查结果恢复三项用户已拍板裁决，并采纳联网实测支持的 SOTA 选型变更。`docs/decisions/OPEN-DECISIONS.md` 未被本次修改，其原裁决全部保留、无需就地改写。

| # | 恢复/变更项 | 误改状态（已废弃 v2.0） | v2.1 恢复为 | 依据 |
|---|---|---|---|---|
| V1 | 产品正式名 | AOICloudLab（非授权别名） | **鉴云 CloudSentry，PCDV 为内部工程代号**（exe/DLL/目录/CMake 目标用 pcdv 前缀） | OPEN-DECISIONS 已决项第 19 行用户拍板；本轮用户未撤销 |
| V2 | 点云规模 | 百万点级 | **千万级 10M~50M**（LOD 八叉树渲染 + 分块驻留，指标口径不变） | OPEN-DECISIONS 已决项第 14 行；影响渲染架构与性能指标 |
| V3 | 训练管道 | 定性为「明确不做」（RICE 0.33） | **恢复为 P1 计划项**（Python 训练子进程 + 平台内任务管理），不写「明确不做」 | OPEN-DECISIONS 第 17 行「训练和推理都要」+ 第 24 行架构师裁决；RICE 低只作排序，不作否决 |
| V4 | 去噪 MVP SOTA | PointCleanNet | **DMR-Denoise（MIT 实测可商用）** | 联网实测 PointCleanNet 为 CC BY-NC 4.0 禁商用，与架构 §6.4「MIT」记载冲突 |
| V5 | 配准 MVP SOTA | FCGF + ICP 两段式 | **GeoTransformer（MIT，无 RANSAC，约 100× 加速）** | 联网实测 MIT；工程路径更短、低重叠鲁棒；需 2.5cm 体素尺度归一（待架构验证） |
| V6 | 缺陷 MVP SOTA | PointNet++ 语义分割 | **PointCore（无监督少样本，O-AUROC 82.97%）** | 契合「暂无自有标注数据」；商用授权待核实（无 LICENSE，API 404） |
| V7 | 指标口径适配 | 逐类 mIoU/Recall/FPR | 主指标改为对象级/点级 AUROC/AUPR，原分割指标保留供 P1 基线 | 与 V6 无监督算法匹配（§5.3） |
| V8 | 训练起步数据集 | ShapeNet / 3DMatch / ModelNet40 | PUNet / 3DMatch+ModelNet40 / Real3D-AD | 与 V4/V5/V6 官方评测集对齐（§6） |

> **时效说明**：本节 V4~V8 已被 §10.3 v1.2 最终裁决覆盖（缺陷 SOTA 回退 PointNet++、PointCore 排除、指标与数据集回退有监督口径）；V1~V3（产品名/规模/训练）仍有效。
>
> 保留不变的贡献：竞品矩阵（§11.1）、RICE 排序思路、SOTA 候选清单与许可证实测（§11.2）、风险交接（尺度归一、LICENSE 待授权）、四后端升级（C1）、每方向 1 SOTA + 1 基线（C2/C3）、依赖版本交架构裁决（C5）。V1~V3 恢复后，v1.1 的 C6（产品名）、C7（规模实现路径）与本小节一致，不冲突。

### 10.3 v1.2（用户最终裁决：算法选型锁定）

> 来源：用户明确指示「**明确禁止商用的别选**」。team-lead Phase 1 最终裁决，仅基于 License 合规做最小变更；其余 v1.1/v2.1 裁决（CloudSentry、10M~50M、训练 P1、四后端、Open3D MVP 源码编译）全部保留。本节结论覆盖 §10.1 中 v2.1 的 V4~V8（PointCore 相关条目作废）。

| # | 裁决项 | v2.1 状态（作废） | v1.2 最终 | 依据 |
|---|---|---|---|---|
| F1 | 去噪 SOTA | DMR-Denoise | **DMR-Denoise（不变）** | MIT 实测可商用，符合用户裁决 |
| F2 | 配准 SOTA | GeoTransformer | **GeoTransformer（不变）** | MIT 实测可商用，无 RANSAC 工程路径短 |
| F3 | 缺陷 SOTA | PointCore | **PointNet++（自有实现，回退到 v1.0 选型）** | PointCore 仓库 LICENSE 404、无授权不可商用，被用户裁决排除；PointNet++ 自有实现无第三方 license 风险 |
| F4 | PointCleanNet blocking | 已由 DMR 替代 | **确认关闭（已解决）** | CC BY-NC 4.0 禁商用，排除出 MVP |
| F5 | PointCore 状态 | MVP 选定 | **排除，P1 待授权候选** | LICENSE 404，需书面授权或论文复现方可商用 |
| F6 | 缺陷指标口径 | AUROC 主指标 | **回退 mIoU/Recall/FPR 主指标，AUROC 保留为有 GT 时补充** | 与 PointNet++ 有监督分割匹配（§5.3） |
| F7 | 缺陷训练数据集 | Real3D-AD | **回退 ModelNet40/ShapeNet-Part + 深度图缺陷合成** | 与 PointNet++ 有监督训练匹配（§6） |
| F8 | IO 格式范围 | 两处并列存疑 | **收敛：OBJ/STL/LAZ 进 P0，E57 留 P1** | 依架构 §1.3；删除"E57 在 P0"表述（§8/§9 Q5） |
| F9 | 第四后端 | P1 源码编译待定 | **MVP 源码编译 BUILD_PYTORCH_OPS=ON** | team-lead 保留项；Q7 收敛（§9） |
| F10 | 经典基线措辞 | "让第四后端有真实落点避免空转" | **"免配置对照路径，非第四后端存在理由"** | team-lead 第四轮打回要求中性化；架构 §12.1 第 3 条口径（§3.1） |
| F11 | OPEN-DECISIONS 登记 | 无算法选型条目 | **新增已决项：算法选型（用户裁决）** | docs/decisions/OPEN-DECISIONS.md 就地追加 |

> **最终算法选型（三方向均无 license 风险）**：去噪 DMR-Denoise（MIT）+ 配准 GeoTransformer（MIT）+ 缺陷 PointNet++（自有实现）。PointCleanNet（CC BY-NC 4.0）与 PointCore（LICENSE 404）均排除。

### 10.2 v1.1（增量更新）

> 规则：v1.0 已裁决项全部继承，本轮只做增量更新。以下逐条记录变更来源与证据，供 team-lead / 架构 / 设计对齐。

| # | 变更项 | v1.0 | v1.1（本轮） | 来源与证据 |
|---|---|---|---|---|
| C1 | 推理后端 | ONNX Runtime 主 + LibTorch 兜底（双后端） | **四种全支持**：libtorch / ONNX Runtime GPU / TensorRT / Open3D 内置 ML，4 选 1 全局生效 | 用户本轮新决策；架构 §5.1 / ADR-002/013/014/015/020 已落 |
| C2 | MVP 每方向算法数 | 2 个 DL SOTA + 1 个经典基线 | **1 个开源 SOTA + 1 个经典基线**；原第二 SOTA（P0-D-02/R-02/B-02）降为 P1 | 用户本轮新决策；架构「每方向 1 SOTA + 保留 1 基线」+ ADR-016 |
| C3 | 经典基线是否保留 | 保留（隐含） | **明确保留**，PM 判断见 §3.1（G2 核心价值 + 边际成本近零 + 第四后端真实落点 + 与架构一致） | team-lead 要求 PM 判断；架构 ADR-016 同结论 |
| C4 | 渲染路线 | OpenGL/GLSL 自研 LOD 渲染 | 不变（用户明确原生 QOpenGLWidget + GLSL，v1.0 已是此路线） | 用户本轮确认；无冲突 |
| C5 | 依赖版本 | OpenCV / Open3D 可配最新版 | 允许最新版，但**具体版本由架构师裁决，PRD 不写死版本号** | 用户本轮新决策 |
| C6 | 产品名/代号 | 三候选待选 | **鉴云 CloudSentry / 内部代号 PCDV**（用户 Phase 0 已拍板，本轮再次确认沿用；废弃非授权别名） | OPEN-DECISIONS 已决项；用户本轮确认 |
| C7 | 规模指标实现路径 | 10M~50M 点 LOD 八叉树 | 指标口径不变；补充实现路径为分块 + LOD 视口驻留（50M 全量 GPU 常驻会 OOM） | 架构 §9 W8 |
| C8 | 待确认问题 | Q1~Q6 | Q1/Q3/Q4 关闭；保留 Q2/Q5/Q6；新增 Q7（第四后端能力边界） | §9 |

**继承未变的 v1.0 裁决**：产品名（C6 已确认）、10M~50M 规模、训练+推理都要且训练走 Python 子进程、E57 留 P1、暂无自有标注数据走公开数据集冷启动、缺陷类别用可编辑默认示例表、Dark-only、四页签 + 四区布局、三方向经典基线对照（C3 强化）、四区布局像素参数、§5 指标口径、Lucide 图标。

---

## 11. 竞品与 SOTA 调研结论（本轮联网实测补充，支撑 §3/§4 决策）

> 均为本轮真实联网检索；许可证以 GitHub API / 仓库 README 实测为准。不确定项标注"待架构师验证"，不编造链接。竞品对比用于说明平台定位空白；SOTA 候选用于 P1/P2 替换决策。

### 11.1 竞品矩阵（直接竞品 5 + 替代方案 2）

| 竞品 | 核心功能 | 优势 | 劣势（来自公开评测与用户论坛差评） | 定价 | 链接 |
|---|---|---|---|---|---|
| PolyWorks\|Inspector（InnovMetric） | 点云/网格与 CAD 比对、GD&T、偏差分析、报告导出 | 38 种点云格式；ASME/ISO GD&T；PDF/Excel/Word/HTML 报告；多件重复检测 | 仅 Windows；询价制无公开价；定位尺寸检测非算法验证；**无 DL 推理与算法验证闭环** | 询价制（探针版历史约 4000 美元/年/授权） | itechguides.com/products/polyworks-inspector ; polyworks.com |
| ZEISS Inspect（原 GOM Inspect） | 3D 坐标测量、扫描/网格对 CAD 偏差、容差审查 | 免费版入门低；光学量测设备集成好 | 封闭生态；不暴露多后端推理；无 A/B 算法对比 | 免费版 + 商业版 | statpit.com/best/3d-inspection-software |
| CloudCompare（开源） | 点云/网格处理、配准、点到网格距离、偏差热力图、批处理 | 免费跨平台；偏差着色直观；脚本批处理 | **论坛实证**：20 亿点单云上限；分割时内存翻倍崩溃；LoD 在约 1000 万点触发，4070Ti 降至约 11fps；八叉树/法向估计单线程卡死；GD&T 非原生；**无 DL 验证能力** | 免费 GPL | cloudcompare.org/forum/viewtopic.php?t=7446 / 6342 / 5015 |
| InsWorks VDE + ESAI（苏映视） | 2D+3D+AI 一体视觉检测，65+ 3D 工具，C# 脚本，C++/C# SDK | 拖拽组态；工业客户 200+、部署 500+；买断制 | 闭源；面向产线部署非算法验证；不公开可替换推理后端抽象 | 买断 + 维护费 | insnex.com/en |
| Autodesk ReCap Pro / Leica Cyclone 3DR | 扫描转点云/网格、测量、配准、报告 | 端到端 scan-to-mesh；生态成熟 | 面向建模/测绘；无 DL 算法验证；订阅制 | 订阅制 | itechguides.com/products/polyworks-inspector/alternatives |
| **替代：Open3D + Open3D-ML** | 用 MIT 库自研脚本 | MIT 可商用；C++/Python 双前端；内置 ML 扩展 + GPU 加速 | 是库不是产品；无 Ribbon 工作流、无 GT 管理、无批量报告 | 免费 MIT | open3d.org |
| **替代：PCL / 迁移科技 ATOM + 自研脚本** | PCL 算子 + Python 跑模型 + CloudCompare 目视 | PCL 免费算子全；ATOM 图形化组件 | 跨工具坐标系/时序/格式转换工作量大；无统一 ABI 与后端抽象 | PCL 免费；平台另议 | damodev.csdn.net/6b100824e5f4ca4eff95a1f5.html |

**市场空白**：①缺"算法验证平台"这一品类（商业软件卖测量结果，开源库卖算法积木）；②多后端推理无统一 ABI 契约；③大点云验证的性能断层；④"演示效果好、量产翻车"导致的结果可信度缺口——正是本平台 G1/G2/G3 的落点。

### 11.2 SOTA 候选与许可证核实（每方向 3 个，支撑 P1/P2 替换决策）

> **v1.2 最终选型结论（用户裁决：明确禁止商用的别选）**：MVP 三方向 SOTA 锁定为 **DMR-Denoise（去噪，MIT）/ GeoTransformer（配准，MIT）/ PointNet++（缺陷，自有实现无第三方 license）**——这是唯一三方向均无 license 风险的方案。
>
> **PointCleanNet — 已解决（排除）**：官方 README 明确 "Creative Commons Attribution-NonCommercial 4.0 International License...For any commercial uses or derivatives, please contact us"（github.com/mrakotosaon/pointcleannet），与架构文档 §6.4 早期"MIT"记载冲突。用户裁决禁止商用算法，故 PointCleanNet 排除出 MVP，由 MIT 的 DMR-Denoise 替代。此 blocking 已关闭。
>
> **PointCore — 排除，P1 待授权**：仓库 GitHub API 未检测到 LICENSE（404），无书面授权不可商用。用户裁决后排除出 MVP，保留为 P1 候选（需向作者取得书面授权或论文复现）。其 FAISS 近邻搜索非纯 Tensor、四后端只能覆盖特征提取的混合算子边界问题随排除而暂不进入 MVP，若 P1 启用再由架构师定义。

| 方向 | 候选 | 链接 | 许可证（实测） | PyTorch 官方实现 | 数据形态/规模 | 四后端兼容风险 |
|---|---|---|---|---|---|---|
| 去噪 | **DMR-Denoise**（v1.2 MVP 选定） | github.com/luost26/DMRDenoise | **MIT（API 实测 spdx_id=MIT）**，可商用 | 是（PyTorch 1.5.1，有预训练权重） | .xyz/.npy，10k/50k 点 | 自定义 EMD CUDA 算子，在架构锁定栈上的迁移待验证（架构 §12 A6；版本细节由架构裁决，PRD 不写死） |
| 去噪 | PointCleanNet（v1.0 原选型，已排除） | github.com/mrakotosaon/pointcleannet | **CC BY-NC 4.0（禁商用，blocking 已解决）** | 是（PyTorch 1.0 / Py2.7） | .xyz，PUNet 10k/50k 点 | 许可证直接排除；旧栈 Python2.7 |
| 去噪 | P2P-Bridge（ECCV 2024，前沿） | 衍生：github.com/Utkarsh-Mishra444/3D-Point-Cloud-Denoise | 官方仓库许可证未确认（404）→ 待验证 | 是（PyTorch 2.1 + PyTorch3D） | 10k 点 | 依赖 PyTorch3D/torchcluster，导出难 |
| 配准 | **GeoTransformer**（v1.2 MVP 选定） | github.com/qinzheng93/GeoTransformer | **MIT（API 实测 spdx_id=MIT）**，可商用 | 是（PyTorch 1.7.1/CUDA 11.1） | N×3 .npy，输出 4×4；自带 demo | 无需 RANSAC（约 100× 加速）；2.5cm 体素尺度归一 + 旧栈迁移待验证 |
| 配准 | FCGF（v1.0 原选型，v1.2 退出） | github.com/chrischoy/FCGF | **MIT（API 实测 spdx_id=MIT）** | 是 | 3DMatch/KITTI 8192 点 | MinkowskiEngine Windows 安装风险（架构已设 Conv3D 回退 ADR A6）；RANSAC 口径不一致，工程成本高于 GeoTransformer |
| 配准 | PREDATOR（备选） | github.com/prs-eth/OverlapPredator | **MIT（仓库 LICENSE 实测）** | 是（PyTorch 1.7.1/CUDA 11.2） | 点云对 + RANSAC | MinkowskiEngine 依赖；RANSAC 口径不一致 |
| 缺陷 | **PointNet++**（v1.2 MVP 选定，自有实现） | 架构自带实现（torch-points3d 风格） | **自有实现，无第三方 license 风险**，可商用 | 是 | 逐点分割，需标注 GT | 工程风险最低；训练走公开数据集预训练 → 自有数据微调 |
| 缺陷 | PointCore（v2.1 曾选，v1.2 排除） | github.com/liykculzl/PointCore | **无 LICENSE（API 404）→ 无授权不可商用，P1 待授权** | 是（PyTorch + FAISS GPU） | .pcd，Real3D-AD 每类 4 个正常样本 | PointMAE 特征 + FAISS 非纯 Tensor，转 ONNX/TRT 难 |
| 缺陷 | Reg3D-AD / Real3D-AD 基准 | github.com/M-3LAB/Real3D-AD | 数据集 CC BY 4.0；代码无 LICENSE（404）→ 待验证 | 是（含 PatchCore/BTF/M3DM 基线） | .pcd/.ply，对象级/点级 AUROC | 异常图可视化完整，但非纯 Tensor 图 |

**结论**：v1.2 用户裁决「明确禁止商用的别选」后，MVP 三方向 SOTA 锁定为 DMR-Denoise（MIT，去噪）/ GeoTransformer（MIT，配准）/ PointNet++（自有实现无第三方 license，缺陷）——三方向均无 license 风险。PointCleanNet（CC BY-NC 4.0 禁商用）与 PointCore（LICENSE 404 无授权不可商用）均排除，保留为 P1 待授权候选。GeoTransformer 替换 FCGF 的理由是无 RANSAC、工程路径更短。风险交接（DMR EMD 算子迁移、GeoTransformer 尺度归一）见 §10.3 与各候选行。

---

## 附：需求池统计（v1.2）

| 优先级 | 条数 | 变化 |
|---|---|---|
| P0 | 24 | 27 → 24（每方向去掉 1 个第二 SOTA，降入 P1） |
| P1 | 12 | 11 → 12（接收 3 条降级 + 新增许可证调研 1 条，同时 D/R/B 三条原"第三算法"重命名为"第二算法"） |
| P2 | 6 | 不变 |
| **合计** | **42** | 44 → 42（P0 -3，P1 +1） |
