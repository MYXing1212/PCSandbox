# -*- coding: utf-8 -*-
"""模块 06：点云测量（measure）。"""

from . import engine as E

SLUG = "measure"
P = "../../"


def build():
    pages = []
    d_class = E.class_diagram(
        f"{SLUG}-class", "点云测量模块类图（pcdv_measure.dll 与测量页签）",
        classes=[
            dict(name="PcdvMeasurePlugin", stereotype="«module» pcdv_measure.dll", attrs=[
                "provider_id = \"pcdv.measure\"", "2 个算法：primitive-seg / dimensions"],
                methods=[
                    "+ pcdv_algo_abi_version() / pcdv_provider_id()",
                    "+ pcdv_list_algorithms() : JSON",
                    "+ pcdv_param_schema(algo_id) : JSON",
                    "+ pcdv_algo_execute(req, out) : PcdvStatus",
                    "+ pcdv_algo_free_output(out)",
                    "+ pcdv_provider_selftest(model_dir, report, cap)"]),
            dict(name="AlgoPrimitiveSeg", stereotype="«algorithm» classic", attrs=[
                "RANSAC 平面拟合（最多 max_planes）", "最小二乘球拟合", "逐点基元标签与残差"],
                methods=["+ runPrimitiveSeg(req, out, maxPlanes, distThr, minInliers, iters, chunk, pinfo) : PcdvStatus"]),
            dict(name="AlgoDimensions", stereotype="«algorithm» classic", attrs=[
                "PCA 主轴定向包围盒（OBB）", "AABB 三向尺寸", "厚度与平面度（比例）"],
                methods=["+ runDimensions(req, out, chunk, dinfo) : PcdvStatus"]),
            dict(name="PrimitiveInfo / DimensionInfo", stereotype="«struct»", attrs=[
                "PrimitiveInfo：planes, spheres, inlierRatio", "DimensionInfo：extent[3], aabb[3], thickness, flatness"],
                methods=[]),
            dict(name="MeasureMetricsBuilder", stereotype="«inline»", attrs=[
                "planes / spheres / inlier_ratio",
                "extent_x/y/z · aabb_x/y/z · thickness · flatness · elapsed_ms",
                "aabb_x/y/z_dev（名义尺寸公差偏差，启用 nominal_* 时）"],
                methods=["+ add(key, value, unit, higherIsBetter)", "+ makeMetricsJson(...)"]),
            dict(name="MeasurePageController", stereotype="QObject（继承 AlgorithmPageController）", attrs=[
                "m_document : SceneDocument*（继承）"],
                methods=["+ exportReport()  // measure.report 会话级汇总",
                          "+ onReport()  // 运行中拒绝；无 measure.* 结果时拒绝",
                          "+ buildReportJson() : {schema, created_at, input, results[]}"]) ,
            dict(name="AlgorithmPageController", stereotype="«abstract»", attrs=[],
                methods=["+ activate()  // 切 Single 单视口", "+ setInputEntity(id)", "+ execute() / abort()", "+ onFinished(result)"]),
            dict(name="AlgoJobRunner", stereotype="QObject", attrs=[],
                methods=["+ start(algoId, inputId, secondaryId, params, backend, depthId)", "+ isRunning()", "+ cancel()"]),
            dict(name="MetricsContainer", stereotype="«common»", attrs=["解析 metrics_json 为键值序列"],
                methods=["+ fromMetricsJson(json) : MetricsContainer"]),
            dict(name="ReportFile", stereotype="«artifact» out/reports/", attrs=[
                "measure_<yyyyMMdd_hhmmss>.json",
                "{ schema: pcdv.measure.report/2, created_at, input, algorithms_count, algorithm_ids, results[] }"], methods=[]),
        ],
        relations=[
            dict(a="PcdvMeasurePlugin", b="AlgoPrimitiveSeg", kind="dependency", label="分派"),
            dict(a="PcdvMeasurePlugin", b="AlgoDimensions", kind="dependency", label="分派"),
            dict(a="AlgoPrimitiveSeg", b="PrimitiveInfo / DimensionInfo", kind="dependency", label="返回统计"),
            dict(a="AlgoDimensions", b="PrimitiveInfo / DimensionInfo", kind="dependency"),
            dict(a="PcdvMeasurePlugin", b="MeasureMetricsBuilder", kind="dependency", label="构造指标与 JSON"),
            dict(a="MeasurePageController", b="AlgorithmPageController", kind="generalization"),
            dict(a="AlgorithmPageController", b="AlgoJobRunner", kind="association", m1="1", m2="1"),
            dict(a="MeasurePageController", b="ReportFile", kind="dependency", label="生成"),
            dict(a="MeasurePageController", b="MetricsContainer", kind="dependency", label="解析 / 透传 metrics"),
        ],
        notes=[dict(name="n1", text="测量结果同样以「结果实体」入库；\n结果对象带基元/平面标签，界面自动套用\nClassify + 定性色并以 ScalarLut 查看残差。", attach="MeasurePageController")],
    )
    d_seq = E.sequence_diagram(
        f"{SLUG}-seq", "尺寸测量执行与 JSON 报告导出时序",
        participants=[
            dict(id="user", label="用户", kind="actor"),
            dict(id="mpc", label="MeasurePageController", kind="object"),
            dict(id="runner", label="AlgoJobRunner（Worker）", kind="object"),
            dict(id="dll", label="pcdv_measure.dll", kind="component"),
            dict(id="doc", label="SceneDocument", kind="object"),
            dict(id="view", label="ViewportLayoutWidget", kind="boundary"),
            dict(id="panel", label="MetricsPanel", kind="boundary"),
            dict(id="fs", label="out/reports/*.json", kind="boundary"),
        ],
        steps=[
            ("msg", "user", "mpc", "进入测量页签（自动 Single 单视口），选择 measure.dimensions", "async"),
            ("activate", "mpc"),
            ("msg", "mpc", "mpc", "paramSchema → 参数表单（chunk_points / nominal_x,y,z / tol_plus,tol_minus）", "self"),
            ("msg", "user", "mpc", "选中点云输入，点击「测量推理」exec.measure", "async"),
            ("msg", "mpc", "runner", "start(algoId, inputId, secondaryId, params, backend, depthId)", "sync"),
            ("activate", "runner"),
            ("msg", "runner", "doc", "取输入点云快照 PointCloud", "sync"),
            ("msg", "doc", "runner", "PcdvPointBuffer", "reply"),
            ("msg", "runner", "dll", "pcdv_algo_execute(req, out)", "sync"),
            ("msg", "dll", "dll", "validateRequest → initOutput", "self"),
            ("frag_start", "alt", "[measure.dimensions]"),
            ("msg", "dll", "dll", "runDimensions：PCA 主轴 → OBB extent[3]、AABB[3]、厚度、平面度；按名义/公差追加 aabb_*_dev 与 pass", "self"),
            ("frag_else", "[measure.primitive-seg]"),
            ("msg", "dll", "dll", "runPrimitiveSeg：RANSAC 平面 × max_planes + 最小二乘球拟合", "self"),
            ("frag_end",),
            ("msg", "dll", "dll", "Extent/基元指标 + elapsed_ms → makeMetricsJson（classic / cpu）", "self"),
            ("msg", "dll", "runner", "outCloud（带 labels / 标量）+ metrics_json", "reply"),
            ("msg", "runner", "dll", "pcdv_algo_free_output(&out)", "sync"),
            ("deactivate", "runner"),
            ("msg", "runner", "mpc", "finished(AlgorithmResult)", "async"),
            ("msg", "mpc", "doc", "addResult(parentId, algoId, outCloud, metricsJson)", "sync"),
            ("msg", "doc", "mpc", "结果实体 id", "reply"),
            ("msg", "mpc", "view", "结果 RenderObject 放入当前单视口；带 labels 时 Classify + Qualitative8", "async"),
            ("msg", "mpc", "panel", "showResult(metricsJson, algoId, backend, false)", "async"),
            ("msg", "mpc", "user", "状态栏「推理完毕」", "reply"),
            ("msg", "user", "mpc", "点击「导出报告」measure.report", "async"),
            ("msg", "mpc", "mpc", "校验：未在运行 ∧ 场景存在 measure.* 结果（取最近测量结果所属输入）", "self"),
            ("msg", "mpc", "doc", "收集同一输入下全部 measure.* 结果，按算法保留最新一次", "sync"),
            ("msg", "mpc", "fs", "写 out/reports/measure_<timestamp>.json（schema=pcdv.measure.report/2，input / created_at / results[]）", "async"),
            ("msg", "mpc", "user", "状态栏提示报告路径", "reply"),
            ("deactivate", "mpc"),
        ],
    )
    d_act = E.activity_diagram(
        f"{SLUG}-activity", "测量算法执行与报告导出流程",
        nodes=[
            dict(id="s", label="", kind="start"),
            dict(id="val", label="validateRequest → initOutput"),
            dict(id="id", label="algorithm_id？", kind="decision"),
            dict(id="dim", label="runDimensions：PCA 主轴定向<br/>extent_x/y/z · aabb_x/y/z · thickness · flatness<br/>aabb_*_dev（nominal_* 与 tol_plus/tol_minus）"),
            dict(id="prim", label="runPrimitiveSeg：RANSAC 平面（max_planes / distance_threshold /<br/>min_inliers / iterations）+ 最小二乘球拟合<br/>planes · spheres · inlier_ratio"),
            dict(id="ok", label="执行成功？", kind="decision"),
            dict(id="met", label="追加 elapsed_ms → makeMetricsJson"),
            dict(id="ret", label="返回 PCDV_OK"), dict(id="err", label="freeOutput 并返回错误码"),
            dict(id="e", label="", kind="end"), dict(id="e2", label="", kind="end"),
            dict(id="rep", label="用户点击「导出报告」measure.report"),
            dict(id="chk", label="运行中？ / 场景中是否存在 measure.* 结果？", kind="decision"),
            dict(id="deny", label="状态栏提示拒绝原因，不写文件"),
            dict(id="write", label="收集同一输入下各 measure.* 最新结果<br/>写 out/reports/measure_<yyyyMMdd_hhmmss>.json<br/>{schema: \"pcdv.measure.report/2\", input, created_at, results[]}"),
            dict(id="tip", label="状态栏提示报告已导出"),
            dict(id="e3", label="", kind="end"), dict(id="e4", label="", kind="end"),
        ],
        edges=[
            ("s", "val"), ("val", "id"),
            ("id", "dim", "measure.dimensions"), ("id", "prim", "measure.primitive-seg"),
            ("dim", "ok"), ("prim", "ok"),
            ("ok", "met", "是"), ("ok", "err", "否"),
            ("met", "ret"), ("ret", "e"), ("err", "e2"),
            ("ret", "rep"), ("rep", "chk"),
            ("chk", "deny", "是 / 尚无测量结果"), ("deny", "e4"),
            ("chk", "write", "否：允许导出"), ("write", "tip"), ("tip", "e3"),
        ],
    )
    d_state = E.state_diagram(
        f"{SLUG}-state", "测量结果与报告状态图",
        states=[
            dict(id="s0", label="", kind="start"),
            dict(id="ready", label="就绪（单视口）"),
            dict(id="running", label="测量推理中"),
            dict(id="done", label="已出结果（尺寸 / 基元）"),
            dict(id="blocked", label="导出被拒（运行中 / 尚无测量结果）"),
            dict(id="exported", label="报告已导出"),
        ],
        transitions=[
            ("s0", "ready", "进入测量页签"),
            ("ready", "running", "exec.measure"),
            ("running", "done", "finished(PCDV_OK)"),
            ("done", "running", "切换算法 / 更换输入后重跑"),
            ("done", "blocked", "measure.report 校验失败"),
            ("blocked", "done", "等待下一次操作"),
            ("done", "exported", "measure.report 成功写出 JSON"),
            ("exported", "done", "继续查看 / 重跑"),
        ],
    )

    b = []
    b.append(E.p("点云测量模块由 <code>pcdv_measure.dll</code>（<code>measure.dimensions</code> 尺寸测量、<code>measure.primitive-seg</code> 基元分割）与 <code>MeasurePageController</code> 组成。两个算法均为纯 CPU 确定性几何算法，输出统一指标 JSON 与带标签 / 标量的结果点云；尺寸测量支持按图纸名义尺寸与上下偏差做公差判定（以 AABB 为口径，超差标红），并支持一键导出会话级测量 JSON 报告（尺寸 + 基元汇总），作为 AOI 主软件可直接消费的量化结论。"))
    b.append(E.h2(1, "算法清单与参数"))
    b.append(E.table(
        ["算法 id", "名称", "参数（默认 / 范围）", "输出与指标"],
        [
            ["<code>measure.dimensions</code>", "尺寸测量（定向包围盒 + 名义公差判定）", "nominal_x/y/z=0（0–100000 mm，0 表示该轴不启用）；tol_plus=0.5、tol_minus=0.5（0–10000 mm）；chunk_points=250000（32768–1000000）", "PCA 主轴定向包围盒尺寸 <code>extent_x/y/z</code>、AABB 三向尺寸 <code>aabb_x/y/z</code>、<code>thickness</code>、<code>flatness</code>、<code>elapsed_ms</code>；启用的名义轴追加偏差 <code>aabb_x/y/z_dev</code>（带 <code>pass</code> 判定，超差项标红）"],
            ["<code>measure.primitive-seg</code>", "基元分割（平面 / 球面）", "max_planes=3（1–8）；distance_threshold=0.05 mm（0.00001–100）；min_inliers=50（3–100000）；iterations=200（1–5000）；chunk_points=250000", "RANSAC 平面 + 最小二乘球拟合，逐点基元标签与残差；指标 <code>planes</code>、<code>spheres</code>、<code>inlier_ratio</code>、<code>elapsed_ms</code>"],
        ],
    ))
    b.append(E.h2(2, "职责与源码地图"))
    b.append(E.table(
        ["文件", "职责"],
        [
            ["<code>algorithms/pcdv_measure/MeasureProvider.cpp</code>", "7 个 C 导出；算法清单与 2 份参数 schema；<code>pcdv_algo_execute</code> 分派；构造指标并写入 <code>metrics_json</code>（backend=classic, device=cpu）"],
            ["<code>algorithms/pcdv_measure/AlgoDimensions.*</code>", "PCA 主轴定向、OBB 与 AABB 尺寸、厚度与平面度计算，返回 <code>DimensionInfo</code>"],
            ["<code>algorithms/pcdv_measure/AlgoPrimitiveSeg.*</code>", "RANSAC 平面循环提取（最多 max_planes）与最小二乘球拟合，输出逐点基元标签、残差与 <code>PrimitiveInfo</code>"],
            ["<code>app/MeasurePageController.*</code>", "测量页签专属动作 <code>measure.report</code>：会话级汇总导出（取最近一次测量结果所属输入，收集同一输入下各 <code>measure.*</code> 算法的最新结果，<code>schema=pcdv.measure.report/2</code>）；运行中或无测量结果时拒绝"],
            ["<code>app/AlgorithmPageController.*</code>", "激活时切 Single 单视口；结果入库、着色与指标展示；execute / abort 统一链路"],
            ["<code>common/MetricsContainer.*</code>", "解析 <code>metrics_json</code> 为键值记录，供面板与 CSV / 报告复用"],
        ],
    ))
    b.append(E.h2(3, "结果实体与报告契约"))
    b.append(E.table(
        ["项目", "约定"],
        [
            ["结果点云", "尺寸测量结果沿用输入点云（带指标）；基元分割结果逐点写入基元标签与残差标量，渲染对象自动套用 <code>Classify + Qualitative8</code>（当存在 labels），亦可用标量场 LUT 查看残差分布"],
            ["指标 JSON", "<code>algorithm_id / params / device{classic,cpu} / data{points_in,points_out,...} / metrics[]</code>；数值单位随单位字段（mm / count / ratio / ms）；尺寸测量的偏差指标元素带 <code>\"pass\": true/false</code> 三态判定"],
            ["报告文件名", "<code>out/reports/measure_&lt;yyyyMMdd_hhmmss&gt;.json</code>（时间戳精确到秒，目录自动创建）"],
            ["报告内容", "会话级汇总 <code>schema=\"pcdv.measure.report/2\"</code>：<code>created_at</code>（UTC ISO）、<code>input{entity_id,name}</code>、<code>algorithms_count</code>、<code>algorithm_ids[]</code>、<code>results[{algorithm_id, entity_id, entity_name, metrics}]</code>（按算法保留该输入下的最新一次结果）；另保留 <code>algorithm_id</code> / <code>metrics</code> 旧兼容字段（最近一次测量结果镜像）"],
            ["导出前置条件", "当前没有运行中的任务，且场景中至少存在一条 <code>measure.*</code> 结果；汇总范围为最近一次测量结果所属输入实体；不满足时状态栏提示“尚无测量结果：请先在测量页签执行一次测量推理”并拒绝导出"],
        ],
    ))
    b.append(E.h2(4, "静态结构：类图"))
    b.append(E.fig_diagram(P, d_class, "1", "点云测量模块类图（UML Class Diagram）", E.UML_LEGEND_CLASS))
    b.append(E.h2(5, "动态行为：执行与报告导出时序"))
    b.append(E.fig_diagram(P, d_seq, "2", "尺寸测量执行与 JSON 报告导出时序（UML Sequence Diagram）"))
    b.append(E.h2(6, "处理流程：算法执行与报告校验"))
    b.append(E.fig_diagram(P, d_act, "3", "测量算法执行与报告导出活动流程（UML Activity Diagram）"))
    b.append(E.h2(7, "交互与状态：结果与报告"))
    b.append(E.fig_diagram(P, d_state, "4", "测量结果与报告状态图（UML State Machine Diagram）"))
    b.append(E.h2(8, "指标口径"))
    b.append(E.table(
        ["指标", "定义", "单位", "说明"],
        [
            ["<code>extent_x / y / z</code>", "PCA 主轴定向包围盒（OBB）三向尺寸", "mm", "随点云主轴定向；薄板/折弯件主轴易偏转放大，仅作姿态相关参考，不作为外廓尺寸判读口径"],
            ["<code>aabb_x / y / z</code>", "世界坐标轴对齐包围盒（AABB）三向尺寸", "mm", "用于外廓尺寸判读，并与图纸名义尺寸/公差比对（见 <code>aabb_*_dev</code>）；零件倾斜时 AABB 会大于 OBB"],
            ["<code>aabb_x / y / z_dev</code>", "实测 AABB 与名义尺寸之差（实测 − nominal_*）", "mm", "仅对 <code>nominal_* &gt; 0</code> 的轴输出；<code>pass = −tol_minus ≤ dev ≤ +tol_plus</code>；超差时面板数值标红、结论显示“不合格”"],
            ["<code>thickness</code>", "点云厚度估计", "mm", "沿最薄主轴方向的范围 / 厚度估计"],
            ["<code>flatness</code>", "平面度（比值）", "ratio", "越低越平；用于快速判断表面平整程度"],
            ["<code>planes / spheres</code>", "识别出的平面 / 球面基元数量", "count", "受 max_planes 与 min_inliers 约束"],
            ["<code>inlier_ratio</code>", "被基元模型覆盖的内点比例", "ratio", "越高说明场景越能由平面 / 球面解释"],
            ["<code>elapsed_ms</code>", "执行耗时", "ms", "所有算法输出"],
        ],
    ))
    b.append(E.h2(9, "设计权衡"))
    b.append(E.table(
        ["决策", "理由"],
        [
            ["尺寸测量同时给 OBB 与 AABB，公差判定以 AABB 为准", "薄板/折弯件上 PCA 主轴会随点分布偏转导致 OBB 放大，AABB 与外廓图纸尺寸口径一致，因此名义尺寸/上下偏差比对使用 AABB（aabb_*_dev）；OBB 仅作姿态相关参考，面板固定展示 AABB/OBB 口径说明（metricDimHint）"],
            ["基元分割只做平面 + 球（最小二乘）", "覆盖工业件最常见基元且完全确定性；柱面 / 锥面可在后续版本以新算法 id 扩展"],
            ["报告导出独立为 <code>measure.report</code> 并做会话级汇总", "一次导出涵盖同一输入下全部 measure.* 算法的最新结果（尺寸 + 基元），作为完整交付物；运行中或无测量结果时拒绝避免半成品/空报告；保留旧兼容字段，旧读取方不受影响"],
            ["两个算法均不依赖模型 / 后端", "测量与基元是基础几何能力，必须在任意环境可用；也在 gtest 与 selftest 中作为确定性冒烟路径"],
        ],
    ))
    b.append(E.callout("扩展点", E.p("新增测量算法（如圆柱拟合、高度差、孔位测量）时，在 <code>pcdv_measure.dll</code> 增加 <code>Algo*</code> 与 schema，注册到 <code>kAlgorithmsJson</code>、<code>pcdv_param_schema</code>、<code>pcdv_algo_execute</code> 与 <code>ModelRegistry::validAlgoIds()</code>；报告导出按 <code>measure.*</code> 前缀自动兼容。"), "ok"))
    pages.append((f"modules/{SLUG}/design.html", E.module_page(
        SLUG, "design",
        "pcdv_measure.dll 的尺寸测量（含名义尺寸/公差判定）与基元分割算法、AABB/OBB 指标口径，以及测量页签的会话级 JSON 报告导出设计。",
        ["pcdv_measure", "尺寸测量", "基元分割", "JSON 报告", "MeasurePageController"],
        "\n".join(b))))

    # ------------------------------------------------------------------
    # 使用指南
    # ------------------------------------------------------------------
    g = []
    g.append(E.p("点云测量页签提供两个纯几何测量能力：<strong>尺寸测量</strong>输出定向包围盒尺寸、AABB 尺寸、厚度与平面度；<strong>基元分割</strong>用 RANSAC 平面与最小二乘球拟合输出逐点基元标签与残差。结果可一键导出 JSON 报告。"))
    g.append(E.h2(1, "进入页签与执行尺寸测量"))
    g.append(E.ol([
        "在「文件」页签导入点云（示例 <code>samples/cube_rgb.asc</code> 或 <code>samples/plane_defect.xyz</code>）。",
        "点击 Ribbon「点云测量」页签（数字键 <code>5</code>），平台自动切到单视口。",
        "在「算法选择」选择 <code>measure.dimensions</code>（尺寸测量），在数据树选中输入点云。",
        "确认参数：单块点数默认 250000；需要公差判定时填写图纸名义长度 X/Y/Z（单位 mm，0 表示该轴不启用）与上/下偏差 tol_plus / tol_minus（默认 0.5 mm），点击「测量推理」（<code>exec.measure</code>）。",
        "完成后结果实体进入数据树「结果」分组，右侧指标面板列出 extent / aabb / thickness / flatness；启用了名义尺寸的轴追加 <code>aabb_*_dev</code> 偏差指标：在 <code>−tol_minus ≤ dev ≤ +tol_plus</code> 内为合格，超差项数值标红、偏差行显示“超差”且结论徽标变为“不合格”；面板同时固定展示 AABB/OBB 口径说明。",
    ], "steps"))
    g.append(E.fig_shot(P, "12_measure_ready.png", "1", "点云测量页签就绪：算法选择尺寸测量、单视口、右侧参数与指标区"))
    g.append(E.fig_shot(P, "13_measure_result.png", "2", "尺寸测量执行完成：结果实体入树，指标面板显示 OBB/AABB 尺寸、厚度与平面度，并固定展示 AABB/OBB 口径说明"))
    g.append(E.h2(2, "基元分割"))
    g.append(E.ol([
        "在「算法选择」切换到 <code>measure.primitive-seg</code>（基元分割：平面 / 球面）。",
        "在右侧参数表单设置最大平面数（默认 3）、内点距离阈值（默认 0.05 mm）、最小内点数（默认 50）、RANSAC 迭代次数（默认 200）。",
        "点击「测量推理」执行。结果点云按基元标签着色（平面 / 球面 / 未归属），并可切换着色为标量场查看逐点残差。",
        "指标面板显示识别到的平面数、球面数与内点覆盖率 <code>inlier_ratio</code>。",
    ], "steps"))
    g.append(E.fig_shot(P, "14_measure_primitive.png", "3", "基元分割执行结果：逐点基元标签着色与指标面板"))
    g.append(E.h2(3, "参数说明"))
    g.append(E.table(
        ["算法", "参数", "默认 / 范围", "作用"],
        [
            ["尺寸测量", "名义长度 nominal_x / nominal_y / nominal_z", "0（0–100000 mm）", "图纸名义外廓尺寸；0 表示该轴不启用公差判定，非零时与 AABB 实测值比对"],
            ["尺寸测量", "上偏差 tol_plus / 下偏差 tol_minus", "0.5 / 0.5（0–10000 mm）", "合格条件：−tol_minus ≤ 实测 AABB − 名义尺寸 ≤ +tol_plus；超差项标红、结论显示“不合格”"],
            ["尺寸测量", "单块点数 chunk_points", "250000（32768–1000000）", "分块大小（本算法计算量小，通常无需调整）"],
            ["基元分割", "最大平面数 max_planes", "3（1–8）", "最多提取多少个 RANSAC 平面"],
            ["基元分割", "内点距离阈值 distance_threshold", "0.05 mm（0.00001–100）", "点到平面的距离小于该值判为内点；噪声大时适当放宽"],
            ["基元分割", "最小内点数 min_inliers", "50（3–100000）", "少于该内点数的平面被丢弃，抑制误检平面"],
            ["基元分割", "RANSAC 迭代次数 iterations", "200（1–5000）", "越大越稳定但越慢"],
            ["基元分割", "单块点数 chunk_points", "250000", "分块大小"],
        ],
    ))
    g.append(E.h2(4, "导出测量报告"))
    g.append(E.ol([
        "完成一次或多次测量推理后，点击「导出报告」（<code>measure.report</code>）。",
        "平台校验当前没有运行中的任务且场景中存在 <code>measure.*</code> 结果；通过后以最近一次测量结果所属输入点云为范围，收集同一输入下各 <code>measure.*</code> 算法的最新结果（如尺寸测量 + 基元分割），写入 <code>out/reports/measure_&lt;yyyyMMdd_hhmmss&gt;.json</code>，状态栏提示报告路径与结果个数。",
        "报告为会话级汇总 JSON，示例：",
    ], "steps"))
    g.append(E.code("""{
  "schema": "pcdv.measure.report/2",
  "created_at": "2026-12-17T03:17:03Z",
  "input": { "entity_id": "pc_0003", "name": "sheet_bracket.ply" },
  "algorithms_count": 2,
  "algorithm_ids": ["measure.dimensions", "measure.primitive-seg"],
  "results": [
    {
      "algorithm_id": "measure.dimensions",
      "entity_id": "res_0007",
      "entity_name": "sheet_bracket.ply · measure.dimensions",
      "metrics": {
        "algorithm_id": "measure.dimensions",
        "params": { "nominal_x": 160.0, "nominal_y": 92.0, "nominal_z": 37.0,
                    "tol_plus": 0.5, "tol_minus": 0.5, "chunk_points": 250000 },
        "device": { "backend": "classic", "device": "cpu" },
        "metrics": [
          { "key": "aabb_x", "value": 160.143, "unit": "mm" },
          { "key": "aabb_x_dev", "value": 0.143, "unit": "mm", "pass": true }
        ]
      }
    },
    {
      "algorithm_id": "measure.primitive-seg",
      "entity_id": "res_0009",
      "entity_name": "sheet_bracket.ply · measure.primitive-seg",
      "metrics": {
        "algorithm_id": "measure.primitive-seg",
        "device": { "backend": "classic", "device": "cpu" },
        "metrics": [ { "key": "planes", "value": 3, "unit": "count" } ]
      }
    }
  ],
  "algorithm_id": "measure.primitive-seg",
  "metrics": {
    "algorithm_id": "measure.primitive-seg",
    "device": { "backend": "classic", "device": "cpu" },
    "metrics": [ { "key": "planes", "value": 3, "unit": "count" } ]
  }
}"""))
    g.append(E.h2(5, "指标解读"))
    g.append(E.table(
        ["指标", "含义", "说明"],
        [
            ["extent_x / y / z", "PCA 主轴定向包围盒三向尺寸（mm）", "随点云主轴定向；薄板/折弯件易被主轴偏转放大，仅作姿态相关参考"],
            ["aabb_x / y / z", "轴对齐包围盒三向尺寸（mm）", "用于外廓尺寸判读，并与名义尺寸/公差比对；零件倾斜时 AABB 会大于 OBB"],
            ["aabb_x/y/z_dev", "实测 AABB − 名义尺寸（mm）", "仅对启用的 nominal_* 轴输出；在 ±公差内为合格，超差数值标红且结论显示不合格"],
            ["thickness", "厚度（mm）", "沿最薄方向的范围估计"],
            ["flatness", "平面度比值", "越小越接近理想平面"],
            ["planes / spheres", "识别到的平面 / 球面数量", "受最大平面数与最小内点数约束"],
            ["inlier_ratio", "基元内点覆盖率", "越高说明数据越能由平面 / 球面模型解释"],
            ["elapsed_ms", "执行耗时（ms）", "用于比较参数与数据规模的影响"],
        ],
    ))
    g.append(E.callout("常见问题与注意事项", E.ul([
        "<strong>导出报告被拒绝？</strong> 两种原因：正在执行推理时不允许导出；场景中还没有任何 <code>measure.*</code> 测量结果（状态栏提示“尚无测量结果：请先在测量页签执行一次测量推理”）。先完成一次尺寸或基元推理再导出即可。",
        "<strong>报告目录不存在？</strong> 导出时自动创建 <code>out/reports/</code>；报告文件名为 <code>measure_&lt;yyyyMMdd_hhmmss&gt;.json</code>，同一秒内重复导出会覆盖同名文件。",
        "<strong>基元分割识别不到平面？</strong> 检查内点距离阈值是否小于点云噪声水平（默认 0.05 mm 对含噪数据偏严），或降低最小内点数；平面数上限为 8。",
        "<strong>OBB 与 AABB 差很多？</strong> 正常现象：OBB 随点云 PCA 主轴定向，薄板/折弯件主轴偏转会被放大，仅作姿态相关参考；AABB 与外廓图纸口径一致，判读尺寸与公差请以 <code>aabb_x/y/z</code> 及 <code>aabb_*_dev</code> 为准。",
        "<strong>结果为什么显示“不合格”或数值变红？</strong> 启用了名义尺寸的轴按 <code>−tol_minus ≤ aabb_*_dev ≤ +tol_plus</code> 判定；调整 <code>nominal_*</code> 与 <code>tol_plus</code> / <code>tol_minus</code> 后重新推理即可刷新判定。",
    ]), "warn"))
    pages.append((f"modules/{SLUG}/guide.html", E.module_page(
        SLUG, "guide",
        "如何使用点云测量页签：执行尺寸测量（含名义尺寸与公差判定）与基元分割、调整参数、解读指标并导出会话级测量 JSON 报告，含真实截图。",
        ["尺寸测量", "基元分割", "JSON 报告", "OBB/AABB"],
        "\n".join(g))))
    return pages
