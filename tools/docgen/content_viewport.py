# -*- coding: utf-8 -*-
"""模块 02：三维视口与渲染引擎（viewport-render）。"""

from . import engine as E

SLUG = "viewport-render"
P = "../../"


def build():
    pages = []
    d_class = E.class_diagram(
        f"{SLUG}-class", "三维视口与渲染引擎类图",
        classes=[
            dict(name="ViewportLayoutWidget", stereotype="QWidget", attrs=[
                "m_views : QList<GlViewportWidget*>", "m_depthView : DepthImageView*",
                "m_mode : ViewportLayout {Single, Split, Quad}", "m_root / m_left / m_right : QSplitter*"],
                methods=[
                    "+ setLayoutMode(mode)", "+ setObject(RenderObject*)", "+ fitAll() / applyPreset(ViewPreset)",
                    "+ setDepthImage(image, title) / setDepthPseudoColor(on)",
                    "+ setCameraLinked(on) / setBackground(bg)", "+ setShowGrid / setShowAxes / setHudVisible",
                    "+ setBusy(bool)", "s fpsChanged(double) / pointPicked() / cursorWorldChanged()"]),
            dict(name="GlViewportWidget", stereotype="QOpenGLWidget", attrs=[
                "m_engine : RenderEngine", "m_camera : Camera", "m_object : RenderObject*",
                "m_controller : CameraController"],
                methods=[
                    "+ initializeGL() / paintGL() / resizeGL()", "+ setObject(RenderObject*)",
                    "- mousePressEvent / mouseMoveEvent / wheelEvent / keyPressEvent",
                    "s viewCommandRequested()"]),
            dict(name="RenderEngine", stereotype="class", attrs=[
                "m_palette : RendererPalette", "m_pool : PointBufferPool", "m_stats : RenderStats",
                "m_pulseTime : double (缺陷脉冲)"],
                methods=[
                    "+ initialize() / shutdown()", "+ setPalette(palette)", "+ setPointBudget(n)（夹到 8M）",
                    "+ refreshAttributes(RenderObject*)", "+ setShowNormals(on)", "+ setPulseTime(t)",
                    "+ render(RenderObject*, Camera&, frame)", "+ drawPickRing() / drawBox()"]),
            dict(name="RenderObject", attrs=[
                "cloud : shared_ptr<const PointCloud>", "lod : unique_ptr<OctreeLod>",
                "shading : ShadingMode", "colorMap : ColorMap", "pointSize : float",
                "defectHighlight : bool", "visible : bool", "normalSegments（懒构建）"],
                methods=["+ setShading() / setColorMap() / setPointSize()", "+ buildNormalsIfNeeded()"]),
            dict(name="OctreeLod", attrs=[
                "kLeafCapacity = 4096", "kMaxDepth = 12", "kRepCapacity = 1024",
                "nodes : LodNode[]", "drawRanges : DrawRange[]"],
                methods=["+ selectVisible(camera, budget) : DrawRange[]", "+ pick(ray) : index", "+ buildAsync()"]),
            dict(name="PointBufferPool", attrs=[
                "kCapacity = 8,000,000", "slots : LRU 槽（VBO + SSBO）"],
                methods=["+ ensureResident(ranges)", "+ uploadDirty()", "+ bindAndDraw(ranges)  // glMultiDrawArrays"]),
            dict(name="Camera", attrs=[
                "yaw / pitch / distance", "target : vec3", "ortho : bool", "fov / aspect"],
                methods=["+ orbit(dx, dy) / pan(dx, dy) / zoom(delta)", "+ fit(bounds)", "+ applyPreset(ViewPreset)",
                          "+ rayFromNdc(x, y)"]),
            dict(name="CameraController", attrs=["m_camera : Camera*", "m_lastPos"],
                methods=["+ onMousePress / onMouseMove / onWheel", "+ onKey(key)"]),
            dict(name="ColorMapLut", stereotype="namespace", attrs=["viridis / turbo / coolwarm / 灰度 / 定性 8 色"],
                methods=["+ sample(map, t) : QColor", "+ lut(map) : RGBA 表"]),
            dict(name="DepthImageView", stereotype="QWidget", attrs=[
                "m_image : shared_ptr<DepthImage>", "m_pseudoColor : bool", "m_title : QString"],
                methods=["+ setImage(image, title)", "+ setPseudoColor(on)", "+ paintEvent() // QPainter 伪彩/灰度 + 色标"]),
            dict(name="HudOverlay / GridAxisRenderer / ColorRulerWidget / SelectionRenderer", stereotype="composition", attrs=[
                "HudOverlay：风格、方向标、比例尺", "GridAxisRenderer：网格 + 坐标轴",
                "ColorRulerWidget：标量场色标条", "SelectionRenderer：框选矩形与拾取环"],
                methods=[]),
            dict(name="ViewportControlsWidget", stereotype="QWidget（app）", attrs=["复用 RibbonSetup 控件并 reparent 到视口悬浮层"],
                methods=["+ setViewportLayout(ViewportLayoutWidget*)"]),
        ],
        relations=[
            dict(a="ViewportLayoutWidget", b="GlViewportWidget", kind="composition", m1="1", m2="1..4"),
            dict(a="ViewportLayoutWidget", b="DepthImageView", kind="composition", m1="1", m2="0..1"),
            dict(a="GlViewportWidget", b="RenderEngine", kind="composition", m1="1", m2="1"),
            dict(a="GlViewportWidget", b="Camera", kind="composition", m1="1", m2="1"),
            dict(a="GlViewportWidget", b="CameraController", kind="composition", m1="1", m2="1"),
            dict(a="GlViewportWidget", b="RenderObject", kind="association", label="绘制", m1="1", m2="0..1"),
            dict(a="CameraController", b="Camera", kind="dependency", label="修改相机"),
            dict(a="RenderObject", b="OctreeLod", kind="composition", m1="1", m2="1"),
            dict(a="OctreeLod", b="PointBufferPool", kind="dependency", label="按 range 驻留 / 上传"),
            dict(a="RenderEngine", b="PointBufferPool", kind="aggregation", m1="1", m2="1"),
            dict(a="RenderEngine", b="ColorMapLut", kind="dependency"),
            dict(a="RenderObject", b="PointCloud", kind="aggregation", label="只读引用", m1="1", m2="1"),
            dict(a="ViewportControlsWidget", b="ViewportLayoutWidget", kind="dependency", label="悬浮层宿主流"),
        ],
        notes=[dict(name="n1", text="四个 GlViewportWidget 常驻，\n共用顶层窗口自动共享的 GL 上下文与 VBO 资源；\nSplit / Quad 只是切换 splitter 中可见的视口。", attach="ViewportLayoutWidget")],
    )
    d_seq = E.sequence_diagram(
        f"{SLUG}-seq", "相机交互与一帧绘制时序",
        participants=[
            dict(id="user", label="用户", kind="actor"),
            dict(id="view", label="GlViewportWidget", kind="boundary"),
            dict(id="ctrl", label="CameraController", kind="object"),
            dict(id="cam", label="Camera", kind="object"),
            dict(id="layout", label="ViewportLayoutWidget", kind="object"),
            dict(id="eng", label="RenderEngine", kind="object"),
            dict(id="obj", label="RenderObject", kind="object"),
            dict(id="pool", label="PointBufferPool", kind="object"),
        ],
        steps=[
            ("msg", "user", "view", "左键拖动 / 中键平移 / 滚轮缩放", "async"),
            ("msg", "view", "ctrl", "mouseMoveEvent / wheelEvent", "sync"),
            ("msg", "ctrl", "cam", "orbit(dx,dy) / pan / zoom", "sync"),
            ("msg", "cam", "layout", "cameraChanged（链接相机时同步到其他视口）", "async"),
            ("msg", "layout", "view", "update() 请求重绘", "async"),
            ("msg", "view", "eng", "paintGL → render(object, camera, viewport)", "sync"),
            ("msg", "eng", "obj", "取 shading / colorMap / visible / defectHighlight", "sync"),
            ("msg", "eng", "obj", "lod->selectVisible(camera, pointBudget)", "sync"),
            ("msg", "obj", "pool", "ensureResident(drawRanges)（LRU 淘汰 + SSBO 上传）", "sync"),
            ("msg", "pool", "eng", "驻留槽位就绪", "reply"),
            ("msg", "eng", "eng", "glMultiDrawArrays 绘制点云 + 网格 / 坐标轴 / HUD / 色标 / 脉冲高亮", "self"),
            ("msg", "view", "user", "画面刷新，fpsChanged 更新状态栏", "reply"),
            ("frag_start", "opt", "[Alt+左键框选 / Ctrl+左键点选]"),
            ("msg", "user", "view", "框选 / 点选鼠标事件", "async"),
            ("msg", "view", "obj", "lod->pick(ray) 或点集范围筛选", "sync"),
            ("msg", "view", "layout", "发出 pointPicked(index, world) / 统计包围盒", "async"),
            ("frag_end",),
        ],
    )
    d_act = E.activity_diagram(
        f"{SLUG}-activity", "点云上传与 LOD 绘制流程",
        nodes=[
            dict(id="s", label="", kind="start"),
            dict(id="setobj", label="setObject(RenderObject*)<br/>绑定点云引用与着色设置"),
            dict(id="visible", label="对象可见？", kind="decision"),
            dict(id="build", label="懒构建八叉树 LOD<br/>叶子容量 4096，最大深度 12"),
            dict(id="sel", label="selectVisible(camera, budget)<br/>按屏幕误差 / 视距选取可见节点"),
            dict(id="res", label="缓冲区池已驻留？", kind="decision"),
            dict(id="upload", label="LRU 淘汰最久未用槽位<br/>上传代表点 VBO + 索引 SSBO"),
            dict(id="draw", label="glMultiDrawArrays 绘制点云<br/>叠加网格、坐标轴、HUD、色标"),
            dict(id="over", label="缺陷结果：按 labels 着色<br/>并按 800ms 周期刷新脉冲高亮"),
            dict(id="skip", label="跳过对象绘制"),
            dict(id="e", label="", kind="end"),
            dict(id="n1", label="点预算由 Ribbon 的 LOD 滑块设置，\n范围 1–8M，超限被夹到 8M。", kind="note"),
        ],
        edges=[
            ("s", "setobj"), ("setobj", "visible"),
            ("visible", "skip", "否"), ("visible", "build", "是"), ("build", "sel"), ("sel", "res"),
            ("res", "upload", "否"), ("upload", "draw"), ("res", "draw", "是"),
            ("draw", "over"), ("over", "e"), ("skip", "e"), ("sel", "n1", "", "dashed"),
        ],
    )
    d_state = E.state_diagram(
        f"{SLUG}-state", "视口布局与相机链接状态图",
        states=[
            dict(id="s0", label="", kind="start"),
            dict(id="single", label="Single 单视口"),
            dict(id="split", label="Split 左右双视口"),
            dict(id="quad", label="Quad 四视口"),
            dict(id="linked", label="相机链接开启"),
            dict(id="depth", label="深度图二维叠加"),
        ],
        transitions=[
            ("s0", "single", "启动 / layout.single"),
            ("single", "split", "layout.split / 去噪、配准页签激活"),
            ("split", "single", "layout.single / 缺陷、测量页签激活"),
            ("single", "quad", "layout.quad"),
            ("quad", "single", "layout.single"),
            ("split", "quad", "layout.quad"),
            ("quad", "split", "layout.split"),
            ("single", "linked", "layout.link（对比场景）"),
            ("split", "linked", "layout.link"),
            ("linked", "single", "layout.link 关闭 / 切回单视口"),
            ("single", "depth", "选中 DepthImage 实体"),
            ("depth", "single", "选中点云实体 / 深度图移除"),
        ],
    )

    b = []
    b.append(E.p("三维视口是平台交互最频繁的区域：自研 OpenGL 4.3 Core 渲染引擎负责百万级点云的交互式绘制，八叉树 LOD 与固定容量缓冲区池控制显存与帧时间，多视口布局支撑「原图 vs 结果」并排对比，深度图以二维叠加层方式复用同一视口区域。"))
    b.append(E.h2(1, "设计目标"))
    b.append(E.ul([
        "<strong>交互帧率优先</strong>：八叉树按屏幕误差选择可见节点（叶容量 4096、最大深度 12、代表点上限 1024），点预算可调 1–8M 并夹紧到 8M 上限。",
        "<strong>显存可控</strong>：<code>PointBufferPool</code> 容量固定 8,000,000 点，VBO + SSBO 双缓冲 LRU 槽位，按需上传、按需淘汰，避免一次性上传整份点云。",
        "<strong>着色统一</strong>：顶点 RGB、法线、标量场 LUT（viridis / turbo / coolwarm / 灰度）、强度灰度、类别着色（定性 8 色）共用同一套 <code>RenderObject</code> 状态；缺陷高亮在着色之上叠加 800ms 脉冲。",
        "<strong>多视口对比</strong>：单 / 左右双 / 四视口切换，四个 <code>GlViewportWidget</code> 常驻并共享 GL 上下文，相机可链接；激活算法页签自动选择布局（去噪 / 配准双视口，缺陷 / 测量单视口）。",
        "<strong>深度图二维叠加</strong>：<code>DepthImageView</code> 用 QPainter 绘制伪彩 / 灰度栅格与原始值色标，不占用三维渲染对象；选中点云实体时自动撤除。",
        "<strong>无遮挡依赖的可测试性</strong>：视口提供 <code>viewCommandRequested</code>、<code>pointPicked</code>、<code>cursorWorldChanged</code> 等信号与确定性命令入口，UI 自检可在进程内投递鼠标 / 滚轮事件断言相机与渲染副作用。",
    ]))
    b.append(E.h2(2, "源码地图与职责"))
    b.append(E.table(
        ["文件", "职责"],
        [
            ["<code>renderer/ViewportLayoutWidget.*</code>", "单 / 双 / 四视口布局、splitter 管理、相机链接、深度图叠加、FPS 与光标信号转发、<code>setBusy</code> 忙碌态"],
            ["<code>renderer/GlViewportWidget.*</code>", "QOpenGLWidget：初始化 GL 资源、paintGL 调用引擎、鼠标 / 滚轮 / 键盘事件、拾取与框选、右键视图命令转发"],
            ["<code>renderer/RenderEngine.*</code>", "一帧渲染编排：调色板、网格 / 轴、HUD、点云、拾取反馈、脉冲高亮；统计信息 <code>RenderStats</code>"],
            ["<code>renderer/RenderObject.*</code>", "被渲染对象的轻量描述：点云引用、LOD、着色模式、色带、点大小、可见性、缺陷高亮、法线线段懒构建"],
            ["<code>renderer/OctreeLod.*</code>", "八叉树构建（可 CUDA 加速或 <code>std::execution::par</code>）、可见节点选择、拾取"],
            ["<code>renderer/PointBufferPool.*</code>", "固定 8M 容量的 VBO/SSBO LRU 槽位池与 <code>glMultiDrawArrays</code> 批量绘制"],
            ["<code>renderer/Camera.* / CameraController.*</code>", "轨道相机（yaw / pitch / distance / ortho）、六视图 + 等轴测预设、<code>fit</code>、射线生成；鼠标到相机操作映射"],
            ["<code>renderer/ColorMapLut.* / Palette.*</code>", "色带 LUT 与渲染调色板（主题令牌驱动）"],
            ["<code>renderer/GridAxisRenderer.* / HudOverlay.* / ColorRulerWidget.* / SelectionRenderer.*</code>", "网格与坐标轴、HUD（方向标 / 比例尺 / 统计）、视口右缘色标条、框选矩形与拾取环"],
            ["<code>renderer/DepthImageView.*</code>", "深度图二维显示：Viridis 伪彩 / 灰度、原始值色标、标题条（尺寸 / 位深 / 标定）"],
            ["<code>app/ViewportControlsWidget.*</code>", "把 Ribbon 视图 / 渲染控件 reparent 到视口悬浮层（左上视图与渲染分组，右上单 / 双 / 四分段）"],
        ],
    ))
    b.append(E.h2(3, "渲染状态与关键参数"))
    b.append(E.table(
        ["状态 / 参数", "取值", "默认", "说明"],
        [
            ["<code>ShadingMode</code>", "顶点 RGB / 法线 / 标量场 LUT / 强度灰度 / 类别着色", "顶点 RGB（无 RGB 时按可用属性回退）", "由 Ribbon「着色」下拉即时切换并触发重绘"],
            ["<code>ColorMap</code>", "viridis / turbo / coolwarm / 灰度 / 定性 8 色", "viridis", "标量场与缺陷类别着色使用；视口右缘色标联动"],
            ["点大小", "1–8 px", "2 px", "实时生效"],
            ["法线线段", "关 / 开", "关", "开启时按法线向量画出线段，懒构建法线属性"],
            ["LOD 点预算", "1–8M（滑块 + 数值框）", "8M", "传给 <code>setPointBudget</code>，引擎内再次夹到 8M"],
            ["背景", "深 / 浅双档", "深", "仅指视口背景，应用整体仅深色主题"],
            ["网格 / 坐标轴", "开关（G 键切换网格）", "开 / 开", "GridAxisRenderer 绘制"],
            ["视图预设", "六视图 + 等轴测", "—", "前 / 后 / 左 / 右 / 俯 / 仰 / 等轴测；<code>F</code> 贴合包围盒"],
        ],
    ))
    b.append(E.h2(4, "静态结构：类图"))
    b.append(E.fig_diagram(P, d_class, "1", "三维视口与渲染引擎类图（UML Class Diagram）", E.UML_LEGEND_CLASS))
    b.append(E.h2(5, "动态行为：相机交互与绘制时序"))
    b.append(E.p("一次鼠标拖动只改变相机参数；视口重绘时 <code>RenderEngine</code> 才向 <code>RenderObject</code> 请求当前相机与预算下的可见 LOD 节点，再由缓冲区池保证对应槽位驻留后批量绘制。拾取与框选走独立路径，结果通过 <code>pointPicked</code> 与状态栏统计回传。"))
    b.append(E.fig_diagram(P, d_seq, "2", "相机交互与一帧绘制时序（UML Sequence Diagram）"))
    b.append(E.h2(6, "处理流程：点云上传与 LOD 绘制"))
    b.append(E.fig_diagram(P, d_act, "3", "点云上传与 LOD 绘制活动流程（UML Activity Diagram）"))
    b.append(E.h2(7, "交互与状态：布局与相机链接"))
    b.append(E.p("布局状态机决定哪些视口可见以及相机是否联动：去噪与配准页签激活时切换到 Split 以便原图与结果并排；缺陷与测量页签激活时回到 Single；深度图实体被选中时进入二维叠加态，选中点云后退出。"))
    b.append(E.fig_diagram(P, d_state, "4", "视口布局与相机链接状态图（UML State Machine Diagram）"))
    b.append(E.h2(8, "性能与正确性设计"))
    b.append(E.table(
        ["主题", "设计", "权衡"],
        [
            ["八叉树 LOD", "自顶向下按视距 / 屏幕误差选择节点，优先展开靠近相机的节点直到用满点预算", "数千万点无法全量绘制；预算上限保证帧时间可预测"],
            ["缓冲区池", "固定容量 8M，VBO + SSBO 双缓冲，LRU 淘汰；<code>glMultiDrawArrays</code> 合并批次", "显存占用有上界；切换视角时可能出现少量重新上传"],
            ["CUDA 加速建树", "可选 CUDA 路径（<code>-gencode</code> 含 sm_89），无 CUDA 时 <code>std::execution::par</code>", "建树是导入后的主要耗时；两条路径结果一致"],
            ["属性变更", "<code>RenderEngine::refreshAttributes</code> 处理着色 / 点大小 / 色带变化，避免重建八叉树与 VBO", "着色切换必须即时（<1 帧），不能触发重传几何"],
            ["缺陷高亮", "800ms 周期脉冲，基于 <code>PulseTime</code> 的着色器 uniform", "持续动画的刷新与 UI 事件循环解耦，仅在存在缺陷结果时启用"],
            ["拾取", "Alt+左键框选统计点数与包围盒；Ctrl+左键点选读取世界坐标并由 <code>cursorWorldChanged</code> 更新状态栏", "拾取直接在 CPU 侧 LOD / 点集上完成，不引入额外 GPU 拾取缓冲"],
        ],
    ))
    b.append(E.callout("边界与约束", E.ul([
        "OpenGL 4.3 Core Profile 是硬性要求（<code>main.cpp</code> 通过 <code>QSurfaceFormat</code> 设置 4.3 Core / 24 位深度 / 4x MSAA）。",
        "v1 仅深色应用主题；「背景双档」只影响视口背景深浅。",
        "法线着色与法线线段依赖 <code>NormalEstimator</code> 懒估计结果，首次开启会有一次计算开销。",
        "类别着色默认使用定性 8 色调色板；缺陷类别表在 <code>models/defect.classes.json</code> 中定义。",
    ])))
    pages.append((f"modules/{SLUG}/design.html", E.module_page(
        SLUG, "design",
        "自研 OpenGL 渲染引擎、八叉树 LOD、缓冲区池、相机、着色、色标、深度图叠加与多视口布局的设计。",
        ["RenderEngine", "RenderObject", "OctreeLod", "PointBufferPool", "Camera", "ViewportLayoutWidget"],
        "\n".join(b))))

    # ------------------------------------------------------------------
    # 使用指南
    # ------------------------------------------------------------------
    g = []
    g.append(E.p("本指南说明如何在三维视口中操作相机、切换着色与点大小、调整 LOD 预算、切换视口布局与相机链接，以及使用拾取工具和深度图二维叠加。截图来自真实运行界面。"))
    g.append(E.h2(1, "视口区域与悬浮控件"))
    g.append(E.p("视口占据主窗口中央区域。左上角悬浮「视图」面板包含视图预设、网格 / 轴开关与「渲染」分组（着色、色带、点大小、法线线段、LOD 点预算）；右上角是「单 / 双 / 四」布局分段按钮。左下角显示方向轴与比例尺（HUD），右下角状态栏显示光标世界坐标、点数 / 面数与 FPS。"))
    g.append(E.fig_shot(P, "02_file_imported.png", "1", "单视口 + 悬浮控件：左上视图 / 渲染分组，右上单 / 双 / 四布局切换，左下方向轴与比例尺"))
    g.append(E.h2(2, "相机操作"))
    g.append(E.table(
        ["操作", "效果"],
        [
            ["左键拖动", "绕目标点旋转（orbit）"],
            ["中键拖动", "平移目标点（pan）"],
            ["滚轮", "缩放（zoom）"],
            ["<code>F</code> 键 / 悬浮面板「贴合」", "相机贴合当前对象包围盒"],
            ["<code>G</code> 键 / 悬浮面板「网格」", "切换地面网格显示"],
            ["悬浮面板「轴」", "切换坐标轴显示"],
            ["视图预设：等轴测 / 俯视 / 前视 / 左视", "切换相机到对应标准视角（六视图 + 等轴测）"],
            ["右键（视口内）", "通过 <code>viewCommandRequested</code> 转发视图 / 布局命令"],
        ],
    ))
    g.append(E.h2(3, "着色、色带与点大小"))
    g.append(E.ol([
        "在左上悬浮面板找到「渲染」分组。",
        "<strong>着色</strong>下拉可选：顶点 RGB、法线、标量场 LUT、强度灰度、类别着色；默认按数据可用属性选择（带 RGB 的点云默认顶点 RGB）。",
        "<strong>色带</strong>下拉可选 viridis / turbo / coolwarm / 灰度 / 定性 8 色；当激活标量场或类别着色时，视口右缘的色标条同步更新。",
        "拖动<strong>点大小</strong>滑块（1–8 px，默认 2 px），点云大小实时生效并重绘。",
        "<strong>法线线段</strong>选择「关 / 开」：开启后沿法线画线段，便于检查法线与异常方向。",
        "<strong>LOD 点预算</strong>滑块或数值框（1–8M，默认 8M）：控制单帧最多绘制的代表点数，降低预算可提升超大点云的交互帧率。",
    ], "steps"))
    g.append(E.h2(4, "视口布局与相机链接"))
    g.append(E.p("点击视口右上角的「单 / 双 / 四」可切换布局；在双视口或四视口下，可通过 Ribbon / 悬浮层中的相机链接开关让多个视口同步转动，用于对比原图与结果、或同一份数据的两次实验。进入去噪 / 配准页签时平台会自动切到左右双视口，进入缺陷 / 测量页签时自动回到单视口。"))
    g.append(E.fig_shot(P, "03_viewports_quad.png", "2", "四视口布局：同一场景的四个独立视口，共享 GL 上下文与缓冲区池"))
    g.append(E.h2(5, "深度图二维叠加"))
    g.append(E.p("选中数据树中的深度图实体（如 <code>depth_sample.png</code>）时，视口切换为二维深度图显示：顶部信息条显示文件名、尺寸、位深、原始值范围与标定范围；右侧色标以原始像素值标注。文件页签的「伪彩显示」按钮在 Viridis 伪彩与灰度之间切换。选中任意点云实体即可撤除叠加层返回三维视图。"))
    g.append(E.fig_shot(P, "04_depth_pseudo.png", "3", "深度图伪彩叠加：二维显示 + 右侧原始值色标（1000–5000）+ 顶部标定信息条"))
    g.append(E.fig_shot(P, "05_depth_grayscale.png", "4", "深度图灰度叠加：同一数据仅改变色彩映射"))
    g.append(E.h2(6, "拾取与统计"))
    g.append(E.ul([
        "<strong>Ctrl + 左键点选</strong>：读取点击处点云坐标，状态栏显示光标世界坐标（X / Y / Z / 单位）。",
        "<strong>Alt + 左键框选</strong>：拖出矩形框选点集，统计选中点数与包围盒并回传视口信号。",
        "方向轴与比例尺（左下角 HUD）随相机实时更新，帮助判断当前视角与尺度。",
    ]))
    g.append(E.h2(7, "常见问题与性能提示"))
    g.append(E.callout("常见问题", E.ul([
        "<strong>拖动卡顿？</strong> 降低 LOD 点预算（例如 2M），或隐藏暂时不需要查看的结果实体；关闭法线线段。",
        "<strong>看不到点云？</strong> 按 <code>F</code> 贴合包围盒；检查对象是否被隐藏；确认已选中该实体。",
        "<strong>颜色像是一团？</strong> 检查「着色」是否选在标量场 LUT / 类别着色，而当前对象没有对应属性；切回顶点 RGB 或法线。",
        "<strong>法线开关首次变慢？</strong> 首次开启需要调用法线估计（含加权 PCA），属正常一次性开销。",
        "<strong>深度图与三维点云同时存在？</strong> 深度图是互斥的二维叠加层，选中点云即退出叠加。",
    ]), "warn"))
    g.append(E.p("相关文档：<a href='../data-io/guide.html'>数据管理与文件导入导出 · 使用指南</a>；<a href='../app-shell/guide.html'>主界面工作台 · 使用指南</a>（快捷键与主题）。"))
    pages.append((f"modules/{SLUG}/guide.html", E.module_page(
        SLUG, "guide",
        "如何操作三维视口：相机、视图预设、着色与色带、点大小、法线、LOD 预算、多视口布局、深度图叠加与拾取，含真实截图。",
        ["相机", "着色", "LOD 预算", "四视口", "深度图叠加", "拾取"],
        "\n".join(g))))
    return pages
