# -*- coding: utf-8 -*-
"""文档中心 index.html 与整体软件架构设计 architecture.html。"""

from . import engine as E


def build():
    pages = []
    # ------------------------------------------------------------------
    # 整体架构图
    # ------------------------------------------------------------------
    d_layers = E.component_diagram(
        "arch-layers",
        "鉴云 CloudSentry 分层组件架构",
        components=[
            # 表现层
            dict(id="ribbon", label="RibbonSetup<br/>五页签动作面板", kind="component"),
            dict(id="mainwin", label="MainWindow<br/>四区布局 / 控制器装配", kind="component"),
            dict(id="controllers", label="PageControllers<br/>File / Denoise / Register / Defect / Measure", kind="component"),
            dict(id="docks", label="DBTree · Properties<br/>Metrics · Console · StatusBar", kind="component"),
            dict(id="vpwidget", label="ViewportLayoutWidget<br/>GlViewportWidget · 悬浮控件", kind="component"),
            # 应用服务
            dict(id="docmodel", label="SceneDocument<br/>场景实体与选中态", kind="box"),
            dict(id="runner", label="AlgoJobRunner<br/>后台线程执行 / 中止", kind="box"),
            dict(id="forms", label="AlgorithmParamForm<br/>BackendSelector · ThemeManager", kind="box"),
            # 渲染
            dict(id="render", label="RenderEngine<br/>RenderObject · Camera", kind="component"),
            dict(id="lod", label="OctreeLod<br/>PointBufferPool（VBO/SSBO）", kind="component"),
            dict(id="depthview", label="DepthImageView<br/>伪彩 / 灰度 + 色标", kind="component"),
            # SDK / 插件
            dict(id="registry", label="ProviderRegistry<br/>插件扫描 / 注册 / selftest", kind="component"),
            dict(id="sdk", label="algo_sdk<br/>PcdvAlgoTypes · C ABI", kind="component"),
            dict(id="dlls", label="算法 DLL（4 个）<br/>pcdv_denoise / register / defect / measure", kind="component"),
            dict(id="algocommon", label="algo_common<br/>校验 · 输出 · 指标 · 模型扫描", kind="component"),
            # 推理
            dict(id="infman", label="InferenceManager<br/>回退链 ort→torch→trt→open3d", kind="component"),
            dict(id="backends", label="IInferenceBackend 实现<br/>ORT · LibTorch · TensorRT · Open3D-ML", kind="component"),
            dict(id="modelreg", label="ModelRegistry<br/>models/ 清单扫描", kind="component"),
            # 公共 / IO
            dict(id="common", label="common<br/>PointCloud · SE3 · KdTree · 法线 · 指标 · 指令映射", kind="component"),
            dict(id="io", label="io<br/>PLY/PCD/ASCII/OBJ/STL · 深度图 · CSV", kind="component"),
            # 外部
            dict(id="qt", label="Qt 6.5 / SARibbon", kind="external", stereotype="framework"),
            dict(id="gl", label="OpenGL 4.3 Core", kind="external", stereotype="graphics"),
            dict(id="runtimes", label="ORT 1.20 / LibTorch 2.6<br/>TensorRT 10.4 / Open3D 0.20", kind="external", stereotype="runtime"),
            dict(id="assets", label="models/ · samples/<br/>out/ · logs/", kind="database"),
        ],
        links=[
            ("ribbon", "mainwin", "动作 trigger / 信号", "dashed"),
            ("mainwin", "controllers", "持有并装配", "both"),
            ("mainwin", "docks", "四区布局", "both"),
            ("mainwin", "vpwidget", "承载视口"),
            ("controllers", "runner", "start / cancel"),
            ("controllers", "docmodel", "add / select"),
            ("controllers", "forms", "schema 表单"),
            ("controllers", "vpwidget", "setObject / fitAll"),
            ("vpwidget", "render", "绘制调用"),
            ("render", "lod", "LOD 选择 / 绘制", "both"),
            ("vpwidget", "depthview", "深度图叠加"),
            ("runner", "registry", "paramSchema / providerFor"),
            ("runner", "sdk", "PcdvAlgoRequest", "dashed"),
            ("registry", "dlls", "LoadLibrary / 7 导出"),
            ("dlls", "sdk", "实现"),
            ("dlls", "algocommon", "复用", "dashed"),
            ("dlls", "infman", "loadSotaBackend / infer"),
            ("infman", "backends", "五方法契约"),
            ("infman", "modelreg", "status / 查找"),
            ("dlls", "modelreg", "ensureModelsScanned"),
            ("render", "common", "PointCloud", "dashed"),
            ("io", "common", "读写产出", "dashed"),
            ("mainwin", "io", "导入 / 导出", "dashed"),
            ("backends", "runtimes", "动态库", "dashed"),
            ("mainwin", "qt", "事件循环 / 控件", "dashed"),
            ("render", "gl", "着色器 / 缓冲", "dashed"),
            ("modelreg", "assets", "扫描", "dashed"),
            ("mainwin", "assets", "读写结果", "dashed"),
        ],
        clusters=[
            dict(title="表现层 app（窗口、Ribbon、控制器、Dock、视口控件）", nodes=["ribbon", "mainwin", "controllers", "docks", "vpwidget"], fill="#101a2c", color="#3d5f96"),
            dict(title="应用服务（场景文档、任务执行器、表单/主题）", nodes=["docmodel", "runner", "forms"], fill="#101c28", color="#326b70"),
            dict(title="渲染层 renderer", nodes=["render", "lod", "depthview"], fill="#12192b", color="#4a5a9a"),
            dict(title="算法插件层 algorithms（独立 DLL）", nodes=["dlls", "algocommon"], fill="#1a1a2b", color="#6a5a9a"),
            dict(title="SDK 与插件加载 algo_sdk", nodes=["registry", "sdk"], fill="#182132", color="#5a6a8a"),
            dict(title="推理层 inference", nodes=["infman", "backends", "modelreg"], fill="#161f28", color="#3f7a68"),
            dict(title="公共领域层 common / io", nodes=["common", "io"], fill="#141c26", color="#4a6070"),
            dict(title="外部依赖与数据资产", nodes=["qt", "gl", "runtimes", "assets"], fill="#12151d", color="#465066"),
        ],
        rankdir="TB",
    )

    d_dataflow = E.activity_diagram(
        "arch-dataflow",
        "端到端数据流",
        nodes=[
            dict(id="s", label="", kind="start"),
            dict(id="imp", label="导入点云 / 深度图<br/>io 解析 → PointCloud / DepthImage"),
            dict(id="doc", label="SceneDocument 登记实体<br/>DBTree 刷新、Properties 展示"),
            dict(id="ro", label="FilePageController 构建 RenderObject<br/>OctreeLod + 上传 VBO/SSBO → 视口显示"),
            dict(id="sel", label="用户选中实体 → onEntitySelected<br/>activeController.setInputEntity"),
            dict(id="run", label="执行算法：AlgoJobRunner 后台线程<br/>ProviderRegistry 取参数 schema 与 DLL"),
            dict(id="exec", label="DLL pcdv_algo_execute<br/>校验 → 推理/基线 → 指标 JSON"),
            dict(id="res", label="AlgorithmResult<br/>outCloud · transform · metricsJson · logText"),
            dict(id="add", label="SceneDocument::addResult<br/>结果实体入库 + RenderObject 创建"),
            dict(id="show", label="视口切换着色 / 高亮<br/>MetricsPanel 展示结论与指标"),
            dict(id="exp", label="可选：导出点云 / 指标 CSV / 测量 JSON<br/>回流训练样本 / 变换矩阵"),
            dict(id="q", label="继续下一组实验？", kind="decision"),
            dict(id="e", label="", kind="end"),
            dict(id="n1", label="每一步的输入、参数、后端、\n耗时都写入 metrics_json，\n可经 CSV 追加汇总。", kind="note"),
        ],
        edges=[
            ("s", "imp"), ("imp", "doc"), ("doc", "ro"), ("ro", "sel"), ("sel", "run"),
            ("run", "exec"), ("exec", "res"), ("res", "add"), ("add", "show"), ("show", "exp"),
            ("exp", "q", "完成实验"), ("q", "run", "是", "dashed"), ("q", "e", "否"),
            ("res", "n1", "", "dashed"),
        ],
    )

    d_seq = E.sequence_diagram(
        "arch-infer-seq",
        "一次算法推理任务的完整时序",
        participants=[
            dict(id="user", label="用户", kind="actor"),
            dict(id="ribbon", label="Ribbon · exec 动作", kind="boundary"),
            dict(id="ctrl", label="AlgorithmPageController", kind="object"),
            dict(id="runner", label="AlgoJobRunner", kind="object"),
            dict(id="worker", label="QThread Worker", kind="object"),
            dict(id="reg", label="ProviderRegistry", kind="object"),
            dict(id="dll", label="pcdv_*.dll", kind="component"),
            dict(id="inf", label="InferenceManager / ModelRegistry", kind="object"),
            dict(id="doc", label="SceneDocument", kind="object"),
            dict(id="view", label="视口 / MetricsPanel", kind="boundary"),
        ],
        steps=[
            ("msg", "user", "ribbon", "点击「执行推理」或自然语言指令", "async"),
            ("msg", "ribbon", "ctrl", "QAction::triggered", "async"),
            ("activate", "ctrl"),
            ("msg", "ctrl", "ctrl", "校验输入 / 后端就绪 / 未在运行", "self"),
            ("msg", "ctrl", "view", "showLoading()，状态栏「推理中」", "async"),
            ("msg", "ctrl", "runner", "start(algoId, inputId, secondaryId, params, backend, depthId)", "sync"),
            ("msg", "runner", "worker", "moveToThread + 启动", "async"),
            ("activate", "worker"),
            ("msg", "worker", "doc", "find(inputId / secondaryId / depth)", "sync"),
            ("msg", "doc", "worker", "PointCloud / DepthImage 引用 + 拷贝请求快照", "reply"),
            ("msg", "worker", "reg", "providerFor(algoId) + paramSchema", "sync"),
            ("msg", "reg", "worker", "函数指针表 + schema JSON", "reply"),
            ("msg", "worker", "dll", "pcdv_algo_execute(&req, &out)", "sync"),
            ("msg", "dll", "dll", "validateRequest → ensureModelsScanned → 分派算法", "self"),
            ("frag_start", "opt", "[DL 算法且模型/后端就绪]"),
            ("msg", "dll", "inf", "loadSotaBackend + infer", "sync"),
            ("msg", "inf", "dll", "TensorView 输出 / 状态码（NO_MODEL → 回退基线）", "reply"),
            ("frag_end",),
            ("msg", "dll", "worker", "outCloud / labels / scalar / metrics_json / log_text", "reply"),
            ("msg", "worker", "dll", "pcdv_algo_free_output(&out)", "sync"),
            ("deactivate", "dll"),
            ("msg", "worker", "runner", "finished(AlgorithmResult, status)", "async"),
            ("deactivate", "worker"),
            ("msg", "runner", "ctrl", "onFinished(result)", "async"),
            ("deactivate", "runner"),
            ("msg", "ctrl", "doc", "addResult(parentId, algoId, cloud, metricsJson)", "sync"),
            ("msg", "doc", "ctrl", "新结果实体 id + entityAdded 信号", "reply"),
            ("msg", "ctrl", "view", "新建 RenderObject；Defect/Measure → Classify + 高亮", "async"),
            ("msg", "ctrl", "view", "showResult(metricsJson, algoId, backend)", "async"),
            ("msg", "ctrl", "user", "状态栏「完成」+ 指标结论 / 缺陷计数", "reply"),
        ],
    )

    d_fallback = E.activity_diagram(
        "arch-fallback",
        "后端选择与算法回退链",
        nodes=[
            dict(id="s", label="", kind="start"),
            dict(id="req", label="收到执行请求（algoId + backend 偏好 + model_dir）"),
            dict(id="scan", label="ModelRegistry::scan(models/)<br/>加载 model.json 与权重路径"),
            dict(id="dl", label="算法是 DL 且 model.onnx 存在？", kind="decision"),
            dict(id="order", label="按固定顺序尝试就绪后端：<br/>ort → torch → trt → open3d"),
            dict(id="ok", label="后端就绪？", kind="decision"),
            dict(id="call", label="加载模型并推理（分块 / 设备选择）<br/>返回 PCDV_OK"),
            dict(id="nxt", label="尝试下一后端", kind="decision"),
            dict(id="fallback", label="无可用后端 / 无权重<br/>回退确定性经典基线"),
            dict(id="log", label="log_text 明示「已回退」；<br/>metrics_json 记录 backend=classic, device=cpu"),
            dict(id="metric", label="计算统一指标并写 metrics_json<br/>（含 elapsed_ms / 指标快照）"),
            dict(id="ret", label="返回 PCDV_OK 与输出缓冲"),
            dict(id="end", label="", kind="end"),
            dict(id="fail", label="仍失败：释放输出，返回错误码", kind="action"),
            dict(id="ferr", label="", kind="end"),
        ],
        edges=[
            ("s", "req"), ("req", "scan"), ("scan", "dl"),
            ("dl", "order", "是"), ("dl", "fallback", "否：经典算法或未配置模型"),
            ("order", "ok"), ("ok", "call", "就绪"), ("ok", "nxt", "不可用"),
            ("nxt", "order", "还有候选", "dashed"), ("nxt", "fallback", "全部耗尽"),
            ("call", "metric"), ("fallback", "log", "基线成功"), ("log", "metric"),
            ("fallback", "fail", "基线失败"), ("fail", "ferr"),
            ("metric", "ret"), ("ret", "end"),
        ],
    )

    d_deploy = E.component_diagram(
        "arch-deploy",
        "构建产物与运行时部署布局",
        components=[
            dict(id="exe", label="out/bin/pcdv.exe<br/>主程序（含渲染 / 控制器）", kind="component"),
            dict(id="dlls", label="out/bin/plugins/*.dll<br/>pcdv_denoise / register / defect / measure", kind="component"),
            dict(id="models", label="models/<algo>/<ver>/<br/>model.json + model.onnx", kind="database"),
            dict(id="runtime", label="out/bin/*.dll<br/>SARibbonBar · ORT · LibTorch 运行库", kind="component"),
            dict(id="localdata", label="out/reports · out/active_learning<br/>logs/ · out/metrics/*.csv", kind="database"),
            dict(id="qt", label="Qt 6.5.3 bin<br/>（需在 PATH）", kind="external", stereotype="runtime"),
            dict(id="opencv", label="OpenCV 4.12 bin<br/>（可选，深度图读入）", kind="external", stereotype="optional"),
            dict(id="gpu", label="NVIDIA GPU + CUDA 12.x<br/>（无则 CPU EP）", kind="external", stereotype="hardware"),
            dict(id="classes", label="models/defect.classes.json<br/>models/register/voxel.json", kind="database"),
        ],
        links=[
            ("exe", "dlls", "运行时扫描 plugins/ 并 LoadLibrary", "dashed"),
            ("exe", "runtime", "SARibbonBar / Qt6 链接"),
            ("exe", "qt", "Core/Gui/Widgets/OpenGL", "dashed"),
            ("exe", "opencv", "可选深度图解码", "dashed"),
            ("dlls", "models", "按 model_dir 扫描", "dashed"),
            ("dlls", "classes", "类别表 / 体素尺度", "dashed"),
            ("runtime", "gpu", "CUDA EP / TensorRT"),
            ("exe", "localdata", "导出与日志", "both"),
        ],
        clusters=[
            dict(title="应用部署目录 out/", nodes=["exe", "dlls", "runtime"], fill="#101a2c", color="#3d5f96"),
            dict(title="仓库数据资产", nodes=["models", "classes"], fill="#101c28", color="#326b70"),
            dict(title="产物 / 日志", nodes=["localdata"], fill="#161f28", color="#3f7a68"),
            dict(title="机器环境依赖", nodes=["qt", "opencv", "gpu"], fill="#12151d", color="#465066"),
        ],
        rankdir="LR",
    )

    # ------------------------------------------------------------------
    # 架构页正文
    # ------------------------------------------------------------------
    b = []
    b.append(E.p("CloudSentry（内部代号 PCDV）是面向工业 AOI 的点云深度学习算法验证平台：Windows 桌面端、C++20 / Qt 6 / OpenGL 4.3 自研渲染，四个算法方向分别编译为独立 C ABI DLL，共享同一套推理后端抽象、同一套指标口径与同一个可复现的实验会话。"))
    b.append('<div class="kpi-row">'
             '<div class="kpi"><div class="v">4</div><div class="k">算法 DLL（去噪 / 配准 / 缺陷 / 测量）</div></div>'
             '<div class="kpi"><div class="v">17</div><div class="k">已登记算法 id</div></div>'
             '<div class="kpi"><div class="v">7</div><div class="k">C ABI 导出函数</div></div>'
             '<div class="kpi"><div class="v">4+1</div><div class="k">推理后端 + 经典兜底</div></div>'
             '<div class="kpi"><div class="v">8M</div><div class="k">渲染点预算上限（VBO+SSBO 分块）</div></div>'
             '</div>')

    b.append(E.h2(1, "系统定位与架构原则"))
    b.append(E.ul([
        "<strong>实验台而非编辑器</strong>：每个动作围绕「导入 → 推理 → 前后对比 → 误差着色 → 定量指标 → 导出」闭环，不做模型编辑。",
        "<strong>算法以 DLL 交付</strong>：四个方向独立编译、独立版本、热替换；DLL 内部不跨边界传 STL，只用 POD 与 C 字符串；验证通过即可嵌入 AOI 主软件。",
        "<strong>业务不感知后端</strong>：ONNX Runtime / LibTorch / TensorRT / Open3D-ML 统一到 <code>IInferenceBackend</code>，缺失时按 <code>ort → torch → trt → open3d</code> 固定顺序回退并写日志。",
        "<strong>可复现的同一口径</strong>：每个算法输出统一的 <code>metrics_json</code>（算法 id、参数、backend/device 快照、指标数组），深度学习算法与同方向经典基线在同一份数据上并排跑。",
        "<strong>降级不静默</strong>：缺权重 / 缺后端时回退经典基线，并在 <code>log_text</code> 与 Console 中明示「已回退」，指标里保留真实执行路径。",
        "<strong>可无头验收</strong>：<code>--selftest</code>（ABI 握手）、<code>--uitest</code>（进程内 UI 命中测试）、<code>--shot</code> / <code>--docshots</code>（Qt 自渲染截图）都不依赖窗口是否被遮挡。",
    ]))

    b.append(E.h2(2, "总体分层架构"))
    b.append(E.p("系统自上而下分为表现层、应用服务层、渲染层、算法插件层、SDK 与插件加载层、推理层、公共领域层与外部依赖八块。依赖方向严格向下：算法 DLL 不依赖 Qt/GUI，只依赖 <code>algo_sdk</code>、<code>algo_common</code>、<code>common</code>、<code>inference</code> 与系统运行库；渲染层只依赖 <code>common</code> 的 <code>PointCloud</code> 数据结构。"))
    b.append(E.fig_diagram("", d_layers, "1", "CloudSentry 分层组件架构（UML 组件图）"))

    b.append(E.h2(3, "运行时组件交互"))
    b.append(E.p("主窗口 <code>MainWindow</code> 负责装配而不是实现业务：它创建 <code>SceneDocument</code>、共享的 <code>AlgoJobRunner</code>、五个页面控制器（文件 + 四个算法方向）与四区 Dock，并把 Ribbon 动作、数据树选中、控制器信号、视口悬浮控件接线起来。控制器是每个页签的业务编排者：向场景文档取输入、向 <code>ProviderRegistry</code> 取算法元信息与参数 schema、通过 <code>AlgoJobRunner</code> 驱动后台线程、把结果写回 <code>SceneDocument</code> 并刷新指标与视口。"))
    b.append(E.table(
        ["层次", "关键组件", "职责", "源码位置"],
        [
            ["表现层", "MainWindow / RibbonSetup / PageControllers / Docks / ViewportControlsWidget", "窗口布局、动作定义、页签编排、面板刷新", "app/"],
            ["应用服务", "SceneDocument / AlgoJobRunner / AlgorithmParamForm / BackendSelector / ThemeManager", "场景实体状态、异步任务、schema 驱动表单、主题令牌", "app/"],
            ["渲染层", "RenderEngine / RenderObject / OctreeLod / PointBufferPool / Camera / ViewportLayoutWidget / DepthImageView", "OpenGL 绘制、LOD 选择、拾取、色标、布局", "renderer/"],
            ["算法插件层", "pcdv_denoise / pcdv_register / pcdv_defect / pcdv_measure + algo_common", "17 个算法的校验、推理 / 基线、指标与日志", "algorithms/"],
            ["SDK 与加载", "PcdvAlgoApi.h / AlgoProvider.h / ProviderRegistry", "C ABI 契约、DLL 扫描、函数表、参数 schema、selftest", "algo_sdk/"],
            ["推理层", "IInferenceBackend / InferenceManager / ModelRegistry / 四后端实现", "模型清单、后端就绪判定、回退链、张量推理", "inference/"],
            ["公共领域", "PointCloud / DepthImage / SE3 / KdTree / NormalEstimator / MetricsContainer / CommandIntent / Log", "与 UI 无关的数据结构与算法基础设施", "common/"],
            ["IO", "PointCloudIO / DepthImageIO / CsvExporter + formats/", "PLY/PCD/ASCII/OBJ/STL、16/8bit 深度图、CSV 追加", "io/"],
        ],
    ))

    b.append(E.h2(4, "端到端数据流"))
    b.append(E.p("一次典型实验的数据流如下：导入文件后，解析产物被封装成 <code>SceneDocument</code> 中的 <code>SceneEntity</code>；创建 <code>RenderObject</code> 后由八叉树 LOD 与缓冲区池上传到 GPU；用户选中实体触发 <code>onEntitySelected</code>，把实体 id 交给当前页签控制器的 <code>setInputEntity</code>；执行后返回的 <code>AlgorithmResult</code> 以「结果实体」形式入库（携带 <code>parentId</code> 与 <code>algoId</code>），可在数据树中单独显隐、导出或作为下一次算法输入。"))
    b.append(E.fig_diagram("", d_dataflow, "2", "从导入到导出的端到端活动流程"))

    b.append(E.h2(5, "线程与并发模型"))
    b.append(E.table(
        ["线程", "承载内容", "规则"],
        [
            ["GUI 主线程", "Qt 事件循环、所有 QWidget、OpenGL 上下文、SceneDocument、控制器槽函数、渲染绘制", "不做长耗时 IO 与推理；仅在结果到达后做 O(N) 的对象包装（八叉树构建按需懒执行）"],
            ["IO 后台线程（文件导入）", "PointCloudIO / DepthImageIO 解析文件，进度回调回主线程", "成功后通过信号回主线程加入场景文档"],
            ["推理 Worker 线程（AlgoJobRunner）", "<code>pcdv_algo_execute</code>、<code>pcdv_algo_free_output</code>；请求持有输入点云的深拷贝快照", "同一时刻只允许一个任务；取消通过 <code>PcdvJobContext</code> 原子标志位协作式中止；输出在 worker 线程释放，仅结果值对象跨线程回传"],
            ["CUDA / 推理运行时线程", "ORT CUDA EP、LibTorch、TensorRT 内部线程池", "由各运行时管理；分块推理控制单次显存占用"],
        ],
    ))
    b.append(E.callout("线程安全约定", E.ul([
        "<code>PcdvJobContext</code> 内的取消标志为原子变量，DLL 在分块循环、算法迭代中轮询 <code>pcdv_job_cancelled</code>。",
        "DLL 侧 <code>ModelRegistry</code> 与 app 侧是不同静态库单例，插件内通过 <code>ensureModelsScanned(req)</code> 按 <code>ctx.model_dir</code> 幂等扫描。",
        "所有 <code>PcdvAlgoOutput</code> 内指针由 DLL 分配，必须调用 <code>pcdv_algo_free_output</code> 归还，禁止跨 CRT 释放。",
    ])))

    b.append(E.h2(6, "算法 DLL 契约与插件加载"))
    b.append(E.code("""// algo_sdk/PcdvAlgoApi.h —— 7 个 C ABI 导出（ABI 版本 1）
uint32_t    pcdv_algo_abi_version(void);
const char* pcdv_provider_id(void);
const char* pcdv_list_algorithms(void);                 // JSON 数组
const char* pcdv_param_schema(const char* algo_id);     // JSON schema
PcdvStatus  pcdv_algo_execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out);
void        pcdv_algo_free_output(PcdvAlgoOutput* out);
PcdvStatus  pcdv_provider_selftest(const char* model_dir, char* report, size_t cap);"""))
    b.append(E.table(
        ["POD 结构", "sizeof", "关键字段", "说明"],
        [
            ["<code>PcdvAlgoRequest</code>", "184 B", "algorithm_id, params_json, input, secondary, depth, ctx", "输入主点云、次级点云（配准目标 / GT）、可选深度图与任务上下文（model_dir / cancel flag / progress）"],
            ["<code>PcdvPointBuffer</code>", "40 B", "xyz, rgb, normals, labels, scalar, scalar_dim, count", "SoA 缓冲视图，由调用方持有；不跨 DLL 传 STL"],
            ["<code>PcdvImageBuffer</code>", "24 B", "depth, w, h, scale, offset", "深度图；标定公式 depth_mm = raw × scale + offset"],
            ["<code>PcdvJobContext</code>", "48 B", "model_dir, cancel flag, progress callback", "取消 / 进度 / 模型目录"],
            ["<code>PcdvAlgoOutput</code>", "112 B", "out_xyz, out_count, out_labels, out_scalar, transform[16], metrics_json, log_text", "输出点云、逐点标签与标量、SE(3) 行主序矩阵、指标 JSON、日志文本"],
        ],
    ))
    b.append(E.p("布局由 <code>algo_sdk/PcdvAlgoTypes.h</code> 的 <code>#pragma pack(push, 8)</code> 与 <code>static_assert(sizeof/offsetof)</code> 在编译期锁定；<code>ProviderRegistry::scanPlugins</code> 按 <code>plugins/*.dll</code> 扫描，校验 ABI 版本与 <code>pcdv_provider_id</code> 后缓存函数表，<code>--selftest</code> 逐个 DLL 握手并清点模型。"))
    b.append(E.p("状态码：<code>PCDV_OK=0</code> / <code>PCDV_ERR_INVALID_ARG=1</code> / <code>PCDV_ERR_NO_MODEL=2</code> / <code>PCDV_ERR_BACKEND_UNAVAILABLE=3</code> / <code>PCDV_ERR_EXEC_FAILED=4</code> / <code>PCDV_ERR_ABORTED=5</code>。"))

    b.append(E.h2(7, "推理后端与回退链"))
    b.append(E.p("<code>InferenceManager</code> 维护四个后端的实现与就绪状态，按用户选择或默认偏好执行；后端不可用（未编译、缺 DLL、缺 engine、无 CUDA 设备）时按固定顺序 <code>ort → torch → trt → open3d</code> 回退，全部不可用或算法未随附权重时，由算法 Provider 回退到确定性经典基线，并在 <code>log_text</code> 写明回退原因。"))
    b.append(E.fig_diagram("", d_fallback, "3", "后端选择与算法回退链（UML 活动图）"))
    b.append(E.table(
        ["后端", "状态", "适用场景", "回退行为"],
        [
            ["ONNX Runtime 1.20", "完整实现（默认）", "多数 DL 算法，CUDA EP + CPU EP", "无 GPU 自动落 CPU EP"],
            ["LibTorch 2.6", "完整实现", "TorchScript 兜底、难导出 ONNX 的算子", "不可用时下一个候选"],
            ["TensorRT 10.4", "需 engine", "低延迟产线路径，首次推理构建 engine 并缓存", "缺 engine / 运行库时跳过"],
            ["Open3D-ML 0.20", "需源码编译 PyTorch ops", "第四后端 + LAS/LAZ/E57 读入", "不可用则回退经典基线"],
        ],
    ))

    b.append(E.h2(8, "一次推理任务的完整时序"))
    b.append(E.fig_diagram("", d_seq, "4", "一次算法推理任务完整时序（UML 顺序图）"))

    b.append(E.h2(9, "构建、部署与验证"))
    b.append(E.fig_diagram("", d_deploy, "5", "构建产物与运行时部署布局（UML 部署/组件图）"))
    b.append(E.table(
        ["入口", "命令", "通过标准"],
        [
            ["ABI 握手", "<code>out/bin/pcdv.exe --selftest</code>", "四个 DLL <code>status=0</code>，算法清点 5 / 3 / 7 / 2"],
            ["UI 自检", "<code>out/bin/pcdv.exe --uitest</code>（可加 <code>--open=samples\\cube_rgb.asc</code>）", "<code>RESULT 19 PASS 0 FAIL</code> / 带数据 <code>20 PASS</code>"],
            ["单元 / 冒烟", "<code>out/bin/pcdv_tests.exe</code>", "43 项 gtest 全部通过（ABI 布局、算法注册表、指标、模型扫描、法线、网格、深度图、指令映射、四 DLL 真实执行）"],
            ["截图 / 配图", "<code>out/bin/pcdv.exe --docshots=docs/assets/screenshots</code>", "<code>DOCSHOTS DONE 16/16</code>，驱动真实主窗口采集本文档所用截图"],
        ],
    ))
    b.append(E.p("构建为 CMake + Ninja + MSVC v143（C++20），产物统一落 <code>out/</code>：<code>out/bin/pcdv.exe</code>、<code>out/bin/plugins/*.dll</code>、<code>out/lib</code>。Qt 6.5.3 与 SARibbon 为 GUI 必需；OpenCV、ONNX Runtime、LibTorch、TensorRT、Open3D、CUDA 均为可选依赖，缺失时分别关闭对应能力或编译为桩，不会导致构建失败。"))

    b.append(E.h2(10, "关键架构决策"))
    b.append(E.table(
        ["决策", "取舍与理由"],
        [
            ["算法用独立 DLL + 纯 C ABI 而非静态库或进程内插件", "四个方向独立版本与交付边界；ABI 版本号 + 编译期布局断言避免二进制漂移；STL 不跨边界，跨 CRT 释放风险由 free_output 收敛"],
            ["DLL 与 app 各自维护 ModelRegistry 单例并由插件自行幂等扫描", "静态库单例在不同模块各有一份；显式 ensureModelsScanned 消除「app 认为有模型、DLL 认为没有」的分裂"],
            ["推理后端抽象 + 固定回退顺序", "离线验证环境缺少 GPU / TensorRT 是常态；固定顺序保证结果可预测，回退原因可在 Console 追溯"],
            ["无权重 DL 算法回退到经典基线并写 log_text", "保证 17 个算法 id 在任意机器上都能跑通闭环；明确标注「已回退」，避免把兜底结果误当模型精度"],
            ["自研 OpenGL 渲染 + 八叉树 LOD + 固定 8M 容量缓冲池", "保证百万级点云交互帧率，避免引入重型渲染框架；预算上限夹紧到 8M，超限丢弃最远 LOD 节点"],
            ["结果实体统一入 SceneDocument 并可再作为输入", "前后对比、结果导出、主动学习回流、连续配准都复用同一条实体链路，无需额外旁路数据结构"],
            ["无头验收入口内置在 pcdv.exe", "宿主 IDE 常驻置顶导致系统级截屏/合成点击不可靠；进程内命中测试与 QWidget::grab 截图可重复、可自动化"],
        ],
    ))

    b.append(E.h2(11, "目录结构与文档维护约定"))
    b.append(E.code("""app/          主程序：Ribbon 页签、四区布局、数据树、属性/参数面板、Console、状态栏、UI 自检、文档截图采集
renderer/     OpenGL 渲染引擎：八叉树 LOD、相机、着色、色标条、网格轴、HUD、视口布局、深度图叠加
algorithms/   四个算法 DLL（pcdv_denoise / pcdv_register / pcdv_defect / pcdv_measure）+ algo_common
inference/    推理后端抽象（ORT / LibTorch / TensorRT / Open3D-ML）+ 模型注册表 + CUDA 上下文
algo_sdk/     DLL 契约（C ABI 头文件）+ Provider 加载与注册
common/       点云、标量场、SE(3)、KD 树、法线估计（含加权 PCA）、指标容器、自然语言指令映射、日志
io/           点云读写（PLY/PCD/ASCII/OBJ/STL）、深度图读写、CSV 指标导出
models/       模型仓库（manifest + 轻量 ONNX + 类别表 + 配准体素配置）
samples/      示例点云与深度图
tests/        gtest 套件
docs/         Markdown 原始文档 + 本套 HTML 文档（index.html / architecture.html / modules/*/design.html|guide.html）
tools/        依赖拉取脚本 + 文档生成器 docgen/"""))
    b.append(E.callout("文档维护约定", E.p("本套 HTML 文档与源码同步维护：新增功能模块、调整接口契约或界面交互时，同步更新对应 <code>design.html</code> 与 <code>guide.html</code> 以及本架构页；文档只描述当前实现，不保留历史修改记录。配图由 <code>pcdv.exe --docshots</code> 重新采集真实界面截图，图由 <code>python tools/docgen/build_docs.py</code> 重新生成。"), "ok"))

    arch_html = E.shell(
        dict(
            title="整体软件架构设计",
            kind="arch",
            eyebrow="arch",
            lede="分层组件、运行时交互、线程模型、DLL 契约、回退链与部署布局的总览。",
            tags=["C++20", "Qt 6.5.3", "OpenGL 4.3", "C ABI", "ONNX Runtime", "CMake + Ninja"],
            crumbs=E.crumbs("", ("文档中心", "index.html"), ("整体软件架构设计", None)),
        ),
        "\n".join(b),
        prefix="",
        css_href="assets/doc.css",
        base="",
    )
    pages.append(("architecture.html", arch_html))

    # ------------------------------------------------------------------
    # 文档中心
    # ------------------------------------------------------------------
    cards = []
    for i, m in enumerate(E.MODULES, 1):
        cards.append(
            f'<div class="card"><h3><span class="num">{i:02d}</span>{E.esc(m["title"])}</h3>'
            f'<p>{E.esc(m["summary"])}</p>'
            f'<div class="links"><a href="modules/{m["slug"]}/design.html">设计方案与 UML 图 →</a>'
            f'<a href="modules/{m["slug"]}/guide.html">使用与交互指南 →</a></div></div>'
        )
    idx = []
    idx.append('<div class="callout ok"><div class="title">这套文档怎么读</div>'
               '<p>每个功能模块有且仅有两份 HTML：<strong>设计文档</strong>面向开发与评审，给出职责边界、核心数据结构、接口契约，并用符合 UML 规范的类图、顺序图、活动图、状态图 / 组件图说明静态结构与动态行为；'
               '<strong>使用文档</strong>面向操作者与验收，基于真实主窗口截图逐步说明如何交互、参数含义、指标解读与常见问题。'
               '跨模块的分层、线程、DLL 契约与回退链见 <a href="architecture.html">整体软件架构设计</a>。</p>'
               '<p>文档随功能升级同步维护，只描述当前实现，不保留历史修改记录。</p></div>')
    idx.append('<div class="cards">'
               '<div class="card"><h3><span class="num">A</span>整体软件架构设计</h3>'
               '<p>分层组件架构、端到端数据流、线程模型、C ABI 契约、推理回退链、部署与验证入口。</p>'
               '<div class="links"><a href="architecture.html">打开架构设计 →</a></div></div>'
               + "".join(cards) + '</div>')
    idx.append(E.h2(1, "模块总览"))
    idx.append(E.table(
        ["#", "功能模块", "设计文档", "使用文档", "核心源码"],
        [[f"{i:02d}", E.esc(m["title"]), f'<a href="modules/{m["slug"]}/design.html">design.html</a>',
          f'<a href="modules/{m["slug"]}/guide.html">guide.html</a>', "、".join(f"<code>{t}</code>" for t in m["tags"])]
         for i, m in enumerate(E.MODULES, 1)],
    ))
    idx.append(E.h2(2, "真实界面截图索引"))
    shots = [
        ("01_main_empty.png", "空场景主界面（文件页签、Ribbon、四区布局）", "app-shell / data-io"),
        ("02_file_imported.png", "导入 cube_rgb.asc 后的数据树、属性面板与视口", "data-io / viewport-render"),
        ("03_viewports_quad.png", "四视口布局", "viewport-render"),
        ("04_depth_pseudo.png", "深度图伪彩显示与二维色标", "data-io / viewport-render"),
        ("05_depth_grayscale.png", "深度图灰度显示", "viewport-render"),
        ("06_denoise_ready.png", "去噪页签：DMR-Denoise 就绪（Split 双视口）", "denoise / app-shell"),
        ("07_denoise_result.png", "去噪结果实体、指标面板与前后对比", "denoise"),
        ("08_register_ready.png", "配准页签：源 / 目标就绪", "register"),
        ("09_register_result.png", "配准结果与变换矩阵叠加", "register"),
        ("10_defect_ready.png", "缺陷页签：PointNet++ 模型就绪", "defect"),
        ("11_defect_result.png", "缺陷检测结果（类别着色与高亮）", "defect"),
        ("12_measure_ready.png", "测量页签：尺寸测量就绪", "measure"),
        ("13_measure_result.png", "尺寸测量结果指标（含 AABB/OBB 口径说明）", "measure"),
        ("14_measure_primitive.png", "基元分割结果", "measure"),
        ("15_nl_assistant.png", "智能助手输入「俯视」指令", "app-shell"),
        ("16_console.png", "Console 展开", "app-shell / algo-sdk"),
    ]
    idx.append(E.table(
        ["截图", "场景", "主要引用页面"],
        [[f'<a href="assets/screenshots/{f}">{f}</a>', cap, used] for f, cap, used in shots],
    ))
    idx.append(E.h2(3, "配套文档与验证入口"))
    idx.append(E.ul([
        "既有 Markdown 文档保留在 <code>docs/</code>：<code>PRD.md</code>、<code>ARCHITECTURE.md</code>、<code>SPEC.md</code>、<code>UIUX.md</code>、<code>api/ALGO_SDK.md</code>、<code>api/BACKEND_STATUS.md</code>、<code>decisions/</code>。",
        "重新生成这套 HTML 与全部 UML 图：<code>python tools/docgen/build_docs.py</code>（依赖本机 Graphviz <code>dot</code>）。",
        "重新采集界面截图：<code>out\\bin\\pcdv.exe --docshots=docs\\assets\\screenshots</code>。",
        "回归验证：<code>pcdv_tests.exe</code>（43 项）、<code>pcdv.exe --selftest</code>、<code>pcdv.exe --uitest</code>。",
    ]))
    index_html = E.shell(
        dict(
            title="鉴云 CloudSentry 文档中心",
            kind="index",
            eyebrow="index",
            lede="9 个功能模块的设计文档与使用文档，以及 1 份整体软件架构设计。",
            tags=["设计文档 · UML", "使用指南 · 真实截图", "整体架构", "随迭代维护"],
            crumbs=E.crumbs("", ("文档中心", None)),
        ),
        "\n".join(idx),
        prefix="",
        css_href="assets/doc.css",
        base="",
    )
    pages.append(("index.html", index_html))
    return pages
