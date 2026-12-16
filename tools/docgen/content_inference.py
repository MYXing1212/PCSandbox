# -*- coding: utf-8 -*-
"""模块 07：推理后端与模型仓库（inference）。"""

from . import engine as E

SLUG = "inference"
P = "../../"


def build():
    pages = []
    d_class = E.class_diagram(
        f"{SLUG}-class", "推理后端与模型仓库类图",
        classes=[
            dict(name="IInferenceBackend", stereotype="«interface»", attrs=[],
                methods=[
                    "+ status() : BackendStatus", "+ loadModel(spec : ModelSpec) : PcdvStatus",
                    "+ bind(stream : PcdvStream, in : TensorView, out : TensorView) : PcdvStatus",
                    "+ runAsync() : PcdvStatus", "+ wait(timeoutMs = -1) : PcdvStatus"]),
            dict(name="OrtBackend", stereotype="ONNX Runtime 1.20", attrs=["CUDA EP + CPU EP", "无 GPU 自动落 CPU"],
                methods=["实现五方法；OrtBackendStub 为缺库桩"]),
            dict(name="LibTorchBackend", stereotype="LibTorch 2.6", attrs=["TorchScript 兜底"],
                methods=["实现五方法；LibTorchBackendStub 为缺库桩"]),
            dict(name="TensorRTBackend", stereotype="TensorRT 10.4", attrs=["需 engine；首次推理构建并缓存", "engineFilePresent"],
                methods=["实现五方法；TensorRTBackendStub 为缺库桩"]),
            dict(name="Open3dMlBackend", stereotype="Open3D-ML 0.20", attrs=["需源码编译 PyTorch ops", "LAS/LAZ/E57 读入依赖"],
                methods=["实现五方法；Open3dMlBackendStub 为缺库桩"]),
            dict(name="InferenceManager", stereotype="«singleton»", attrs=[
                "m_ort / m_torch / m_trt / m_open3d", "m_lastBackend : IInferenceBackend*",
                "m_mutex : std::mutex"],
                methods=[
                    "+ instance() : InferenceManager&", "+ backend_status() : vector<BackendStatus>（固定顺序 ort,torch,trt,open3d）",
                    "+ gpuInfo() : GpuInfo", "+ queryGpuMemory(out) : bool",
                    "+ load(spec, pref, usedBackend, usedDevice, err) : IInferenceBackend*",
                    "+ mainStream() : PcdvStream", "- refreshAllStatus()"]),
            dict(name="ModelRegistry", stereotype="«singleton»", attrs=[
                "m_root : string", "m_models : vector<ModelSpec>"],
                methods=[
                    "+ instance() / scan(modelDir) : size_t", "+ latestModel(algoId, out) : bool",
                    "+ findModel(algoId, version, out) : bool", "+ all() / versions(algoId)",
                    "- parseManifest(dir, algoId, version, out)"]),
            dict(name="ModelSpec", stereotype="«struct»", attrs=[
                "algoId / version / backend", "weightPath / onnxPath / torchscriptPath / enginePath",
                "sha256 / maxPoints / needsSecondary / normalizeVoxelCm",
                "inputNames / outputNames / classes / metricsKeys", "commercialOk : bool（false 拒绝入库）"],
                methods=[]),
            dict(name="BackendStatus", stereotype="«struct»", attrs=[
                "id, ready, reason, cudaAvailable", "modelFilePresent, engineFilePresent, device"],
                methods=[]),
            dict(name="TensorView / GpuInfo", stereotype="«struct»", attrs=[
                "TensorView：data*, shape, DType{F32,I64,U8}, name, onDevice",
                "GpuInfo：available, name, totalMemBytes, freeMemBytes"], methods=[]),
            dict(name="CudaContext / ChunkedRunner", stereotype="«internal»", attrs=[
                "CudaContext：主 CUDA stream、1Hz 显存水位、设备缓冲",
                "ChunkedRunner：按 maxPoints 分块；剩余显存 < 2GB 自动减半 BLOCK"], methods=[]),
            dict(name="BackendSelector", stereotype="QComboBox（app）", attrs=["ui : BackendView"],
                methods=["+ refresh() / currentBackend() / setBackend(id)", "+ viewFor(id) : BackendView", "s backendChanged(id)"]),
            dict(name="BackendStatusSource / GpuStatusMonitor", stereotype="«app»", attrs=[
                "BackendStatusSource：包装 InferenceManager::backend_status()",
                "GpuStatusMonitor：1Hz 轮询 GPU 信息并更新状态栏"], methods=[]),
        ],
        relations=[
            dict(a="OrtBackend", b="IInferenceBackend", kind="realization"),
            dict(a="LibTorchBackend", b="IInferenceBackend", kind="realization"),
            dict(a="TensorRTBackend", b="IInferenceBackend", kind="realization"),
            dict(a="Open3dMlBackend", b="IInferenceBackend", kind="realization"),
            dict(a="InferenceManager", b="IInferenceBackend", kind="composition", label="四后端成员", m1="1", m2="4"),
            dict(a="InferenceManager", b="ModelRegistry", kind="dependency", label="读取最新模型元信息"),
            dict(a="InferenceManager", b="CudaContext / ChunkedRunner", kind="dependency", label="stream / 显存水位"),
            dict(a="ModelRegistry", b="ModelSpec", kind="composition", label="入库", m1="1", m2="0..*"),
            dict(a="InferenceManager", b="BackendStatus", kind="dependency", label="产出状态列表"),
            dict(a="IInferenceBackend", b="TensorView / GpuInfo", kind="dependency", label="bind / gpuInfo"),
            dict(a="BackendSelector", b="BackendStatusSource / GpuStatusMonitor", kind="dependency", label="就绪状态"),
            dict(a="BackendStatusSource / GpuStatusMonitor", b="InferenceManager", kind="dependency"),
        ],
        notes=[dict(name="n1", text="所有后端方法返回 PcdvStatus，不跨边界抛异常；\n未用后端零显存 / 零库加载。\n四后端共享主 CUDA stream 与同一 device buffer\n（TensorView 零拷贝）。", attach="IInferenceBackend")],
    )
    d_seq = E.sequence_diagram(
        f"{SLUG}-seq", "模型加载、回退推理与状态灯刷新时序",
        participants=[
            dict(id="ui", label="BackendSelector / 状态栏", kind="boundary"),
            dict(id="dll", label="算法 DLL（loadSotaBackend）", kind="component"),
            dict(id="reg", label="ModelRegistry", kind="object"),
            dict(id="mgr", label="InferenceManager", kind="object"),
            dict(id="ort", label="OrtBackend", kind="object"),
            dict(id="torch", label="LibTorchBackend", kind="object"),
            dict(id="cuda", label="CudaContext / ChunkedRunner", kind="object"),
        ],
        steps=[
            ("msg", "ui", "mgr", "refresh() → backend_status()", "sync"),
            ("msg", "mgr", "mgr", "refreshAllStatus：逐后端检查实现 / 库 / CUDA / 权重 / engine", "self"),
            ("msg", "mgr", "ui", "BackendStatus[4]（ort,torch,trt,open3d）→ 就绪灯 / 灰显 + reason", "reply"),
            ("msg", "dll", "reg", "latestModel(algoId, spec)", "sync"),
            ("msg", "reg", "dll", "ModelSpec（含 backend 偏好、weightPath、maxPoints） / false", "reply"),
            ("msg", "dll", "mgr", "load(spec, pref, usedBackend, usedDevice, err)", "sync"),
            ("msg", "mgr", "mgr", "按回退链 [ort → torch → trt → open3d] 依次尝试", "self"),
            ("msg", "mgr", "ort", "status() / loadModel(spec)", "sync"),
            ("frag_start", "alt", "[OrtBackend 就绪且加载成功]"),
            ("msg", "ort", "mgr", "PCDV_OK（CUDA EP → GPU / CPU EP → CPU）", "reply"),
            ("frag_else", "[Ort 不可用或加载失败]"),
            ("msg", "mgr", "torch", "status() / loadModel(spec)（继续 trt → open3d）", "sync"),
            ("msg", "torch", "mgr", "PCDV_OK 或失败，耗尽返回 nullptr", "reply"),
            ("frag_end",),
            ("msg", "mgr", "dll", "IInferenceBackend* + usedBackend + usedDevice（nullptr → 调用方回退基线）", "reply"),
            ("msg", "dll", "cuda", "分块：ChunkedRunner 按 maxPoints 与显存水位决定块大小", "sync"),
            ("msg", "dll", "mgr", "backend->bind(stream, TensorView in, TensorView out)", "sync"),
            ("msg", "mgr", "ort", "bind(mainStream, in, out)（device buffer 零拷贝）", "sync"),
            ("msg", "dll", "mgr", "backend->runAsync() → backend->wait(timeoutMs)", "sync"),
            ("msg", "mgr", "dll", "输出张量数据 / 状态码（EXEC_FAILED 时由调用方决定回退或报错）", "reply"),
        ],
    )
    d_act = E.activity_diagram(
        f"{SLUG}-activity", "后端就绪判定与加载回退流程",
        nodes=[
            dict(id="s", label="", kind="start"),
            dict(id="st", label="第 i 个后端（ort → torch → trt → open3d）"),
            dict(id="impl", label="编译时已实现？（非 Stub 桩）", kind="decision"),
            dict(id="lib", label="运行库 / DLL 可加载？", kind="decision"),
            dict(id="engine", label="TensorRT 且 engineFilePresent？", kind="decision"),
            dict(id="model", label="modelFilePresent（权重存在）？", kind="decision"),
            dict(id="cuda", label="CUDA 设备可用？", kind="decision"),
            dict(id="readygpu", label="ready=true, device=\"GPU\"\nreason=\"\""),
            dict(id="readycpu", label="ready=true, device=\"CPU\"\n（ORT 无 GPU 自动落 CPU EP）"),
            dict(id="notready", label="ready=false, reason=具体中文原因\n（未编译 / 缺库 / 缺 engine / 缺权重）"),
            dict(id="load", label="loadModel(spec)：按 spec.backend 偏好或回退候选调用"),
            dict(id="ok", label="PCDV_OK？", kind="decision"),
            dict(id="next", label="还有下一候选？", kind="decision"),
            dict(id="ret", label="返回后端指针 + usedBackend / usedDevice"),
            dict(id="none", label="返回 nullptr，err 写最后一次原因\n→ 算法调用方回退经典基线"),
            dict(id="e", label="", kind="end"),
            dict(id="e2", label="", kind="end"),
            dict(id="n1", label="UI 状态灯只读 backend_status()：\nready=false 的项在下拉中灰化，\ntooltip 显示 reason。", kind="note"),
        ],
        edges=[
            ("s", "st"), ("st", "impl"),
            ("impl", "notready", "否（Stub 桩）"), ("impl", "lib", "是"),
            ("lib", "notready", "否"), ("lib", "engine", "是"),
            ("engine", "notready", "是：缺 engine"), ("engine", "model", "否 / 非 TRT"),
            ("model", "notready", "否"), ("model", "cuda", "是"),
            ("cuda", "readygpu", "可用"), ("cuda", "readycpu", "不可用（允许 CPU 的后端）"),
            ("readygpu", "load"), ("readycpu", "load"),
            ("load", "ok"), ("ok", "ret", "是"), ("ok", "next", "否"),
            ("next", "load", "是：下一后端（回退链）"), ("next", "none", "否：全部耗尽"),
            ("ret", "e"), ("none", "e2"), ("notready", "n1", "", "dashed"),
        ],
    )
    d_state = E.state_diagram(
        f"{SLUG}-state", "模型入库与推理会话生命周期状态图",
        states=[
            dict(id="s0", label="", kind="start"),
            dict(id="disk", label="磁盘上的模型目录"),
            dict(id="scanned", label="已扫描（schema 校验通过）"),
            dict(id="rejected", label="拒绝入库（commercial_ok=false / schema 错）"),
            dict(id="latest", label="最新可用 ModelSpec"),
            dict(id="loaded", label="已加载（backend->loadModel）"),
            dict(id="bound", label="已绑定（bind stream/in/out）"),
            dict(id="running", label="推理中（runAsync）"),
            dict(id="done", label="已输出（wait 返回）"),
        ],
        transitions=[
            ("s0", "disk", "放置 models/<algo>/<ver>/model.json"),
            ("disk", "scanned", "ModelRegistry::scan(models/)"),
            ("disk", "rejected", "commercial_ok=false 或清单非法"),
            ("scanned", "latest", "latestModel：权重存在 + 商业许可"),
            ("latest", "loaded", "InferenceManager::load"),
            ("loaded", "bound", "bind(mainStream, in, out)"),
            ("bound", "running", "runAsync()"),
            ("running", "done", "wait(timeout)"),
            ("done", "loaded", "下一分块 / 下一批"),
            ("rejected", "scanned", "修正清单后重新 scan"),
        ],
    )

    b = []
    b.append(E.p("推理层把所有深度学习算法的执行差异收敛到五个方法：<code>status() / loadModel() / bind() / runAsync() / wait()</code>。上层算法 DLL 只面向 <code>InferenceManager</code> 与 <code>ModelSpec</code>，不感知 ONNX Runtime、LibTorch、TensorRT、Open3D-ML 的差异；<code>ModelRegistry</code> 负责把 <code>models/</code> 下的清单与权重变为可查询的 <code>ModelSpec</code>；UI 的状态灯与后端下拉完全由 <code>backend_status()</code> 驱动。"))
    b.append(E.h2(1, "设计目标"))
    b.append(E.ul([
        "<strong>四选一 + 固定回退</strong>：ONNX Runtime（默认）、LibTorch、TensorRT、Open3D-ML；加载失败按 <code>ort → torch → trt → open3d</code> 回退，耗尽后由算法层回退经典基线。",
        "<strong>零成本缺省</strong>：缺库的后端编译为 Stub 桩，状态灯显示灰色并给出中文原因，不阻塞构建与启动，未使用的后端零显存 / 零库加载。",
        "<strong>统一张量视图</strong>：<code>TensorView</code>（裸指针 + shape + dtype + onDevice）与四后端共享的单一主 CUDA stream、同一 device buffer 实现零拷贝桥接。",
        "<strong>显存自适应</strong>：<code>ChunkedRunner</code> 按 <code>ModelSpec.maxPoints</code> 分块，剩余显存低于 2GB 自动减半块大小；<code>CudaContext</code> 以 1Hz 刷新显存水位。",
        "<strong>可追溯</strong>：每次加载把实际使用的 <code>usedBackend / usedDevice</code> 回显给算法 DLL，再写入 <code>metrics_json.device</code>。",
        "<strong>Qt-free</strong>：整个 <code>inference/</code> 不依赖 Qt、不硬依赖 CUDA 头文件（stream 为 <code>void*</code>），便于被四个 DLL 与测试直接复用。",
    ]))
    b.append(E.h2(2, "职责与源码地图"))
    b.append(E.table(
        ["文件", "职责"],
        [
            ["<code>inference/IInferenceBackend.h</code>", "核心契约：<code>GpuInfo</code>、<code>TensorView</code>、<code>ModelSpec</code>、<code>BackendStatus</code>、<code>IInferenceBackend</code> 五方法"],
            ["<code>inference/InferenceManager.*</code>", "单例：四后端成员、<code>backend_status()</code>（固定顺序）、<code>load()</code> 回退链、<code>gpuInfo() / queryGpuMemory() / mainStream()</code>"],
            ["<code>inference/ModelRegistry.*</code>", "扫描 <code>models/&lt;algo_id&gt;/&lt;version&gt;/model.json</code>，按 <code>models/schema/model.schema.json</code> 校验，<code>commercial_ok=false</code> 拒绝入库；<code>latestModel</code> 按语义版本降序取最新可用模型"],
            ["<code>inference/OrtBackend.* / OrtBackendStub.cpp</code>", "ONNX Runtime 1.20：CUDA EP + CPU EP，无 GPU 自动落 CPU；Stub 返回 BACKEND_UNAVAILABLE 并给出原因"],
            ["<code>inference/LibTorchBackend.* / LibTorchBackendStub.cpp</code>", "LibTorch 2.6 TorchScript 兜底实现 / 桩"],
            ["<code>inference/TensorRTBackend.* / TensorRTBackendStub.cpp</code>", "TensorRT 10.4：需 engine（首次推理构建并缓存）；缺 engine 不就绪 / 桩"],
            ["<code>inference/Open3dMlBackend.* / Open3dMlBackendStub.cpp</code>", "Open3D-ML 0.20 第四后端 / 桩；LAS/LAZ/E57 读入依赖 Open3D"],
            ["<code>inference/BackendBase.* / CudaContext.* / ChunkedRunner.h</code>", "四后端公共基类、CUDA 主 stream 与显存水位、分块自适应执行器"],
            ["<code>app/BackendSelector.* / BackendStatusSource.* / GpuStatusMonitor.*</code>", "后端 4 选 1 下拉（未就绪项灰显 + tooltip reason）、状态灯数据源、GPU 1Hz 轮询"],
        ],
    ))
    b.append(E.h2(3, "接口契约"))
    b.append(E.code("""// 五方法统一返回 PcdvStatus（六值），不抛异常跨界\nvirtual BackendStatus status() const = 0;                       // UI 状态灯唯一数据源（指针指向内部静态存储）\nvirtual PcdvStatus loadModel(const ModelSpec& spec) = 0;        // NO_MODEL / BACKEND_UNAVAILABLE / EXEC_FAILED\nvirtual PcdvStatus bind(PcdvStream stream,\nconst TensorView& in, const TensorView& out) = 0; // 共享主 stream + 同一 device buffer，零拷贝\nvirtual PcdvStatus runAsync() = 0;                              // 异步提交到主 stream\nvirtual PcdvStatus wait(int timeoutMs = -1) = 0;                // 显式同步；<0 表示无限等待"""))
    b.append(E.table(
        ["后端 id", "就绪条件（status）", "device", "不可用原因示例"],
        [
            ["<code>ort</code>", "已实现（非 Stub）+ 运行库可加载 + 权重文件存在", "GPU（CUDA EP）或 CPU（无 GPU 自动落 CPU EP）", "「ONNX Runtime 运行库缺失」/「模型文件缺失」"],
            ["<code>torch</code>", "已实现 + LibTorch 运行库可加载 + TorchScript 权重存在", "GPU / CPU", "「LibTorch 未编译（桩）」/「缺少 TorchScript 权重」"],
            ["<code>trt</code>", "已实现 + TensorRT 库加载 + <code>engineFilePresent</code> 或可由 ONNX 构建", "GPU", "「TensorRT engine 未构建」/「无 CUDA 设备」"],
            ["<code>open3d</code>", "已实现 + Open3D-ML 运行库（需源码编译 PyTorch ops）", "CPU / GPU", "「Open3D-ML 未启用 PyTorch ops」"],
        ],
    ))
    b.append(E.p("回退链在 <code>InferenceManager::load(spec, pref, usedBackend, usedDevice, err)</code> 内实现：优先尊重用户偏好与 <code>spec.backend</code>，候选不可用或 <code>loadModel</code> 失败时按固定顺序继续；全部失败返回 <code>nullptr</code>，由算法 DLL 决定回退经典基线并写 <code>log_text</code>。UI 的 <code>BackendSelector</code> 从 <code>backend_status()</code> 构造视图：未就绪项灰化并附 <code>reason</code> tooltip，切换后即时更新状态栏「后端 · 设备」。"))
    b.append(E.h2(4, "静态结构：类图"))
    b.append(E.fig_diagram(P, d_class, "1", "推理后端与模型仓库类图（UML Class Diagram）", E.UML_LEGEND_CLASS))
    b.append(E.h2(5, "动态行为：加载、回退与推理时序"))
    b.append(E.fig_diagram(P, d_seq, "2", "模型加载、回退推理与状态灯刷新时序（UML Sequence Diagram）"))
    b.append(E.h2(6, "处理流程：就绪判定与加载回退"))
    b.append(E.fig_diagram(P, d_act, "3", "后端就绪判定与加载回退活动流程（UML Activity Diagram）"))
    b.append(E.h2(7, "交互与状态：模型入库与推理会话"))
    b.append(E.fig_diagram(P, d_state, "4", "模型入库与推理会话生命周期状态图（UML State Machine Diagram）"))
    b.append(E.h2(8, "模型仓库与清单"))
    b.append(E.ul([
        "目录约定：<code>models/&lt;algo_id&gt;/&lt;version&gt;/</code> 每个算法版本一份 <code>model.json</code> 清单，SOTA 算法另有权重文件（<code>model.onnx</code> / <code>.pt</code> / <code>.engine</code>）。",
        "清单字段：<code>backend</code>、<code>input_schema</code>、<code>output_schema</code>、<code>metrics_def</code>（阈值）、<code>license.commercial_ok</code>（false 直接拒绝入库）、<code>model_files</code>、<code>classes</code>（缺陷类别表）。",
        "扫描入口：app 启动时 <code>main.cpp</code> 扫描 <code>out/bin/../models</code>；算法 DLL 内是各自独立的 <code>ModelRegistry</code> 单例，由 <code>ensureModelsScanned(req)</code> 按 <code>ctx.model_dir</code> 幂等扫描。",
        "纯文本配置（指标阈值、<code>defect.classes.json</code>、<code>register/voxel.json</code>）可直接修改，无需重编。",
    ]))
    b.append(E.h2(9, "设计权衡与边界"))
    b.append(E.table(
        ["决策", "理由 / 权衡"],
        [
            ["固定回退顺序而非任意轮询", "结果可预测、日志可解释；用户偏好优先，但不可用时有序降级"],
            ["缺库编译为 Stub 而非条件编译掉类", "<code>InferenceManager</code> 成员与接口保持稳定，状态灯能给出准确的中文原因"],
            ["进程内单例 + 各 DLL 独立注册表", "静态库链接到不同模块会各自持有一份单例；显式 <code>ensureModelsScanned</code> 消除模型可见性分裂"],
            ["主 CUDA stream 共享 + 同一 device buffer", "避免四套重复的拷贝与同步逻辑，分块推理时降低显存峰值"],
            ["显存 <2GB 自动减半 BLOCK", "在显存受限机器上优先保证任务完成而不是 OOM 失败"],
            ["模型许可证门禁入入库阶段", "<code>commercial_ok=false</code> 的模型即使文件齐全也不参与加载，避免合规风险"],
        ],
    ))
    b.append(E.callout("当前已知限制", E.p("随附权重为合成数据训练/转换的轻量模型（约 1.6 MB），只证明链路与指标可计算，不代表工业件精度；P0–P2 新增的学习型算法尚无随附权重，当前自动回退经典基线。详见仓库 README 与 <code>models/README.md</code>。"), "warn"))
    pages.append((f"modules/{SLUG}/design.html", E.module_page(
        SLUG, "design",
        "ONNX Runtime / LibTorch / TensorRT / Open3D-ML 四后端五方法契约、固定回退链、模型清单扫描与后端状态灯的设计。",
        ["IInferenceBackend", "InferenceManager", "ModelRegistry", "回退链", "BackendSelector", "ChunkedRunner"],
        "\n".join(b))))

    # ------------------------------------------------------------------
    # 使用指南
    # ------------------------------------------------------------------
    g = []
    g.append(E.p("推理后端选择出现在每个算法页签的 Ribbon「推理后端」面板中，默认 ONNX Runtime。本指南说明如何查看后端就绪状态、切换后端、理解回退日志、安装可选依赖与编辑模型清单。"))
    g.append(E.h2(1, "界面上的后端入口"))
    g.append(E.fig_shot(P, "06_denoise_ready.png", "1", "算法页签 Ribbon 中的「推理后端」下拉（当前 ONNX Runtime）；底部状态栏右侧显示当前后端与设备（ONNX Runtime · CPU）"))
    g.append(E.ul([
        "<strong>推理后端下拉</strong>：位于每个算法页签（去噪 / 配准 / 缺陷 / 测量）的 Ribbon 中段。就绪的后端可选；未就绪的后端置灰，鼠标悬停时 tooltip 显示中文原因（缺运行库 / 缺权重 / 缺 engine / 无 CUDA 设备等）。",
        "<strong>状态栏</strong>：右下角持续显示当前推理后端与设备（例如 <code>ONNX Runtime · CPU</code>、<code>ONNX Runtime · GPU</code>、<code>设备 CPU</code>），并随 GPU 监视器 1Hz 刷新。",
        "<strong>Console</strong>：按 <code>Ctrl+`</code> 展开，可看到模型扫描条数、实际执行后端与任何「已回退」日志。",
    ]))
    g.append(E.h2(2, "切换后端与回退规则"))
    g.append(E.ol([
        "进入任一算法页签（例如「点云去噪」），在 Ribbon 的推理后端下拉中选择后端。",
        "执行算法时，DLL 请求 <code>InferenceManager::load(spec, pref)</code>：优先用户选择与模型清单声明的后端；若不可用，按固定顺序 <code>ort → torch → trt → open3d</code> 回退。",
        "如果所有后端都不可用，或算法本身没有随附权重，DLL 自动回退到确定性经典基线，并在 <code>log_text</code> 写明「已回退」（Console 可见）；指标里的 <code>device.backend</code> 为实际使用的值（回退时为 <code>classic</code>）。",
        "在右侧指标面板「结论」卡片下方可看到本次实际使用的 <code>算法 id · backend · 设备</code> 快照与「无 GT，仅自评估」提示。",
    ], "steps"))
    g.append(E.h2(3, "四后端说明与依赖安装"))
    g.append(E.table(
        ["后端", "适用场景", "缺失时的表现", "获取方式"],
        [
            ["ONNX Runtime 1.20（默认）", "多数 DL 算法；有 GPU 用 CUDA EP，无 GPU 自动落 CPU EP", "运行库缺失时下拉灰显；DL 算法回退经典基线", "<code>powershell -ExecutionPolicy Bypass -File tools/fetch_deps.ps1 -OnnxRuntime</code>"],
            ["LibTorch 2.6", "TorchScript 兜底、难导出 ONNX 的算子", "未编译或缺少运行时→灰显；回退链继续", "<code>fetch_deps.ps1 -LibTorch</code>"],
            ["TensorRT 10.4", "低延迟产线路径；首次推理构建 engine 并缓存", "缺 engine 或运行库→灰显，原因「TensorRT engine 未构建」", "<code>fetch_deps.ps1 -TensorRT</code>（或审阅构建选项）"],
            ["Open3D-ML 0.20", "第四后端；LAS/LAZ/E57 读入也依赖它", "未启用 PyTorch ops→灰显；LAS/E57 导入明确报错", "需源码编译 <code>BUILD_PYTORCH_OPS=ON</code>，见 README"],
        ],
    ))
    g.append(E.code("""# 按需获取官方预编译包到 external/（不入 git）\npowershell -ExecutionPolicy Bypass -File tools/fetch_deps.ps1 -OnnxRuntime -LibTorch\n\n# 无 CUDA 机器：构建时关闭 CUDA\ncmake -S . -B out\\release-build -G Ninja -DCMAKE_BUILD_TYPE=Release ^\n-DPCDV_WITH_CUDA=OFF -DCMAKE_PREFIX_PATH="D:/Qt/6.5.3/msvc2019_64"\ncmake --build out\\release-build"""))
    g.append(E.h2(4, "模型仓库与清单维护"))
    g.append(E.ul([
        "模型目录：<code>models/&lt;algo_id&gt;/&lt;version&gt;/model.json</code>（可选 <code>model.onnx</code> / 其他权重）。启动时扫描 <code>out/bin/../models</code>，Console 会打印「模型注册表扫描：N 条」。",
        "修改阈值无需重编：指标阈值在 <code>model.json</code> 的 metrics_def；缺陷类别在 <code>models/defect.classes.json</code>；配准训练体素尺度在 <code>models/register/voxel.json</code>。",
        "许可证门禁：<code>license.commercial_ok=false</code> 的模型会被 <code>ModelRegistry</code> 拒绝入库，状态灯不会把它算作可用权重。",
        "替换 / 新增模型后重启 <code>pcdv.exe</code>（或等待重新扫描）；<code>--selftest</code> 会清点各 DLL 的模型可见性。",
    ]))
    g.append(E.fig_shot(P, "16_console.png", "2", "展开 Console（Ctrl+`）查看模型扫描、实际后端与回退日志"))
    g.append(E.callout("常见问题", E.ul([
        "<strong>下拉里其他三个后端都是灰的？</strong> 这是正常的「缺库编译为桩」：将鼠标悬停可看到原因；需要相应后端时按上表安装依赖并重新配置构建。",
        "<strong>选了 GPU 后端但指标显示 CPU？</strong> 当前机器无可用 CUDA 设备或 CUDA EP 初始化失败，ONNX Runtime 自动落 CPU EP；无 GPU 时这是预期行为。",
        "<strong>日志显示「已回退 SOR / ROR / 法向异常 / ICP」？</strong> 对应 DL 算法缺少权重或后端不可用，DLL 已回退到确定性基线以保证闭环；不要把这类结果当成模型精度结论。",
        "<strong>模型放进 models/ 后状态仍显示缺失？</strong> 检查版本目录、<code>model.json</code> 是否符合 <code>models/schema/model.schema.json</code>、<code>license.commercial_ok</code> 是否为 true，然后重启程序。",
        "<strong>TensorRT 首次推理很慢？</strong> 首次需要构建 engine 并缓存到磁盘，后续加载会显著加快。",
    ]), "warn"))
    pages.append((f"modules/{SLUG}/guide.html", E.module_page(
        SLUG, "guide",
        "如何查看与切换推理后端、理解状态灯与回退日志、安装可选依赖并维护模型清单，含真实界面截图。",
        ["推理后端", "ONNX Runtime", "回退链", "模型清单", "状态栏"],
        "\n".join(g))))
    return pages
