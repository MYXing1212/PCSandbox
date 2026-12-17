# -*- coding: utf-8 -*-
"""模块 09：主窗口与 Ribbon 交互外壳（app-shell）。"""

from . import engine as E

SLUG = "app-shell"
P = "../../"


def build():
    pages = []
    d_class = E.class_diagram(
        f"{SLUG}-class", "主窗口与 Ribbon 交互外壳类图",
        classes=[
            dict(name="MainWindow", stereotype="SARibbonMainWindow", attrs=[
                "m_document : SceneDocument*", "m_treeDock / m_propertiesDock / m_consoleDock",
                "m_rightStack : QStackedWidget（属性 / 指标）", "m_views : ViewportLayoutWidget*",
                "m_viewportControls : ViewportControlsWidget*", "m_ribbon : RibbonSetup*",
                "m_status : StatusBarWidget*", "m_consoleExpanded : bool"],
                methods=[
                    "+ importPath(path)", "- onTabChanged(index) / onEntitySelected(id)",
                    "- onBackendChanged(id) / onRenderSettingsChanged()",
                    "- setupDockLayout() / setupControllers() / setupViewportControls()",
                    "- setupShortcuts() / toggleConsole(expanded)", "- activeController() : AlgorithmPageController*"]),
            dict(name="RibbonSetup", stereotype="QObject", attrs=[
                "ribbonKey → QAction* 映射表", "algorithmCombo / backendCombo / commandEdit",
                "shadingCombo / colorMapCombo / pointSizeSlider"],
                methods=[
                    "+ action(key) : QAction*", "+ keyForAction(action) : QString",
                    "+ refreshAlgorithms()", "- buildFileTab() / buildAlgorithmTab(kind)",
                    "- createRenderControls(container)"],
                ),
            dict(name="AlgorithmPageController", stereotype="QObject · 抽象基类", abstract=True, attrs=[
                "m_document : SceneDocument*", "m_views : ViewportLayoutWidget*", "m_ribbon : RibbonSetup*",
                "m_runner : AlgoJobRunner*", "m_paramForm : AlgorithmParamForm*", "m_metrics : MetricsPanel*"],
                methods=[
                    "+ activate()", "+ abort()", "+ exec()", "+ refreshInputs()",
                    "# onEntitySelected(id)（虚）", "# currentAlgorithmId()（虚）"]),
            dict(name="Denoise / Register / Defect / MeasurePageController", stereotype="具体页控制器", attrs=[
                "各自维护算法页签的控件接线：执行、导出、高亮、计数、回流、指定目标/源、报告"],
                methods=["重写 onEntitySelected / currentAlgorithmId / 结果后处理"]),
            dict(name="AlgoJobRunner", stereotype="QObject · std::thread", attrs=[
                "m_document : SceneDocument*", "m_token : CancellationToken", "m_result : AlgorithmResult",
                "m_worker : std::thread", "m_running : std::atomic<bool>"],
                methods=[
                    "+ start(algoId, inputId, secondaryId, params, backend, depthId) : bool",
                    "+ cancel()", "+ isRunning() / lastResult()",
                    "s progress(percent, stage)", "s finished(ok, message)"]),
            dict(name="AlgorithmParamForm", stereotype="QWidget · schema 驱动", attrs=[
                "字段全部来自 pcdv_param_schema（double / int / bool / enum / string）"],
                methods=["+ rebuild(schemaJson) / clear()", "+ values() : QJsonObject"]),
            dict(name="MetricsPanel", stereotype="QWidget · 三层面板", attrs=[
                "L1 结论 / L2 指标 / L3 证据摘要", "五态：Loading / Empty / Error / Populated / Edge（截断）",
                "基线回退徽标：metricBadgeWarn / metricWarnNote（fallback=true）"],
                methods=["+ showLoading() / showEmpty() / showError(reason)", "+ showResult(metricsJson, algoId, backendText, hasGt)"]),
            dict(name="SceneDocument", stereotype="QObject", attrs=["m_entities / m_selectedId"],
                methods=["+ addPointCloud / addDepthImage / addResult", "+ setSelected(id)", "s entityAdded / entityRemoved / selectionChanged"]),
            dict(name="StatusBarWidget", stereotype="QStatusBar", attrs=[
                "就绪灯 / 日志点 / 模式提示 / 进度条 / 坐标 / 统计 / 后端·设备 / 显存 / FPS"],
                methods=["+ setRunning / setProgress / setBackend / setGpu / setFps", "+ setModeText(text) / setCursorWorld(x,y,z) / setSceneStats(...)"]),
            dict(name="ThemeManager / ThemeTokens", stereotype="Qt-free tokens + QSS", attrs=[
                "读取 app/design_tokens.json（深色主题）", "semantic color / spacing / radius / motion 令牌"],
                methods=["+ applyToApplication() / stylesheet()", "+ iconPath(name) / fontDecl(...)"]),
            dict(name="CommandIntent", stereotype="namespace · Qt-free", attrs=["matchCommandIntent(text) : std::string", "commandIntentHint() : const char*"],
                methods=["规则 + 关键词本地意图识别 → ribbonKey（离线、零依赖）"]),
        ],
        relations=[
            dict(a="MainWindow", b="RibbonSetup", kind="composition", label="装配 Ribbon", m1="1", m2="1"),
            dict(a="MainWindow", b="SceneDocument", kind="composition", label="持有文档", m1="1", m2="1"),
            dict(a="MainWindow", b="AlgorithmPageController", kind="composition", label="四页控制器", m1="1", m2="4"),
            dict(a="Denoise / Register / Defect / MeasurePageController", b="AlgorithmPageController", kind="generalization"),
            dict(a="AlgorithmPageController", b="AlgoJobRunner", kind="composition", label="后台任务", m1="1", m2="1"),
            dict(a="AlgorithmPageController", b="AlgorithmParamForm", kind="aggregation"),
            dict(a="AlgorithmPageController", b="MetricsPanel", kind="dependency", label="结果三层面板"),
            dict(a="MainWindow", b="StatusBarWidget", kind="composition"),
            dict(a="MainWindow", b="ThemeManager / ThemeTokens", kind="dependency", label="启动应用主题"),
            dict(a="MainWindow", b="CommandIntent", kind="dependency", label="智能助手输入框"),
            dict(a="AlgorithmPageController", b="SceneDocument", kind="association", label="读写实体"),
            dict(a="AlgoJobRunner", b="SceneDocument", kind="dependency", label="结果入库"),
        ],
        notes=[dict(name="n1", text="层级原则：View（Ribbon / Dock / 视口）只发信号；\nController 编排参数与任务；\nAlgoJobRunner 在工作线程同步调 DLL，\n结果经 queued 回调回到 GUI 线程；\nConsole / 状态栏只消费日志与状态源。", attach="MainWindow")],
        rankdir="TB",
    )
    d_seq = E.sequence_diagram(
        f"{SLUG}-seq", "页签切换、实体选择与算法执行联动时序",
        participants=[
            dict(id="user", label="用户", kind="actor"),
            dict(id="mw", label="MainWindow", kind="boundary"),
            dict(id="rb", label="RibbonSetup", kind="object"),
            dict(id="ctrl", label="AlgorithmPageController", kind="object"),
            dict(id="run", label="AlgoJobRunner", kind="component"),
            dict(id="dll", label="算法 DLL / 推理层", kind="component"),
            dict(id="doc", label="SceneDocument", kind="object"),
            dict(id="mp", label="MetricsPanel / 状态栏", kind="boundary"),
        ],
        steps=[
            ("msg", "user", "mw", "点击算法页签（或按 2–5）", "async"),
            ("msg", "mw", "rb", "ribbonBar()->setCurrentIndex(idx)", "sync"),
            ("msg", "rb", "mw", "tabChanged(index)", "async"),
            ("msg", "mw", "mw", "onTabChanged：右侧栈切到「指标」页，激活对应控制器", "self"),
            ("msg", "mw", "ctrl", "activate()：刷新输入实体下拉、重建参数表单、同步算法列表", "sync"),
            ("msg", "user", "doc", "在左侧结构树选中输入实体（或创建结果自动选中）", "async"),
            ("msg", "doc", "mw", "selectionChanged(id) → onEntitySelected(id)", "async"),
            ("msg", "mw", "ctrl", "onEntitySelected(id)：更新目标/源、输入实体提示与可用动作", "sync"),
            ("msg", "user", "mw", "在 Ribbon 点击「开始执行」（或按 Esc 中止）", "async"),
            ("msg", "mw", "ctrl", "exec()：collectValues → 校验输入/辅助实体/后端", "sync"),
            ("msg", "ctrl", "run", "start(algoId, inputId, secondaryId, params, backend, depthId)", "sync"),
            ("msg", "run", "mp", "progress(percent, stage) → 进度条 / MetricsPanel.showLoading()", "async"),
            ("msg", "run", "dll", "工作线程：ProviderRegistry → AlgoProvider::execute → pcdv_algo_execute", "sync"),
            ("frag_start", "opt", "[用户按 Esc 或点击「中止」]"),
            ("msg", "mw", "ctrl", "abort() → runner.cancel() 置 CancellationToken", "sync"),
            ("msg", "dll", "run", "分块边界检出 cancelled → 返回 ABORTED(5)", "reply"),
            ("frag_end",),
            ("msg", "dll", "run", "PcdvStatus + Output → AlgorithmResult（queued 回投 GUI 线程）", "reply"),
            ("msg", "run", "doc", "onFinished：addResult(parentId, algoId, cloud, metricsJson) 入库结果实体", "sync"),
            ("msg", "run", "mp", "finished(ok, msg)：MetricsPanel.showResult(...) / 状态栏提示", "async"),
            ("msg", "doc", "mw", "entityAdded → 刷新结构树、场景统计、视口 fit/高亮", "async"),
        ],
    )
    d_act = E.activity_diagram(
        f"{SLUG}-activity", "自然语言 / 短指令处理流程",
        nodes=[
            dict(id="s", label="", kind="start"),
            dict(id="in", label="文件页签「智能助手」输入框回车\ntext = commandEdit->text()"),
            dict(id="m", label="matchCommandIntent(text)\n（小写化 + 关键词规则匹配）"),
            dict(id="empty", label="key 为空？", kind="decision"),
            dict(id="hint", label="状态栏旧显示 commandIntentHint() 示例提示"),
            dict(id="abort", label="key == \"abort.active\"？", kind="decision"),
            dict(id="doAbort", label="activeController()->abort()\n中止当前算法页任务"),
            dict(id="tab", label="key 以 \"tab.\" 开头？", kind="decision"),
            dict(id="tabMap", label="按顺序映射：\ntab.file / denoise / register / defect / measure"),
            dict(id="sw", label="ribbonBar()->setCurrentIndex(idx)\n切换页签"),
            dict(id="act", label="RibbonSetup::action(key) 存在？", kind="decision"),
            dict(id="trig", label="action->trigger()\n等价点击对应 Ribbon 按钮"),
            dict(id="clear", label="edit->clear()"),
            dict(id="e", label="", kind="end"),
            dict(id="n", label="意图键与 Ribbon action 的 ribbonKey 对齐：\n如 view.top / layout.quad / exec.denoise /\nfile.exportCloud / defect.reflow / measure.report。\n无法识别时仅提示，不执行任何动作。", kind="note"),
        ],
        edges=[
            ("s", "in"), ("in", "m"), ("m", "empty"),
            ("empty", "hint", "是"), ("empty", "abort", "否"),
            ("abort", "doAbort", "是"), ("abort", "tab", "否"),
            ("tab", "tabMap", "是"), ("tabMap", "sw"), ("tabMap", "hint", "未知页签"),
            ("tab", "act", "否"), ("act", "trig", "是"), ("act", "hint", "否"),
            ("doAbort", "clear"), ("sw", "clear"), ("trig", "clear"),
            ("clear", "e"), ("hint", "e"), ("m", "n", "", "dashed"),
        ],
    )
    d_state = E.state_diagram(
        f"{SLUG}-state", "页签工作台状态图",
        states=[
            dict(id="s0", label="", kind="start"),
            dict(id="file", label="文件页签\n右侧=属性面板"),
            dict(id="algo", label="算法页签（去噪 / 配准 / 缺陷 / 测量）\n右侧=指标面板"),
            dict(id="loaded", label="已导入实体\n（结构树 / 视口有数据）"),
            dict(id="running", label="执行中\n（进度条可见，可 Esc 中止）"),
            dict(id="result", label="有结果实体\n（MetricsPanel Populated）"),
            dict(id="aborted", label="已取消\n（状态栏提示，无新实体）"),
            dict(id="empty", label="空场景"),
        ],
        transitions=[
            ("s0", "empty", "启动：扫描插件与模型，应用主题"),
            ("empty", "loaded", "导入点云 / 深度图（拖放或 Ctrl+O）"),
            ("loaded", "file", "页签 1 / 智能助手 tab.file"),
            ("file", "algo", "页签 2–5 或 short指令 tab.denoise …"),
            ("algo", "running", "开始执行（参数合法且未在运行）"),
            ("running", "result", "finished(ok=true) → 结果实体入库"),
            ("running", "aborted", "Esc / 中止 → ABORTED"),
            ("running", "algo", "finished(ok=false) → MetricsPanel Error"),
            ("result", "running", "再次执行"),
            ("aborted", "algo", "继续操作"),
            ("algo", "file", "切回文件页签"),
        ],
    )

    b = []
    b.append(E.p("应用外壳是用户看到的「工作台」：<code>MainWindow</code> 继承 <code>SARibbonMainWindow</code>，负责把 Ribbon 功能区、左侧结构树、中央四视口、右侧属性 / 指标栈与底部 Console / 状态栏装配在一起，并通过五个页签控制器协调「数据 → 算法 → 结果」的业务闭环。外壳本身不做算法也不直接读文件，只做布局、接线、任务调度与状态呈现。"))
    b.append(E.h2(1, "设计目标与布局"))
    b.append(E.ul([
        "<strong>视口优先</strong>：中央 <code>ViewportLayoutWidget</code> 占据主面积；Console 默认收起（<code>Ctrl+`</code> 展开），右侧面板按页签在「属性」与「指标」之间切换。",
        "<strong>Ribbon 五页签</strong>：文件、点云去噪、点云配准、缺陷检测、尺寸测量；所有动作带稳定 <code>ribbonKey</code>（如 <code>view.top</code>、<code>exec.denoise</code>、<code>defect.reflow</code>），供快捷键、自然语言指令与无头 UI 验收复用。",
        "<strong>控制器分层</strong>：<code>AlgorithmPageController</code> 提供 <code>activate / abort / exec / onEntitySelected</code> 公共骨架，四个页控制器只重写算法相关的输入解析与结果后处理。",
        "<strong>后台执行不阻塞</strong>：<code>AlgoJobRunner</code> 用 <code>std::thread</code> 同步调 DLL，经 <code>CancellationToken</code> 响应 Esc 中止，进度与完成经 queued 信号回到 GUI 线程。",
        "<strong>Schema 驱动表单</strong>：<code>AlgorithmParamForm</code> 根据 DLL 的 <code>pcdv_param_schema</code> 动态生成控件，算法参数升级无需改 UI 代码。",
        "<strong>离线自然语言指令</strong>：<code>CommandIntent</code>（Qt-free）用关键词规则把「单视口 / 俯视 / 缺陷计数 / 导出指标」等短句映射为 ribbonKey；无法识别时只在状态栏给出示例提示。",
        "<strong>单一主题源</strong>：<code>ThemeTokens</code> 读取 <code>app/design_tokens.json</code>，<code>ThemeManager</code> 生成 QSS 与图标路径，深色主题与语义色（状态灯、就绪/警告/错误）集中管理。",
    ]))
    b.append(E.h2(2, "组件与文件"))
    b.append(E.table(
        ["文件", "职责"],
        [
            ["<code>app/MainWindow.*</code>", "窗口装配：停靠布局、控制器、视口控件、快捷键、窗口按钮、拖放导入、页签切换与实体选中联动、Console 展开"],
            ["<code>app/RibbonSetup.*</code>", "五页签构建（<code>buildFileTab / buildAlgorithmTab</code>）、动作键映射 <code>action(key) / keyForAction()</code>、<code>refreshAlgorithms()</code>、命令输入框与渲染控件"],
            ["<code>app/AlgorithmPageController.*</code> 及四个子类", "页签级编排：输入实体下拉、参数表单、执行校验、结果入库与页签特有后处理（配准指定目标/源、缺陷高亮/计数/回流、测量报告等）"],
            ["<code>app/AlgoJobRunner.*</code>", "任务执行器：<code>start / cancel / isRunning / lastResult</code>，信号 <code>progress / finished</code>；相同时间只允许一个任务"],
            ["<code>app/AlgorithmParamForm.*</code>", "按 schema 渲染参数控件并收集 <code>QJsonObject</code>"],
            ["<code>app/DBTreeWidget.* / DBTreeModel.*</code>", "左侧结构树：分组显示实体、显隐、选中、右键菜单、拖放"],
            ["<code>app/PropertiesPanel.* / MetricsPanel.*</code>", "右侧栈：属性面板（文件页签）与指标面板（算法页签，三层面板 + 五态）"],
            ["<code>app/ConsoleWidget.* / StatusBarWidget.*</code>", "底部 Console（INFO/WARN/ERROR）与常驻状态栏（灯、进度、坐标、统计、后端、显存、FPS）"],
            ["<code>app/ViewportControlsWidget.*</code>", "视口角上的单/双/四视口、相机预设与伪彩开关，由 MainWindow 重新挂载到视口容器"],
            ["<code>app/BackendSelector.* / BackendStatusSource.* / GpuStatusMonitor.*</code>", "Ribbon 后端下拉、就绪灯数据源与 GPU 1Hz 轮询"],
            ["<code>app/ThemeManager.* / ThemeTokens.* / Icons.* / design_tokens.json</code>", "主题令牌、QSS、图标与字体声明"],
            ["<code>common/CommandIntent.*</code>", "自然语言 / 短指令 → 动作键（Qt-free，便于单测）"],
            ["<code>app/UiSelfCheck.* / DocShots.*</code>", "<code>--uitest</code> 进程内命中验收与 <code>--docshots=</code> 文档截图采集"],
        ],
    ))
    b.append(E.h2(3, "静态结构：类图"))
    b.append(E.fig_diagram(P, d_class, "1", "主窗口与 Ribbon 交互外壳类图（UML Class Diagram）", E.UML_LEGEND_CLASS))
    b.append(E.h2(4, "动态行为：页签切换、实体选择与执行联动"))
    b.append(E.fig_diagram(P, d_seq, "2", "页签切换、实体选择与算法执行联动时序（UML Sequence Diagram）"))
    b.append(E.h2(5, "处理流程：自然语言 / 短指令"))
    b.append(E.fig_diagram(P, d_act, "3", "自然语言 / 短指令处理活动流程（UML Activity Diagram）"))
    b.append(E.h2(6, "状态机：页签工作台"))
    b.append(E.fig_diagram(P, d_state, "4", "页签工作台状态图（UML State Machine Diagram）"))
    b.append(E.h2(7, "快捷键与动作键"))
    b.append(E.table(
        ["按键", "动作", "说明"],
        [
            ["<code>1</code> – <code>5</code>", "切换 Ribbon 页签", "文件 / 去噪 / 配准 / 缺陷 / 测量"],
            ["<code>F</code>", "适应全部（fitAll）", "所有视口相机重新贴合场景包围盒"],
            ["<code>G</code>", "切换网格显示", "触发 <code>view.grid</code> 动作（可勾选动作自行翻转）"],
            ["<code>Esc</code>", "中止当前算法页任务", "调用 <code>activeController()->abort()</code> → <code>CancellationToken</code>"],
            ["<code>Ctrl+`</code>", "展开 / 收起 Console", "默认收起，日志点提示新 WARN / ERROR"],
        ],
    ))
    b.append(E.p("自然语言指令与 Ribbon 动作共用同一套键：<code>view.top / bottom / front / back / left / right / iso / fit / grid / axes</code>、<code>layout.single / split / quad / link</code>、<code>file.importCloud / importDepth / exportCloud / exportResult / recent</code>、<code>depth.pseudoColor</code>、<code>defect.highlight / classes / count / reflow</code>、<code>transform.export</code>、<code>overlay.register</code>、<code>measure.report</code>、<code>data.noise.denoise</code>、<code>exec.&lt;kind&gt;</code>、<code>tab.file|denoise|register|defect|measure</code>、<code>abort.active</code>。"))
    b.append(E.h2(8, "指标面板五态与结果呈现"))
    b.append(E.ul([
        "<strong>Loading</strong>：任务开始即显示加载态与进度；<strong>Empty</strong>：未执行时的占位说明；<strong>Error</strong>：执行失败 / 校验失败原因；<strong>Populated</strong>：L1 结论（达标 / 越界着色只染数值；若为模型/后端不可用的确定性基线兜底，追加「基线回退」警示徽标与原因说明 <code>metricBadgeWarn</code> / <code>metricWarnNote</code>）+ L2 指标列表（mono 字体）+ L3 证据摘要（实际 <code>algoId · backend · device</code> 与「无 GT，仅自评估」提示）；<strong>Edge</strong>：超长文本截断。",
        "<strong>结果入库</strong>：<code>AlgoJobRunner::onFinished</code> 把 <code>AlgorithmResult</code> 转为 <code>SceneDocument::addResult(parentId, algoId, cloud, metricsJson)</code>，结构树新增结果实体并自动选中，视口对结果应用渲染设置（如缺陷类别色、去噪结果对照）。",
        "<strong>UI 自检</strong>：<code>pcdv.exe --uitest</code> 在进程内对 Ribbon 动作、页签、导入与算法执行做命中验收，输出 <code>RESULT n PASS m FAIL</code>；<code>--docshots=目录</code> 驱动同一窗口采集本套文档的 16 张界面截图。",
    ]))
    b.append(E.callout("设计权衡", E.ul([
        "以 <code>ribbonKey</code> 字符串作为动作唯一标识：Ribbon 点击、快捷键、自然语言指令、无头验收四条路径统一，代价是新增动作必须同时登记键与动作。",
        "算法页签共享 <code>AlgorithmPageController</code> 基类而非各写一套：减少重复接线，页签差异集中到少数虚函数。",
        "自然语言采用本地规则：离线可用、无模型依赖、可单测；接口 <code>matchCommandIntent(text)</code> 稳定，后续可替换为学习型分类器而 <code>MainWindow</code> 不变。",
        "主题令牌外置为 JSON：视觉规范与代码解耦，设计调整不需要重编 QSS 逻辑。",
    ]), "info"))
    pages.append((f"modules/{SLUG}/design.html", E.module_page(
        SLUG, "design",
        "MainWindow 五页签工作台与 Ribbon、控制器、后台任务、自然语言指令、主题和自检入口的整体外壳设计。",
        ["MainWindow", "RibbonSetup", "AlgoJobRunner", "MetricsPanel", "CommandIntent", "ThemeTokens"],
        "\n".join(b))))

    # ------------------------------------------------------------------
    # 使用指南
    # ------------------------------------------------------------------
    g = []
    g.append(E.p("本指南面向日常使用 <code>pcdv.exe</code> 的工程师：主界面由哪几块组成、五个 Ribbon 页签如何切换、如何用自然语言短指令或快捷键操作、Console 与状态栏怎么看，以及常见界面问题的处理。"))
    g.append(E.h2(1, "主界面组成"))
    g.append(E.fig_shot(P, "01_main_empty.png", "1", "启动后的主界面：Ribbon 五页签、左侧结构树、中央视口、右侧属性面板与底部状态栏（Console 默认收起）"))
    g.append(E.table(
        ["区域", "位置", "作用"],
        [
            ["Ribbon 功能区", "顶部", "五个页签：文件、点云去噪、点云配准、缺陷检测、尺寸测量；每页含算法选择、参数、推理后端、执行/中止与页签专有动作"],
            ["结构树", "左侧停靠", "按「原始点云 / 深度图 / 结果实体」分组显示场景实体；眼睛图标控制显隐，右键可删除/重命名，选中实体联动右侧面板与 Ribbon 输入"],
            ["三维视口", "中央", "OpenGL 4.3 点云渲染；右上角悬浮控件提供 单/双/四视口、相机预设、深度伪彩等快捷按钮"],
            ["右侧面板", "右侧", "文件页签显示「属性面板」；算法页签显示「指标面板」（结论 / 指标 / 证据摘要）"],
            ["Console", "底部（默认收起）", "启动扫描、模型、执行状态码、回退提示等日志；<code>Ctrl+`</code> 展开/收起"],
            ["状态栏", "最底部", "就绪灯、模式提示、进度条、光标世界坐标、场景统计、当前推理后端·设备、显存、FPS"],
        ],
    ))
    g.append(E.h2(2, "五个 Ribbon 页签"))
    g.append(E.ul([
        "<strong>文件（快捷键 1）</strong>：导入点云 / 导入深度图 / 导出点云 / 导出指标 CSV / 最近文件，以及「智能助手」自然语言输入框。导入后右侧切回属性面板。",
        "<strong>点云去噪（2）</strong>：算法下拉（DMR、Score、上采样、SOR、ROR）、schema 参数、推理后端、开始执行 / 中止。",
        "<strong>点云配准（3）</strong>：算法下拉（GeoTransformer-ICP、ICP、质量评估）、参数、「指定目标 / 指定源」、执行、导出变换 JSON、叠加显示。",
        "<strong>缺陷检测（4）</strong>：算法下拉（7 种）、参数、执行、缺陷高亮、类别列表、缺陷计数、回流训练样本。",
        "<strong>尺寸测量（5）</strong>：算法下拉（尺寸测量 / 基元分割）、参数、执行、测量报告导出。",
    ]))
    g.append(E.fig_shot(P, "02_file_imported.png", "2", "导入点云后的主界面：结构树出现实体、视口渲染点云、右侧属性面板显示选中实体属性"))
    g.append(E.h2(3, "自然语言短指令"))
    g.append(E.p("在「文件」页签的智能助手输入框输入短句后回车。指令离线本地识别，不联网、不调用大模型；可识别时等价于点击对应 Ribbon 动作或切换页签，无法识别时只在状态栏显示示例提示。"))
    g.append(E.fig_shot(P, "15_nl_assistant.png", "3", "文件页签「智能助手」输入框；输入「双视口」「俯视」「缺陷计数」「导出指标」等短句后回车即可触发对应动作"))
    g.append(E.table(
        ["意图", "示例短句（任选其一）", "等价动作"],
        [
            ["切换到视口 / 视角", "俯视、仰视、前视、后视、左视、右视、等轴测", "<code>view.top / bottom / front / back / left / right / iso</code>"],
            ["布局与相机", "单视口、双视口 / 分屏、四视口、相机链接 / 链接相机、贴合 / 适应", "<code>layout.single / split / quad / link</code>、<code>view.fit</code>"],
            ["显示开关", "网格、坐标轴、表面着色相关动作键", "<code>view.grid</code>、<code>view.axes</code> 等"],
            ["文件", "导入点云、导入深度 / 深度图、导出点云、导出指标 / 导出CSV、最近文件", "<code>file.importCloud / importDepth / exportCloud / exportResult / recent</code>"],
            ["深度与渲染", "伪彩", "<code>depth.pseudoColor</code>"],
            ["配准", "导出变换 / 变换矩阵、叠加", "<code>transform.export</code>、<code>overlay.register</code>"],
            ["缺陷", "缺陷高亮 / 高亮、缺陷类别 / 图例、缺陷计数、回流 / 主动学习", "<code>defect.highlight / classes / count / reflow</code>"],
            ["测量", "测量报告", "<code>measure.report</code>"],
            ["合成数据", "合成噪声 / 加噪", "<code>data.noise.denoise</code>"],
            ["页签切换", "文件 / 去噪 / 配准 / 缺陷 / 测量", "<code>tab.file|denoise|register|defect|measure</code>"],
            ["中止", "中止、停止、取消", "<code>abort.active</code>（中止当前算法页任务）"],
        ],
    ))
    g.append(E.h2(4, "快捷键"))
    g.append(E.table(
        ["按键", "作用"],
        [
            ["<code>1</code> / <code>2</code> / <code>3</code> / <code>4</code> / <code>5</code>", "切换到 文件 / 点云去噪 / 点云配准 / 缺陷检测 / 尺寸测量 页签"],
            ["<code>F</code>", "所有视口适应全部（fitAll）"],
            ["<code>G</code>", "切换网格显示"],
            ["<code>Esc</code>", "中止当前算法页正在执行的任务"],
            ["<code>Ctrl+`</code>", "展开 / 收起底部 Console"],
        ],
    ))
    g.append(E.h2(5, "Console 与状态栏"))
    g.append(E.fig_shot(P, "16_console.png", "4", "展开 Console：查看插件扫描、模型扫描条数、执行状态码与回退日志"))
    g.append(E.ul([
        "<strong>Console</strong>：每条日志带级别与来源标签；WARN / ERROR 会点亮状态栏日志点，即使 Console 收起也能察觉。",
        "<strong>状态栏</strong>：左侧就绪灯与任务进度；中间显示模式提示（例如自然语言无法识别时的示例提示）；右侧依次为光标世界坐标、场景统计（顶点 / 三角面 / 实体数）、当前推理后端与设备、显存占用、FPS。",
        "<strong>状态栏停靠顺序</strong>：部分字段在窗口较窄时会自动隐藏，拉宽窗口或最大化即可全部显示。",
    ]))
    g.append(E.h2(6, "常见问题"))
    g.append(E.callout("界面问题排查", E.ul([
        "<strong>拖入文件或「--open=」没反应？</strong> 检查文件格式是否受支持（PCD / PLY / XYZ / CSV 点云；PNG / TIFF / RAW 深度图），Console 会给出解析失败原因。",
        "<strong>点了执行但按钮/指标没变化？</strong> 先确认左侧已选中输入实体，且未处于执行中（同一时间只允许一个任务，运行中再点会被拒绝并提示）。",
        "<strong>自然语言没反应？</strong> 看状态栏是否出现「示例：…」提示——这表示未匹配到任何意图键；换用上表示例短句，或直接点击 Ribbon 按钮。",
        "<strong>Esc 没中止？</strong> Esc 只作用于当前算法页签的执行中任务；若当前在文件页签不会触发中止。",
        "<strong>界面部分文字发虚或配色不符预期？</strong> 主题由 <code>app/design_tokens.json</code> 生成，确认 <code>out/bin</code> 旁资源与构建一致；重新执行完整构建（<code>scripts/build.sh --clean</code>）可排除资源版本不一致。",
    ]), "warn"))
    pages.append((f"modules/{SLUG}/guide.html", E.module_page(
        SLUG, "guide",
        "主界面各区域、五个 Ribbon 页签、自然语言短指令与快捷键、Console/状态栏的日常使用指南，含真实界面截图。",
        ["主界面", "Ribbon", "智能助手", "快捷键", "Console", "状态栏"],
        "\n".join(g))))
    return pages
