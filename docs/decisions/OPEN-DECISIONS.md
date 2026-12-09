# OPEN-DECISIONS 登记册 - 点云深度学习算法验证平台（代号 PCDV）

> 规则：只追加 + 就地关闭（OPEN → RESOLVED，补 Resolution 字段）。每次 Phase 开始时复现未决项。

| Date | Source | Open Item | Related Constraints | Current Leaning | Blocked By | Resolves When | Status |
|------|--------|-----------|---------------------|-----------------|------------|---------------|--------|
| 2026-12-03 | Phase 0 | VS2022 vs VS2026 开发基线 | CUDA / LibTorch / ONNX Runtime 官方编译器支持矩阵 | 倾向 VS2022（生态最稳） | 架构师调研各依赖的官方支持 | 架构师回传选型矩阵后 | RESOLVED（见已决项 2026-12-03 架构师裁决） |
| 2026-12-03 | Phase 0 | 训练能力的实现形态 | 用户要求"训练+推理都要"；LibTorch C++ 训练 vs Python 训练管道（子进程） | 倾向 Python 训练管道 + 平台内任务管理（SOTA 仓库全部是 PyTorch Python 生态） | 架构师验证 | 架构师回传训练架构方案后 | RESOLVED（见已决项 2026-12-03 架构师裁决） |

## 已决项（Resolved）

| Date | Item | Resolution |
|------|------|-----------|
| 2026-12-03 | 点云规模 | 千万级（10M~50M 点）→ LOD 八叉树渲染架构 |
| 2026-12-03 | 推理后端（v1.2 已覆盖，见下方已决项） | ~~ONNX 为主 + LibTorch 兜底（双后端）~~ → 四种全支持 |
| 2026-12-03 | 算法 IO 形态 | 点云 + 深度图混合输入 |
| 2026-12-03 | 训练/推理 | 训练和推理都要 |
| 2026-12-03 | UI 框架 | Qt + Ribbon（复用 E:\Hexagon\TubeInspectSimu）+ OpenGL/GLSL，渲染对标 CloudCompare |
| 2026-12-03 | 项目正式名称（用户拍板） | **鉴云 CloudSentry**（PM 三候选中用户选定；项目代号 PCDV 保留为内部代号） |
| 2026-12-03 | E57 格式支持（用户拍板） | P1 再做，MVP 仅 PLY/PCD/LAS + 16bit PNG/TIFF 深度图 |
| 2026-12-03 | 自有标注数据（用户拍板） | 暂无，训练通道先用公开数据集冷启动（3DMatch/ShapeNet 等），自有数据后续接入 |
| 2026-12-03 | 缺陷类别表（用户拍板） | 用可编辑默认示例类别表（凹坑/划痕/气泡/异物/边缘缺损），后续界面内可改 |
| 2026-12-03 | VS2022 vs VS2026 开发基线（架构师裁决） | **VS2022（v143 工具集，C++20）**。CUDA 12.6 / LibTorch 2.6 / ONNX Runtime 1.20 官方支持矩阵均覆盖 VS2022、未覆盖 VS2026；TubeInspectSimu 现有资产即 v143，迁移成本最低。未来切换仅改 CMake generator。详见 ARCHITECTURE.md §1.1 |
| 2026-12-03 | 训练能力的实现形态（架构师裁决） | **Python 子进程训练管道（Python 3.11 + PyTorch 2.6 cu126）+ 平台内 TrainingManager 任务管理**（QProcess + stdin/stdout JSON-lines 协议 + checkpoint 优雅中止）。三方向 SOTA 均为 PyTorch Python 生态，C++ 重写训练不可行。训练产物经 export_onnx → models/ → ModelRegistry rescan 进推理闭环。详见 ARCHITECTURE.md §6 |
| 2026-12-03 | 三方向算法选型（用户裁决，v1.2） | 用户指示「**明确禁止商用的别选**」，MVP 算法选型锁定 = **去噪 DMR-Denoise（MIT）/ 配准 GeoTransformer（MIT）/ 缺陷 PointNet++（自有实现，无第三方 license）**，三方向均无 license 风险。**PointCleanNet 排除**（CC BY-NC 4.0 禁商用）；**PointCore 排除**（仓库 LICENSE 404，无授权不可商用），保留为 P1 待授权候选。依据 PRD §10.3 / §11.2 联网实测许可证证据 |
| 2026-12-04 | 推理后端（v1.2 用户新决策，覆盖旧双后端） | **四种全支持、4 选 1**：libtorch / ONNX Runtime GPU / TensorRT / Open3D 内置 ML；`IInferenceBackend` 扩为四可插拔实现，默认 ONNX Runtime GPU；新增后端枚举 `ort\|torch\|trt\|open3d` + `backend_status()` 就绪契约。详见 ARCHITECTURE.md §5 + ADR-002/013/014/015/020 |
| 2026-12-04 | 每方向 SOTA 数 + 经典基线（用户新决策 + 架构师建议） | 每方向只落 **1 个 SOTA**；**保留 1 个经典基线**（架构师明确建议：G2 对比可信是核心价值、Open3D 已实现、成本近零，且给 `open3d` 后端真实落点）。详见 ARCHITECTURE.md §12.1 + ADR-016 |
| 2026-12-04 | 依赖版本（架构师裁决） | OpenCV **4.12.0**（复用既有 world lib，不升 5.x）/ Open3D **0.20.0**（官方 C++ 预编译，ABI 经渲染层隔离）；CUDA 锁 **12.6** + 强制 `compute_89/sm_89` gencode（sm_89 自 11.8 支持，避免全栈升 12.8）。详见 ADR-013/019 |
| 2026-12-04 | 构建路线（架构师裁决） | **CMake ≥3.28 + vcpkg manifest**（否定 TubeInspectSimu .vcxproj/MSBuild 路线）；C++20 / Python 3.11 继承不变。详见 ADR-018 |
