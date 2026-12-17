# -*- coding: utf-8 -*-
"""模块 01：数据管理与文件导入导出（data-io）。"""

from . import engine as E

SLUG = "data-io"
P = "../../"


def build():
    pages = []
    # ------------------------------------------------------------------
    # 设计文档
    # ------------------------------------------------------------------
    d_class = E.class_diagram(
        f"{SLUG}-class", "数据管理模块类图",
        classes=[
            dict(name="FilePageController", stereotype="QObject", attrs=[
                "m_document : SceneDocument*", "m_views : ViewportLayoutWidget*",
                "m_depthOverlay : bool", "m_recent : QStringList"],
                methods=[
                    "+ importCloud() / importDepth()", "+ importPath(path)",
                    "+ exportCloud() / exportMetrics()", "+ applyRenderSettings()",
                    "+ showRecentFiles()", "+ toggleDepthOverlay(entity)"]),
            dict(name="SceneDocument", stereotype="QObject", attrs=[
                "m_entities : QVector<SceneEntity>", "m_selectedId : QString"],
                methods=[
                    "+ addPointCloud(name, cloud, source)", "+ addDepthImage(name, image, source)",
                    "+ addResult(parentId, algoId, cloud, metricsJson)",
                    "+ remove(id) / setSelected(id) / setVisible(id, on)",
                    "+ find(id) / ids() / idsByGroup(group)", "s entityAdded / entityRemoved / selectionChanged"]),
            dict(name="SceneEntity", stereotype="struct", attrs=[
                "id : QString", "name : QString", "kind : EntityKind {PointCloud, DepthImage, Result}",
                "visible : bool", "group : QString", "algoId : QString", "parentId : QString",
                "metricsJson : QString", "cloud : PointCloud", "depth : shared_ptr<DepthImage>"],
                methods=[]),
            dict(name="DBTreeWidget", stereotype="QTreeWidget", attrs=["m_model : DBTreeModel"],
                methods=["+ selectEntity(id)", "+ onContextMenu()", "- dragEnterEvent / dropEvent"]),
            dict(name="DBTreeModel", stereotype="QAbstractItemModel", attrs=["m_document : SceneDocument*"],
                methods=["+ rowCount() / data() / flags()", "+ addEntity / removeEntity / refresh()"]),
            dict(name="PropertiesPanel", stereotype="QWidget", attrs=["m_stack : QStackedWidget"],
                methods=["+ showEntity(entity)", "+ showScalarStats()", "+ showDepthInfo()"]),
            dict(name="PointCloudIO", stereotype="namespace", attrs=["# (纯函数集合)"],
                methods=[
                    "+ detectFormat(path) : CloudFormat", "+ readPointCloud(path, cloud, progress) : bool",
                    "+ writePointCloud(path, cloud) : bool", "+ e57Supported() : bool"]),
            dict(name="DepthImageIO", stereotype="namespace", attrs=[],
                methods=["+ depthImageSupported() : bool",
                          "+ readDepthImage(path, image) : bool",
                          "+ loadSidecar(path, scale, offset)"]),
            dict(name="CsvExporter", stereotype="namespace", attrs=[],
                methods=["+ appendCsvRow(path, ExperimentRecord) : bool"]),
            dict(name="PointCloud", stereotype="struct", attrs=[
                "xyz : QVector<Point>", "normals / rgb : QVector<...>", "labels / fields / activeScalarIdx"],
                methods=["+ size() / bounds()", "+ toPcdvPointBuffer() : PcdvPointBuffer"]),
            dict(name="DepthImage", stereotype="struct", attrs=[
                "width, height : int", "scale, offset : double", "calibrated : bool",
                "pixels : 原始值", "normalized() / depthMm() / rawRange()", "bitDepth : 8 | 16"],
                methods=[]),
            dict(name="AlgorithmResult", stereotype="struct", attrs=[
                "outCloud : PointCloud", "transform[16] : float", "metricsJson : QString",
                "logText : QString", "algorithmId : QString"], methods=[]),
        ],
        relations=[
            dict(a="FilePageController", b="SceneDocument", kind="association", label="写入实体 / 监听选中", m1="1", m2="1"),
            dict(a="FilePageController", b="PointCloudIO", kind="dependency", label="导入导出"),
            dict(a="FilePageController", b="DepthImageIO", kind="dependency", label="深度图"),
            dict(a="FilePageController", b="CsvExporter", kind="dependency", label="指标追加"),
            dict(a="SceneDocument", b="SceneEntity", kind="composition", label="持有 0..*", m1="1", m2="0..*"),
            dict(a="DBTreeWidget", b="DBTreeModel", kind="composition", m1="1", m2="1"),
            dict(a="DBTreeModel", b="SceneDocument", kind="association", m1="1", m2="1"),
            dict(a="PropertiesPanel", b="SceneEntity", kind="dependency", label="只读展示"),
            dict(a="SceneEntity", b="PointCloud", kind="aggregation", label="cloud"),
            dict(a="SceneEntity", b="DepthImage", kind="aggregation", label="depth"),
            dict(a="FilePageController", b="AlgorithmResult", kind="dependency", label="导出 transform / metrics", m2="0..*"),
        ],
        notes=[dict(name="n1", text="SceneEntity 用值语义保存导入结果；\n结果实体的 cloud 由 AlgorithmResult\n回填，整个场景只由 SceneDocument 管理。", attach="SceneDocument")],
    )
    d_seq = E.sequence_diagram(
        f"{SLUG}-seq", "导入点云并刷新界面的时序",
        participants=[
            dict(id="user", label="用户", kind="actor"),
            dict(id="fpc", label="FilePageController", kind="object"),
            dict(id="thread", label="IO 后台线程", kind="object"),
            dict(id="io", label="PointCloudIO", kind="component"),
            dict(id="doc", label="SceneDocument", kind="object"),
            dict(id="tree", label="DBTreeWidget / Model", kind="object"),
            dict(id="props", label="PropertiesPanel", kind="object"),
            dict(id="view", label="ViewportLayoutWidget", kind="boundary"),
        ],
        steps=[
            ("msg", "user", "fpc", "Ribbon「导入点云」/ 拖放 / 最近文件", "async"),
            ("activate", "fpc"),
            ("msg", "fpc", "fpc", "QFileDialog 选择文件，后缀分发", "self"),
            ("msg", "fpc", "thread", "启动解析任务（进度回调）", "async"),
            ("activate", "thread"),
            ("msg", "thread", "io", "readPointCloud(path, cloud, progress)", "sync"),
            ("msg", "io", "io", "detectFormat → 对应格式 Reader 解析", "self"),
            ("msg", "io", "thread", "PointCloud（成功）/ 错误信息（失败）", "reply"),
            ("frag_start", "alt", "[解析成功]"),
            ("msg", "thread", "fpc", "finished(cloud)", "async"),
            ("msg", "fpc", "doc", "addPointCloud(name, cloud, source)", "sync"),
            ("msg", "doc", "tree", "entityAdded → 重建分组行", "async"),
            ("msg", "fpc", "doc", "setSelected(newId)", "sync"),
            ("msg", "doc", "tree", "selectionChanged → selectEntity(id)", "async"),
            ("msg", "doc", "props", "onEntitySelected → showEntity(entity)", "async"),
            ("msg", "fpc", "view", "创建 RenderObject（LOD）→ setObject → fitAll", "async"),
            ("msg", "fpc", "fpc", "写入最近文件（最多 8 条）", "self"),
            ("frag_else", "[解析失败]"),
            ("msg", "fpc", "user", "状态栏 / 对话框提示失败原因", "reply"),
            ("frag_end",),
            ("deactivate", "thread"),
            ("deactivate", "fpc"),
        ],
    )
    d_act = E.activity_diagram(
        f"{SLUG}-activity", "文件导入分发流程",
        nodes=[
            dict(id="s", label="", kind="start"),
            dict(id="pick", label="用户选择文件（对话框 / 拖放 / 最近文件）"),
            dict(id="ext", label="按后缀识别类型", kind="decision"),
            dict(id="cloud", label="启动 IO 线程解析点云<br/>PLY / PCD / TXT / ASC / XYZ / OBJ / STL"),
            dict(id="depth", label="解析深度图<br/>8/16bit PNG / TIFF + 同名 .json sidecar"),
            dict(id="unsup", label="不支持或缺少依赖？", kind="decision"),
            dict(id="errmsg", label="明确提示原因<br/>（OpenCV 缺失 / LAS 需 Open3D / 解析错误）"),
            dict(id="ok", label="addPointCloud / addDepthImage<br/>选中实体、刷新数据树与属性面板"),
            dict(id="render", label="点云：构建 RenderObject → fitAll<br/>深度图：二维叠加 + 清空三维高亮"),
            dict(id="fail", label="提示失败，保留当前场景"),
            dict(id="e", label="", kind="end"),
            dict(id="e2", label="", kind="end"),
            dict(id="e3", label="", kind="end"),
        ],
        edges=[
            ("s", "pick"), ("pick", "ext"),
            ("ext", "cloud", "点云后缀"), ("ext", "depth", "图像后缀"), ("ext", "unsup", "其他"),
            ("cloud", "ok", "解析成功"), ("depth", "ok", "解析成功"),
            ("cloud", "fail", "解析失败"), ("depth", "fail", "解析失败 / 缺 OpenCV"),
            ("unsup", "errmsg", "是"), ("unsup", "fail", "否"),
            ("errmsg", "e3"),
            ("ok", "render"), ("render", "e"), ("fail", "e2"),
        ],
    )
    d_state = E.state_diagram(
        f"{SLUG}-state", "场景实体生命周期状态图",
        states=[
            dict(id="s0", label="", kind="start"),
            dict(id="parse", label="解析中（IO 线程）"),
            dict(id="stored", label="已入库 · 可见"),
            dict(id="selected", label="已选中"),
            dict(id="hidden", label="已隐藏"),
            dict(id="removed", label="", kind="end"),
        ],
        transitions=[
            ("s0", "parse", "导入 / 执行算法"),
            ("parse", "stored", "addPointCloud / addDepthImage / addResult"),
            ("parse", "removed", "解析失败 [放弃]"),
            ("stored", "selected", "setSelected / 树点击"),
            ("selected", "stored", "选中其他实体"),
            ("stored", "hidden", "右键隐藏 / setVisible(false)"),
            ("hidden", "stored", "右键显示"),
            ("stored", "removed", "remove()"),
            ("hidden", "removed", "remove()"),
        ],
    )

    b = []
    b.append(E.p("数据管理模块负责把外部文件变成平台内可用的场景实体，并把场景状态同步到数据树、属性面板与图层面板；同时提供导出能力，使一次验证实验的输入与结果可以离开平台进入报告或下一步实验。"))
    b.append(E.h2(1, "设计目标与范围"))
    b.append(E.ul([
        "<strong>格式覆盖</strong>：点云支持 PLY / PCD（自研读写器）、TXT / ASC / XYZ（ASCII，支持 <code>#</code> 注释、表头、空格 / TAB / 逗号分隔）、OBJ（顶点 + 可选顶点色）、STL（二进制 / ASCII，三角顶点去重）；LAS / LAZ / E57 通过可选 Open3D 读入。",
        "支持 8/16bit 单通道 PNG / TIFF 深度图（OpenCV 可选依赖），同名 <code>.json</code> sidecar 提供 <code>scale / offset</code> 标定；缺失 OpenCV 时给出明确提示而不是静默失败。",
        "导出点云 PLY / PCD、指标 CSV（追加行，便于多次实验汇总；行末 <code>run_id</code> 标识运行批次/会话，旧表头自动升级补列），导出目标实体类型受限（CSV 只接受 Result 实体）。",
        "导入解析放在后台线程并带进度回调，失败时保留当前场景；最近文件最多保留 8 条。",
        "场景实体模型统一承载点云、深度图与算法结果三类实体，支持显隐、选择、移除与按来源 / 结果分组。",
    ]))
    b.append(E.h2(2, "职责与源码地图"))
    b.append(E.table(
        ["文件", "职责", "关键点"],
        [
            ["<code>app/FilePageController.*</code>", "文件页签动作编排：导入点云 / 深度图、最近文件、导出、深度图伪彩开关、渲染设置同步", "唯一直接调用 <code>io</code> 与 <code>SceneDocument</code> 的控制器"],
            ["<code>app/SceneDocument.*</code>", "场景实体仓库与选中 / 显隐状态；发出 <code>entityAdded / entityRemoved / visibilityChanged / selectionChanged</code>", "结果实体由 <code>addResult</code> 创建，name 形如 <code>父实体 · algoId</code>，group=<code>result</code>"],
            ["<code>app/DBTreeModel.* / DBTreeWidget.*</code>", "按「场景 / 结果」分组展示实体，随文档信号刷新；右键显隐 / 移除；支持拖放导入", "树选择变化发出 <code>entitySelected(id)</code>；文档选中变化反向定位树行"],
            ["<code>app/PropertiesPanel.*</code>", "只读属性页：点数 / 尺寸 / 来源、标量场统计、深度图尺寸 / 位深 / 值域 / 标定", "与算法参数页共用右侧 QStackedWidget"],
            ["<code>io/PointCloudIO.*</code> + <code>io/formats/</code>", "格式识别与读写分派：PlyReader / PcdReader / AsciiReader / MeshReader，PlyWriter / PcdWriter", "<code>detectFormat</code> 统一后缀判定"],
            ["<code>io/DepthImageIO.*</code>", "深度图读入与 sidecar 标定；OpenCV 缺失时 <code>depthImageSupported()</code> 为 false", "深度图实体在属性面板显示物理深度范围"],
            ["<code>io/CsvExporter.*</code>", "把一次实验的实体信息、指标、backend 快照与 <code>run_id</code> 批次标识追加为 CSV 行；旧版无 <code>run_id</code> 表头原地升级（补列并保留历史行）", "使用 <code>MetricsContainer::fromMetricsJson</code> 解析指标"],
            ["<code>common/PointCloud.* / DepthImage.* / AlgorithmResult.*</code>", "领域数据结构；<code>PointCloud::toPcdvPointBuffer</code> 打通 UI 与 DLL 边界", "SoA 存储，标量场 activeScalarIdx 指向当前着色标量"],
        ],
    ))
    b.append(E.h2(3, "核心数据结构与契约"))
    b.append(E.table(
        ["结构 / 字段", "类型", "说明"],
        [
            ["<code>SceneEntity::kind</code>", "<code>PointCloud | DepthImage | Result</code>", "决定属性面板展示内容与可作为哪些算法的输入"],
            ["<code>SceneEntity::parentId</code>", "QString", "结果实体指向输入实体；<code>register.*</code> 的次级输入实体由控制器单独跟踪"],
            ["<code>SceneEntity::group</code>", "QString", "「场景」或「result」，数据树按此分组"],
            ["<code>SceneEntity::metricsJson</code>", "QString", "算法输出的统一指标 JSON（算法 id、参数、backend/device、指标数组、data 快照）"],
            ["<code>DepthImage::scale / offset</code>", "double", "物理深度公式 <code>depth_mm = raw × scale + offset</code>；<code>calibrated</code> 标记是否加载了 sidecar"],
            ["<code>DepthImage::rawRange / bitDepth</code>", "pair / int", "原始值域与位深，用于伪彩色标与属性面板"],
            ["<code>SceneDocument::idsByGroup(group)</code>", "QVector<QString>", "供导出与批量操作按分组过滤"],
        ],
    ))
    b.append(E.h2(4, "静态结构：类图"))
    b.append(E.fig_diagram(P, d_class, "1", "数据管理模块类图（UML Class Diagram）", E.UML_LEGEND_CLASS))
    b.append(E.h2(5, "动态行为：导入时序"))
    b.append(E.p("点云导入是「控制器 → IO 线程 → 场景文档 → 多面板联动」的典型链路：解析在后台线程完成，主线程只做实体入库、选中与界面刷新；新实体成为选中实体后，属性面板通过 <code>onEntitySelected</code> 刷新，视口由 <code>RenderObject</code> 承载并按包围盒贴合相机。"))
    b.append(E.fig_diagram(P, d_seq, "2", "导入点云并刷新界面的时序（UML Sequence Diagram）"))
    b.append(E.h2(6, "处理流程：文件导入分发"))
    b.append(E.p("导入入口统一收敛到 <code>FilePageController::importPath</code>：后缀识别出点云、深度图或未知类型后分别进入解析路径；任何一种解析失败都会在状态栏或对话框给出原因并保持场景不变。"))
    b.append(E.fig_diagram(P, d_act, "3", "文件导入分发活动流程（UML Activity Diagram）"))
    b.append(E.h2(7, "交互与状态：场景实体生命周期"))
    b.append(E.p("实体以可见状态入库，可被选中、隐藏、重新显示或移除；隐藏只影响视口渲染与叠加层，不删除数据；移除会从数据树与视口中同时清除并同步 <code>SceneDocument</code>。"))
    b.append(E.fig_diagram(P, d_state, "4", "场景实体生命周期状态图（UML State Machine Diagram）"))
    b.append(E.h2(8, "导出契约"))
    b.append(E.table(
        ["导出动作", "入口", "目标实体", "产物"],
        [
            ["导出点云", "Ribbon 文件 → 导出点云", "任意含点云的实体（导入点云或结果实体）", "PLY / PCD，后缀由对话框选择决定"],
            ["导出指标", "Ribbon 文件 → 导出指标", "仅 Result 实体", "追加 CSV 行，含算法 id、指标、backend 快照与 <code>run_id</code> 批次标识"],
            ["变换矩阵", "配准页签 → 导出变换", "最近一次 <code>register.*</code> 结果", "<code>transform_row_major</code> 16 个浮点值 + algorithm_id（详见配准模块）"],
            ["测量报告", "测量页签 → 导出报告", "同一输入下各 <code>measure.*</code> 最新结果（会话级汇总）", "<code>out/reports/measure_*.json</code>（<code>schema=pcdv.measure.report/2</code>，详见测量模块）"],
            ["深度图查看", "文件 → 伪彩显示（默认勾选）", "当前选中深度图实体", "视口二维叠加层 + 色标；切回点云实体时自动撤除"],
        ],
    ))
    b.append(E.h2(9, "异常、边界与设计权衡"))
    b.append(E.table(
        ["场景 / 决策", "处理方式", "理由"],
        [
            ["解析大文件阻塞界面", "IO 放到后台线程，进度回调更新状态", "百万点 PLY 解析可达数秒，必须保持 UI 可响应"],
            ["OpenCV / Open3D 未安装", "能力可用性由 <code>depthImageSupported()</code> / <code>e57Supported()</code> 暴露，导入时明确提示", "可选依赖缺失不能导致构建或启动失败，也不能假装支持"],
            ["点云与深度图并存", "深度图以二维叠加层显示，选中深度图时不占用三维渲染对象；切回点云实体自动撤除叠加层", "深度图是 2.5D 标量栅格，二维正交显示更便于核对数值与标定"],
            ["同名 / 同源多次导入", "每次导入生成唯一实体 id，名称沿用文件名，结果实体名称带父实体与算法 id", "同一份数据多次实验互不覆盖，便于并排对比"],
            ["属性面板只读 vs 算法参数可编辑", "属性页只读，参数表单由算法 schema 驱动并放在同一面板栈的另一页", "防止用户误改场景数据；参数随算法切换动态生成"],
            ["导出 CSV 追加而非覆盖", "每次导出追加一行并保留表头；行末 <code>run_id</code> 标识运行批次（UI 会话 <code>ui-*</code>、探针 <code>probe-*</code>），旧表头自动升级补列并保留历史行", "多次实验汇总到同一 CSV 便于统计对比，且能按批次区分同源记录"],
        ],
    ))
    b.append(E.callout("扩展点", E.p("新增点云格式时，在 <code>io/formats/</code> 增加 Reader / Writer，接入 <code>PointCloudIO::detectFormat</code> 与 <code>readPointCloud / writePointCloud</code> 的分派即可；场景实体与控制器无需修改。新增实体类别需要在 <code>SceneDocument::EntityKind</code>、数据树分组、属性面板与导出校验四处同步。"), "ok"))
    pages.append((f"modules/{SLUG}/design.html", E.module_page(
        SLUG, "design",
        "数据导入、解析、场景实体管理、数据树 / 属性联动与导出的设计方案，含类图、顺序图、活动图与状态图。",
        ["FilePageController", "SceneDocument", "DBTreeWidget", "PropertiesPanel", "PointCloudIO", "DepthImageIO", "CsvExporter"],
        "\n".join(b))))

    # ------------------------------------------------------------------
    # 使用与交互指南
    # ------------------------------------------------------------------
    g = []
    g.append(E.p("本指南基于真实主窗口截图，说明如何导入点云与深度图、在数据树与属性面板中查看场景对象、切换深度图显示模式以及导出结果。所有界面截图由 <code>pcdv.exe --docshots</code> 驱动真实主窗口采集，分辨率 2400px 宽，可点击放大查看。"))
    g.append(E.h2(1, "前置条件与入口"))
    g.append(E.ul([
        "启动 <code>out/bin/pcdv.exe</code>（需将 Qt 6.5.3 的 <code>bin</code> 加入 PATH；OpenCV 为深度图可选依赖）。",
        "仓库 <code>samples/</code> 自带 4 份点云与 1 份带标定的 16bit 深度图：<code>plane_defect.xyz</code>、<code>cube_rgb.asc</code>、<code>sphere_noisy.txt</code>、<code>gear_profile.xyz</code>、<code>depth_sample.png</code>（同名 <code>depth_sample.json</code> 提供 <code>scale=0.05, offset=10.0</code>）。",
        "程序启动后默认停在「文件」页签；数字键 <code>1</code> 可随时切回。",
    ]))
    g.append(E.h2(2, "界面总览"))
    g.append(E.fig_shot(P, "01_main_empty.png", "1", "空场景主界面：Ribbon 文件页签、左侧数据树、中间视口与悬浮控件、右侧属性/算法参数面板、底部 Console 与状态栏"))
    g.append(E.p("空场景下的界面分为五块：顶部 Ribbon（五个页签：文件 / 点云去噪 / 点云配准 / 缺陷检测 / 点云测量），左侧数据树，中间 OpenGL 视口（左上悬浮「视图」面板、右上「单 / 双 / 四」布局切换），右侧属性 / 算法参数面板，底部可折叠 Console（<code>Ctrl+`</code>）与状态栏（坐标、点数 / 面数、推理后端与设备、FPS）。"))
    g.append(E.h2(3, "导入点云"))
    g.append(E.ol([
        "在「文件」页签点击<strong>导入点云</strong>（文件夹图标），或直接把文件拖到主窗口，或点击「最近文件」选择历史记录。",
        "在文件对话框中选择 <code>samples/cube_rgb.asc</code> 并确认。解析在后台线程执行，完成后状态栏显示「已加载 cube_rgb.asc」。",
        "数据树「场景」组出现 <code>cube_rgb.asc</code>，点数列显示 3000；该实体自动成为选中项。",
        "属性面板显示实体属性：名称、来源路径、类型（点云）、点数 3000。",
        "视口自动创建渲染对象并按包围盒贴合相机（F 键可再次贴合），按文件自带 RGB 以「顶点 RGB」方式着色。",
    ], "steps"))
    g.append(E.fig_shot(P, "02_file_imported.png", "2", "导入 samples/cube_rgb.asc 后的界面：数据树出现实体、属性面板显示点数与来源、视口显示 RGB 着色点云"))
    g.append(E.h3("数据树与属性面板"))
    g.append(E.ul([
        "<strong>选中</strong>：单击树中实体，该实体进入选中态，属性面板与当前算法页签的输入实体同步更新。",
        "<strong>显示 / 隐藏</strong>：右键实体 → 隐藏 / 显示，只影响视口渲染，不删除数据。",
        "<strong>移除</strong>：右键实体 → 从场景移除，同步从数据树与视口删除。",
        "<strong>结果实体</strong>：算法执行成功后出现在「结果」分组，名称形如 <code>cube_rgb.asc · denoise.dmrdenoise</code>，可单独选中、着色、导出。",
        "<strong>属性面板</strong>：点云显示点数 / 尺寸 / 来源 / 标量场统计；深度图显示尺寸、位深、原始值域与标定后的物理深度范围。",
    ]))
    g.append(E.h2(4, "导入深度图与切换显示"))
    g.append(E.ol([
        "在「文件」页签点击<strong>深度图</strong>（文件图标），选择 <code>samples/depth_sample.png</code>。若同名 <code>.json</code> 存在，自动读取 <code>scale / offset</code> 并标记为已标定。",
        "深度图以二维叠加层显示在视口中央：顶部信息条显示「文件名 | 尺寸 | 位深 | 原始值范围 | 标定范围」，右侧为原始值色标（Viridis 伪彩）。",
        "取消勾选 / 再次勾选 Ribbon 的<strong>伪彩显示</strong>，可在 Viridis 伪彩与灰度模式间切换。",
        "在数据树中点击点云实体，深度图叠加层自动撤除并恢复三维场景显示。",
    ], "steps"))
    g.append(E.fig_shot(P, "04_depth_pseudo.png", "3", "深度图伪彩显示：视口顶部信息条、右侧原始值色标、属性面板显示 160×120 / 16bit / 数值范围 1000–5000 / 物理深度 60.00–260.00 mm"))
    g.append(E.fig_shot(P, "05_depth_grayscale.png", "4", "深度图切换为灰度显示（同一份数据与标定信息，仅色彩映射变化）"))
    g.append(E.callout("深度图标定公式", E.p("物理深度（mm）= 原始像素值 × <code>scale</code> + <code>offset</code>。示例 <code>depth_sample.png</code> 原始值 1000–5000，<code>scale=0.05, offset=10</code>，对应物理深度 60.00–260.00 mm。缺失 sidecar 时按未标定显示，色标仍使用原始值。"), ""))
    g.append(E.h2(5, "导出数据"))
    g.append(E.table(
        ["动作", "操作位置", "说明"],
        [
            ["导出点云", "当前页签 Ribbon / 文件 → 导出点云", "选中含点云的实体后触发，保存为 PLY 或 PCD（按对话框所选后缀）"],
            ["导出指标", "选中「结果」分组中的结果实体 → 文件 → 导出指标", "把指标追加写入 CSV（每行一次实验，列末 <code>run_id</code> 标识当前 UI 会话，便于按批次汇总对比）"],
            ["导出变换 / 测量报告", "配准页签 → 导出变换；测量页签 → 导出报告", "分别输出 4×4 行主序矩阵 JSON 与 <code>out/reports/measure_*.json</code>（会话级汇总，含 input 与 results）"],
        ],
    ))
    g.append(E.h2(6, "格式支持与注意事项"))
    g.append(E.table(
        ["类别", "格式", "依赖 / 说明"],
        [
            ["点云（读）", "PLY、PCD", "自研读写器"],
            ["点云（读）", "TXT / ASC / XYZ", "ASCII，支持 <code>#</code> 注释、表头、空格 / TAB / 逗号分隔"],
            ["点云（读）", "OBJ", "顶点 + 可选顶点色；STL：二进制 / ASCII，三角顶点去重"],
            ["点云（读）", "LAS / LAZ / E57", "需可选 Open3D；未安装时导入会明确报错"],
            ["点云（写）", "PLY、PCD", "导出对话框选择后缀"],
            ["深度图（读）", "8/16bit 单通道 PNG / TIFF", "需可选 OpenCV；缺失时明确提示"],
            ["深度图标定", "同名 <code>.json</code> sidecar", "<code>{\"scale\":0.05,\"offset\":10.0}</code>"],
        ],
    ))
    g.append(E.callout("常见问题", E.ul([
        "<strong>导入后视口空白？</strong> 确认已选中点云实体并且实体未被隐藏；按 <code>F</code> 贴合包围盒。",
        "<strong>深度图导入提示不可用？</strong> 当前环境缺少 OpenCV 运行库，将 OpenCV 的 <code>bin</code> 加入 PATH 后重试。",
        "<strong>LAS / E57 导入报错？</strong> 需安装 Open3D（源码编译 PyTorch ops 版本），见 README「环境要求」。",
        "<strong>导出指标是灰色或无反应？</strong> 导出指标只接受「结果」分组中的实体的选中状态，先在数据树选中一个结果实体。",
        "<strong>Console 看不到日志？</strong> 按 <code>Ctrl+`</code> 展开 Console 查看导入、推理与回退日志。",
    ]), "warn"))
    g.append(E.p("相关文档：<a href='../viewport-render/guide.html'>三维视口与渲染引擎 · 使用指南</a>（着色、布局、点大小、快捷键）；<a href='../app-shell/guide.html'>主界面工作台 · 使用指南</a>（Ribbon、Console、智能助手）。"))
    pages.append((f"modules/{SLUG}/guide.html", E.module_page(
        SLUG, "guide",
        "如何使用文件页签导入点云与深度图、查看数据树与属性面板、切换深度图伪彩 / 灰度并导出结果，含真实界面截图。",
        ["导入点云", "导入深度图", "伪彩显示", "数据树", "导出"],
        "\n".join(g))))
    return pages
