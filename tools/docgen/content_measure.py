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
                "extent_x/y/z · aabb_x/y/z · thickness · flatness · elapsed_ms"],
                methods=["+ add(key, value, unit, higherIsBetter)", "+ makeMetricsJson(...)"]),
            dict(name="MeasurePageController", stereotype="QObject（继承 AlgorithmPageController）", attrs=[
                "m_lastResult : AlgorithmResult"],
                methods=["+ exportReport()  // measure.report",
                          "+ onReport()  // 运行中拒绝；algoId 须为 measure.*",
                          "+ buildReportJson() : {algorithm_id, created_at, metrics}"]) ,
            dict(name="AlgorithmPageController", stereotype="«abstract»", attrs=[],
                methods=["+ activate()  // 切 Single 单视口", "+ setInputEntity(id)", "+ execute() / abort()", "+ onFinished(result)"]),
            dict(name="AlgoJobRunner", stereotype="QObject", attrs=[],
                methods=["+ start(algoId, inputId, secondaryId, params, backend, depthId)", "+ isRunning()", "+ cancel()"]),
            dict(name="MetricsContainer", stereotype="«common»", attrs=["解析 metrics_json 为键值序列"],
                methods=["+ fromMetricsJson(json) : MetricsContainer"]),
            dict(name="ReportFile", stereotype="«artifact» out/reports/", attrs=[
                "measure_<yyyyMMdd_hhmmss>.json", "{ algorithm_id, created_at, metrics / metrics_raw }"], methods=[]),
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
            ("msg", "mpc", "mpc", "paramSchema → 参数表单（chunk_points=250000）", "self"),
            ("msg", "user", "mpc", "选中点云输入，点击「测量推理」exec.measure", "async"),
            ("msg", "mpc", "runner", "start(algoId, inputId, secondaryId, params, backend, depthId)", "sync"),
            ("activate", "runner"),
            ("msg", "runner", "doc", "取输入点云快照 PointCloud", "sync"),
            ("msg", "doc", "runner", "PcdvPointBuffer", "reply"),
            ("msg", "runner", "dll", "pcdv_algo_execute(req, out)", "sync"),
            ("msg", "dll", "dll", "validateRequest → initOutput", "self"),
            ("frag_start", "alt", "[measure.dimensions]"),
            ("msg", "dll", "dll", "runDimensions：PCA 主轴 → OBB extent[3]、AABB[3]、厚度、平面度", "self"),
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
            ("msg", "mpc", "mpc", "校验：未在运行 ∧ lastResult.algoId 以 measure.* 开头", "self"),
            ("msg", "mpc", "fs", "写 out/reports/measure_<timestamp>.json（algorithm_id, created_at, metrics）", "async"),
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
            dict(id="dim", label="runDimensions：PCA 主轴定向<br/>extent_x/y/z · aabb_x/y/z · thickness · flatness"),
            dict(id="prim", label="runPrimitiveSeg：RANSAC 平面（max_planes / distance_threshold /<br/>min_inliers / iterations）+ 最小二乘球拟合<br/>planes · spheres · inlier_ratio"),
            dict(id="ok", label="执行成功？", kind="decision"),
            dict(id="met", label="追加 elapsed_ms → makeMetricsJson"),
            dict(id="ret", label="返回 PCDV_OK"), dict(id="err", label="freeOutput 并返回错误码"),
            dict(id="e", label="", kind="end"), dict(id="e2", label="", kind="end"),
            dict(id="rep", label="用户点击「导出报告」measure.report"),
            dict(id="chk", label="运行中？ / 最近结果是否为 measure.*？", kind="decision"),
            dict(id="deny", label="状态栏提示拒绝原因，不写文件"),
            dict(id="write", label="写 out/reports/measure_<yyyyMMdd_hhmmss>.json<br/>{algorithm_id, created_at, metrics / metrics_raw}"),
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
            ("chk", "deny", "是 / 非 measure 结果"), ("deny", "e4"),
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
            dict(id="blocked", label="导出被拒（运行中 / 非测量结果）"),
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
    b.append(E.p("点云测量模块由 <code>pcdv_measure.dll</code>（<code>measure.dimensions</code> 尺寸测量、<code>measure.primitive-seg</code> 基元分割）与 <code>MeasurePageController</code> 组成。两个算法均为纯 CPU 确定性几何算法，输出统一指标 JSON 与带标签 / 标量的结果点云，并支持一键导出测量 JSON 报告，作为 AOI 主软件可直接消费的量化结论。"))
    b.append(E.h2(1, "算法清单与参数"))
    b.append(E.table(
        ["算法 id", "名称", "参数（默认 / 范围）", "输出与指标"],
        [
            ["<code>measure.dimensions</code>", "尺寸测量（定向包围盒）", "chunk_points=250000（32768–1000000）", "PCA 主轴定向包围盒尺寸 <code>extent_x/y/z</code>、AABB 三向尺寸 <code>aabb_x/y/z</code>、<code>thickness</code>、<code>flatness</code>、<code>elapsed_ms</code>（单位 mm）"],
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
            ["<code>app/MeasurePageController.*</code>", "测量页签专属动作 <code>measure.report</code>：导出 JSON 报告；运行中拒绝；仅接受最近一次 <code>measure.*</code> 结果"],
            ["<code>app/AlgorithmPageController.*</code>", "激活时切 Single 单视口；结果入库、着色与指标展示；execute / abort 统一链路"],
            ["<code>common/MetricsContainer.*</code>", "解析 <code>metrics_json</code> 为键值记录，供面板与 CSV / 报告复用"],
        ],
    ))
    b.append(E.h2(3, "结果实体与报告契约"))
    b.append(E.table(
        ["项目", "约定"],
        [
            ["结果点云", "尺寸测量结果沿用输入点云（带指标）；基元分割结果逐点写入基元标签与残差标量，渲染对象自动套用 <code>Classify + Qualitative8</code>（当存在 labels），亦可用标量场 LUT 查看残差分布"],
            ["指标 JSON", "<code>algorithm_id / params / device{classic,cpu} / data{points_in,points_out,...} / metrics[]</code>；数值单位随单位字段（mm / count / ratio / ms）"],
            ["报告文件名", "<code>out/reports/measure_&lt;yyyyMMdd_hhmmss&gt;.json</code>（时间戳精确到秒，目录自动创建）"],
            ["报告内容", "<code>{ \"algorithm_id\": \"measure.*\", \"created_at\": \"...\", \"metrics\": ... }</code>；指标内容原样保留（字段 <code>metrics</code> 或 <code>metrics_raw</code>）"],
            ["导出前置条件", "当前没有运行中的任务，且最近一次结果为 <code>measure.*</code>；不满足时拒绝导出并提示原因"],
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
            ["<code>extent_x / y / z</code>", "PCA 主轴定向包围盒（OBB）三向尺寸", "mm", "适用于任意姿态的零件；三个值按主轴方向排列"],
            ["<code>aabb_x / y / z</code>", "世界坐标轴对齐包围盒（AABB）三向尺寸", "mm", "用于与 OBB 对照；零件倾斜时 AABB 会大于 OBB"],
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
            ["尺寸测量同时给 OBB 与 AABB", "OBB 反映零件真实几何尺寸，AABB 反映其在当前世界坐标系下的占地；两者对照可快速发现姿态问题"],
            ["基元分割只做平面 + 球（最小二乘）", "覆盖工业件最常见基元且完全确定性；柱面 / 锥面可在后续版本以新算法 id 扩展"],
            ["报告导出独立为 <code>measure.report</code> 而非自动保存", "用户决定哪些结果进入交付物；运行中拒绝避免导出半成品；校验 algoId 避免误导出其他方向结果"],
            ["两个算法均不依赖模型 / 后端", "测量与基元是基础几何能力，必须在任意环境可用；也在 gtest 与 selftest 中作为确定性冒烟路径"],
        ],
    ))
    b.append(E.callout("扩展点", E.p("新增测量算法（如圆柱拟合、高度差、孔位测量）时，在 <code>pcdv_measure.dll</code> 增加 <code>Algo*</code> 与 schema，注册到 <code>kAlgorithmsJson</code>、<code>pcdv_param_schema</code>、<code>pcdv_algo_execute</code> 与 <code>ModelRegistry::validAlgoIds()</code>；报告导出按 <code>measure.*</code> 前缀自动兼容。"), "ok"))
    pages.append((f"modules/{SLUG}/design.html", E.module_page(
        SLUG, "design",
        "pcdv_measure.dll 的尺寸测量与基元分割算法、统一的指标口径，以及测量页签的 JSON 报告导出设计。",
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
        "确认参数（单块点数，默认 250000），点击「测量推理」（<code>exec.measure</code>）。",
        "完成后结果实体进入数据树「结果」分组，右侧指标面板列出 extent / aabb / thickness / flatness。",
    ], "steps"))
    g.append(E.fig_shot(P, "12_measure_ready.png", "1", "点云测量页签就绪：算法选择尺寸测量、单视口、右侧参数与指标区"))
    g.append(E.fig_shot(P, "13_measure_result.png", "2", "尺寸测量执行完成：结果实体入树，指标面板显示三个定向尺寸、AABB、厚度与平面度"))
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
        "完成一次测量推理后，点击「导出报告」（<code>measure.report</code>）。",
        "平台校验当前没有运行中的任务，且最近一次结果为 <code>measure.*</code>；通过后写入 <code>out/reports/measure_&lt;yyyyMMdd_hhmmss&gt;.json</code>，状态栏提示报告路径。",
        "报告 JSON 示例：",
    ], "steps"))
    g.append(E.code("""{
  "algorithm_id": "measure.dimensions",
  "created_at": "2026-12-16T12:00:00",
  "metrics": {
    "algorithm_id": "measure.dimensions",
    "params": { "chunk_points": 250000 },
    "device": { "backend": "classic", "device": "cpu" },
    "data": { "points_in": 3000, "points_out": 3000 },
    "metrics": [
      { "key": "extent_x", "value": 100.0, "unit": "mm" },
      { "key": "extent_y", "value": 80.0, "unit": "mm" },
      { "key": "extent_z", "value": 60.0, "unit": "mm" }
    ]
  }
}"""))
    g.append(E.h2(5, "指标解读"))
    g.append(E.table(
        ["指标", "含义", "说明"],
        [
            ["extent_x / y / z", "PCA 主轴定向包围盒三向尺寸（mm）", "反映零件真实几何尺寸，不受摆放姿态影响"],
            ["aabb_x / y / z", "轴对齐包围盒三向尺寸（mm）", "世界坐标下的占地；与 extent 差异大说明零件倾斜"],
            ["thickness", "厚度（mm）", "沿最薄方向的范围估计"],
            ["flatness", "平面度比值", "越小越接近理想平面"],
            ["planes / spheres", "识别到的平面 / 球面数量", "受最大平面数与最小内点数约束"],
            ["inlier_ratio", "基元内点覆盖率", "越高说明数据越能由平面 / 球面模型解释"],
            ["elapsed_ms", "执行耗时（ms）", "用于比较参数与数据规模的影响"],
        ],
    ))
    g.append(E.callout("常见问题与注意事项", E.ul([
        "<strong>导出报告被拒绝？</strong> 两种原因：正在执行推理时不允许导出；最近一次结果不是 <code>measure.*</code> 算法（例如刚切到缺陷页签跑了别的算法）时也不允许。重新执行一次测量即可。",
        "<strong>报告目录不存在？</strong> 导出时自动创建 <code>out/reports/</code>；报告文件名为 <code>measure_&lt;yyyyMMdd_hhmmss&gt;.json</code>，同一秒内重复导出会覆盖同名文件。",
        "<strong>基元分割识别不到平面？</strong> 检查内点距离阈值是否小于点云噪声水平（默认 0.05 mm 对含噪数据偏严），或降低最小内点数；平面数上限为 8。",
        "<strong>OBB 与 AABB 差很多？</strong> 正常现象：立方体被旋转摆放时 AABB 会变大，判断零件真实尺寸应参考 extent_x/y/z。",
    ]), "warn"))
    pages.append((f"modules/{SLUG}/guide.html", E.module_page(
        SLUG, "guide",
        "如何使用点云测量页签：执行尺寸测量与基元分割、调整参数、解读指标并导出测量 JSON 报告，含真实截图。",
        ["尺寸测量", "基元分割", "JSON 报告", "OBB/AABB"],
        "\n".join(g))))
    return pages
