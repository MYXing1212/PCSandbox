# -*- coding: utf-8 -*-
"""模块 04：点云配准（register）。"""

from . import engine as E

SLUG = "register"
P = "../../"


def build():
    pages = []
    d_class = E.class_diagram(
        f"{SLUG}-class", "配准模块类图（pcdv_register.dll 与配准页签）",
        classes=[
            dict(name="PcdvRegisterPlugin", stereotype="«module» pcdv_register.dll", attrs=[
                "provider_id = \"pcdv.register\"", "kAlgorithmsJson（3 个算法）"],
                methods=[
                    "+ pcdv_algo_abi_version() / pcdv_provider_id()",
                    "+ pcdv_list_algorithms() : JSON",
                    "+ pcdv_param_schema(algo_id) : JSON",
                    "+ pcdv_algo_execute(req, out) : PcdvStatus",
                    "+ pcdv_algo_free_output(out)",
                    "+ pcdv_provider_selftest(model_dir, report, cap)"]),
            dict(name="AlgoGeoTransformer", stereotype="«algorithm» DL", attrs=[
                "PointNet 6DoF 回归 + ICP 精配", "model_dir = register.geotrans-icp"],
                methods=["+ runGeoTransformer(req, out, maxIter, tol, voxelCm, info) : PcdvStatus"]),
            dict(name="AlgoIcp", stereotype="«algorithm» classic", attrs=["point-to-point ICP 刚体配准"],
                methods=["+ runIcp(req, out, maxIter, tol) : PcdvStatus"]),
            dict(name="AlgoQualityEval", stereotype="«algorithm» classic", attrs=[
                "重叠率 overlap", "内点 RMSE inlier_rmse", "质量分 quality_score = overlap · exp(-rmse/thr)"],
                methods=["+ runQualityEval(req, out, maxIter, tol, inlierDist, qinfo) : PcdvStatus"]),
            dict(name="RegisterPreprocess", stereotype="«namespace»", attrs=[
                "体素降采样与归一化", "读取 models/register/voxel.json（voxel_size_cm = 2.5）"],
                methods=["+ voxelDownsample(cloud, voxelCm)", "+ normalizeToVoxel(cloud, voxelCm, hint)"]),
            dict(name="RegistrationMetrics", stereotype="«namespace»", attrs=[
                "rmse / rre / rte / overlap / elapsed_ms"],
                methods=["+ computeRegisterMetrics(src, tgt, transform, gt, thr) : MetricsResult"]),
            dict(name="RegisterPageController", stereotype="QObject（继承 AlgorithmPageController）", attrs=[
                "m_lastResult : AlgorithmResult", "m_sourceId / m_targetId"],
                methods=["+ onSource()  // register.source", "+ onTarget()  // register.target",
                          "+ onCompare()  // compare.register → Split", "+ setOverlay()  // overlay.register",
                          "+ exportTransform()  // transform.export", "+ checkScaleConsistency()  // 扩展点"]),
            dict(name="AlgorithmPageController", stereotype="«abstract»", attrs=[],
                methods=["+ activate() / setInputEntity(id)", "+ setSecondaryEntity(id)", "+ execute() / abort()", "+ onFinished(result)"]),
            dict(name="AlgoJobRunner", stereotype="QObject", attrs=["m_inputId / m_secondaryId"],
                methods=["+ start(algoId, inputId, secondaryId, params, backend, depthId)", "+ cancel()"]),
            dict(name="InferenceManager", stereotype="«inference»", attrs=[],
                methods=["+ loadSotaBackend(modelDir, preferred)", "+ status() / infer()"]),
        ],
        relations=[
            dict(a="PcdvRegisterPlugin", b="AlgoGeoTransformer", kind="dependency", label="分派"),
            dict(a="PcdvRegisterPlugin", b="AlgoIcp", kind="dependency", label="分派 / 回退"),
            dict(a="PcdvRegisterPlugin", b="AlgoQualityEval", kind="dependency"),
            dict(a="PcdvRegisterPlugin", b="RegistrationMetrics", kind="dependency"),
            dict(a="AlgoGeoTransformer", b="RegisterPreprocess", kind="dependency"),
            dict(a="AlgoGeoTransformer", b="InferenceManager", kind="association", label="加载网络 / 推理"),
            dict(a="AlgoIcp", b="RegistrationMetrics", kind="dependency"),
            dict(a="RegisterPageController", b="AlgorithmPageController", kind="generalization"),
            dict(a="AlgorithmPageController", b="AlgoJobRunner", kind="association", m1="1", m2="1"),
            dict(a="AlgoJobRunner", b="PcdvRegisterPlugin", kind="dependency", label="via ProviderRegistry"),
        ],
        notes=[dict(name="n1", text="配准契约：input = 源点云（待变换），secondary = 目标点云；\nsecondary.scalar 前 16 个浮点可携带 GT 变换矩阵，\n用于计算 rre / rte。", attach="PcdvRegisterPlugin")],
    )
    d_seq = E.sequence_diagram(
        f"{SLUG}-seq", "指定源/目标并执行 GeoTransformer+ICP 的时序",
        participants=[
            dict(id="user", label="用户", kind="actor"),
            dict(id="rpc", label="RegisterPageController", kind="object"),
            dict(id="runner", label="AlgoJobRunner（Worker）", kind="object"),
            dict(id="dll", label="pcdv_register.dll", kind="component"),
            dict(id="inf", label="InferenceManager / ModelRegistry", kind="object"),
            dict(id="doc", label="SceneDocument", kind="object"),
            dict(id="view", label="ViewportLayoutWidget", kind="boundary"),
            dict(id="panel", label="MetricsPanel", kind="boundary"),
        ],
        steps=[
            ("msg", "user", "rpc", "切到「点云配准」页签（Split 双视口）", "async"),
            ("msg", "user", "rpc", "选中目标点云 → 点击「指定目标」register.target", "async"),
            ("activate", "rpc"),
            ("msg", "rpc", "rpc", "setSecondaryEntity(targetId)；次视口显示目标", "self"),
            ("msg", "user", "rpc", "选中源点云 → 点击「指定源」register.source", "async"),
            ("msg", "rpc", "rpc", "setInputEntity(sourceId)；主视口显示源", "self"),
            ("msg", "user", "rpc", "选择 register.geotrans-icp，点击「配准推理」", "async"),
            ("msg", "rpc", "runner", "start(algoId, sourceId, targetId, params{max_iter,tolerance,voxel_cm}, backend)", "sync"),
            ("activate", "runner"),
            ("msg", "runner", "doc", "分别查找源 / 目标点云实体快照", "sync"),
            ("msg", "doc", "runner", "PointCloud × 2", "reply"),
            ("msg", "runner", "dll", "pcdv_algo_execute(req, out)", "sync"),
            ("msg", "dll", "dll", "validateRequest（校验 needs_secondary）→ ensureModelsScanned", "self"),
            ("frag_start", "alt", "[模型与后端就绪]"),
            ("msg", "dll", "inf", "runGeoTransformer：体素降采样 2.5cm → PointNet 回归 6DoF → ICP 精配", "sync"),
            ("msg", "inf", "dll", "初始变换 / 实际 backend", "reply"),
            ("frag_else", "[NO_MODEL / BACKEND_UNAVAILABLE]"),
            ("msg", "dll", "dll", "回退 runIcp(max_iter, tolerance)；log_text「已回退 ICP 基线」", "self"),
            ("frag_end",),
            ("msg", "dll", "dll", "computeRegisterMetrics：rmse / rre / rte / overlap + elapsed_ms", "self"),
            ("msg", "dll", "runner", "transform[16] + outCloud + metrics_json", "reply"),
            ("msg", "runner", "dll", "pcdv_algo_free_output(&out)", "sync"),
            ("deactivate", "runner"),
            ("msg", "runner", "rpc", "finished(AlgorithmResult)", "async"),
            ("msg", "rpc", "doc", "addResult(sourceId, algoId, outCloud, metricsJson)", "sync"),
            ("msg", "rpc", "view", "结果 RenderObject → 双视口右侧；overlay.register 叠加变换", "async"),
            ("msg", "rpc", "panel", "showResult：rmse / rre / rte / overlap 与结论", "async"),
            ("msg", "user", "rpc", "overlay.register / transform.export / compare.register / eval.register", "async"),
            ("msg", "rpc", "user", "叠加显示 / 写出 transform_row_major JSON / 双视口对比", "reply"),
            ("deactivate", "rpc"),
        ],
    )
    d_act = E.activity_diagram(
        f"{SLUG}-activity", "配准执行与质量评估流程",
        nodes=[
            dict(id="s", label="", kind="start"),
            dict(id="val", label="validateRequest：源点云、目标点云、needs_secondary 校验"),
            dict(id="geo", label="algorithm_id = register.geotrans-icp？", kind="decision"),
            dict(id="rungeo", label="runGeoTransformer<br/>RegisterPreprocess 体素降采样（models/register/voxel.json）<br/>→ 网络 6DoF 回归 → ICP 精配"),
            dict(id="ok", label="DL 成功？", kind="decision"),
            dict(id="icp", label="runIcp(max_iter, tolerance)<br/>point-to-point ICP"),
            dict(id="fb", label="释放输出，写 log_text<br/>「模型/后端不可用，已回退 ICP 基线」"),
            dict(id="qual", label="algorithm_id = register.quality-eval？", kind="decision"),
            dict(id="qe", label="runQualityEval(max_iter, tolerance, inlier_dist)<br/>overlap · inlier_rmse · quality_score"),
            dict(id="metrics", label="computeRegisterMetrics<br/>rmse / rre / rte / overlap + elapsed_ms"),
            dict(id="ret", label="metrics_json + transform[16] 返回"),
            dict(id="e", label="", kind="end"),
        ],
        edges=[
            ("s", "val"), ("val", "geo"),
            ("geo", "rungeo", "是"), ("geo", "icp", "否（register.icp）"),
            ("geo", "qual", "register.quality-eval"),
            ("rungeo", "ok"), ("ok", "metrics", "是"), ("ok", "fb", "否"),
            ("fb", "icp"), ("icp", "metrics"), ("qual", "qe"), ("qe", "metrics"),
            ("metrics", "ret"), ("ret", "e"),
        ],
    )
    d_state = E.state_diagram(
        f"{SLUG}-state", "配准页签工作流状态图",
        states=[
            dict(id="s0", label="", kind="start"),
            dict(id="empty", label="等待输入（无源 / 目标）"),
            dict(id="half", label="仅指定一侧（源或目标）"),
            dict(id="ready", label="源 + 目标就绪（Split）"),
            dict(id="running", label="配准推理中"),
            dict(id="done", label="已出结果（变换 + 指标）"),
            dict(id="aborted", label="已中止"),
        ],
        transitions=[
            ("s0", "empty", "进入配准页签"),
            ("empty", "half", "指定目标 / 指定源"),
            ("half", "ready", "补齐另一侧"),
            ("half", "half", "重新指定目标（选中实体会重置主输入）"),
            ("ready", "running", "exec.register"),
            ("running", "done", "finished(PCDV_OK)"),
            ("running", "aborted", "Esc / abort.register"),
            ("aborted", "ready", "状态复位"),
            ("done", "ready", "更换源 / 目标后重跑"),
        ],
    )

    b = []
    b.append(E.p("点云配准模块由 <code>pcdv_register.dll</code>（3 个算法：深度配准网络 + ICP 精配、ICP 基线、质量评估）与 <code>RegisterPageController</code> 组成。页签采用双视口：主输入为待变换的<strong>源点云</strong>，次级输入为<strong>目标点云</strong>；执行结果既包含对齐后的点云与 4×4 变换矩阵，也包含重叠率、RMSE、旋转 / 平移误差与综合质量分。"))
    b.append(E.h2(1, "设计目标与算法清单"))
    b.append(E.table(
        ["算法 id", "名称", "类型", "参数（默认 / 范围）", "说明 / 回退"],
        [
            ["<code>register.geotrans-icp</code>", "深度配准网络 + ICP 精配", "DL", "max_iter=30（1–200）；tolerance=1e-4（1e-8–1.0）；voxel_cm=2.5（0.1–50）", "PointNet 回归 6DoF 初值，再用 ICP 精配；模型或后端不可用回退 <strong>register.icp</strong> 并在 log_text 明示"],
            ["<code>register.icp</code>", "ICP 精配（point-to-point）", "经典", "max_iter=50（1–500）；tolerance=1e-4（1e-8–1.0）", "纯 CPU 确定性刚体配准基线"],
            ["<code>register.quality-eval</code>", "配准质量评估", "经典", "max_iter=50；tolerance=1e-4；inlier_dist=5.0 mm（0.01–1000）", "ICP 对齐后按重叠率与内点 RMSE 计算综合质量分 <code>overlap·exp(-rmse/thr)</code>"],
        ],
    ))
    b.append(E.h2(2, "职责与源码地图"))
    b.append(E.table(
        ["文件", "职责"],
        [
            ["<code>algorithms/pcdv_register/RegisterProvider.cpp</code>", "7 个 C 导出；3 个算法元信息与参数 schema；<code>pcdv_algo_execute</code> 分派（Geo → 回退 ICP；ICP；QualityEval）；指标与 log_text 汇总"],
            ["<code>algorithms/pcdv_register/AlgoGeoTransformer.*</code>", "体素降采样、网络 6DoF 回归初值、ICP 精配迭代；返回实际 backend / device"],
            ["<code>algorithms/pcdv_register/AlgoIcp.*</code>", "point-to-point ICP：最近邻对应、SVD 求刚体变换、收敛判据（max_iter / tolerance）"],
            ["<code>algorithms/pcdv_register/AlgoQualityEval.*</code>", "内点判定、重叠率、内点 RMSE、综合质量分"],
            ["<code>algorithms/pcdv_register/RegisterPreprocess.*</code>", "体素降采样与尺度归一到训练口径（读取 <code>models/register/voxel.json</code>）"],
            ["<code>algorithms/pcdv_register/RegistrationMetrics.*</code>", "rmse、rre（旋转相对误差）、rte（平移相对误差）、overlap"],
            ["<code>app/RegisterPageController.*</code>", "<code>register.target / register.source</code> 指定目标 / 源；<code>compare.register</code> 切 Split；<code>overlay.register</code> 切换结果叠加；<code>transform.export</code> 导出变换 JSON；<code>checkScaleConsistency</code> 尺度一致性扩展点"],
            ["<code>app/AlgorithmPageController.*</code>", "执行校验 <code>needsSecondary</code>；<code>AlgoJobRunner::start</code> 携带 secondaryId；结果入场景与指标展示"],
        ],
    ))
    b.append(E.h2(3, "数据契约：源、目标与变换"))
    b.append(E.table(
        ["项目", "约定"],
        [
            ["主输入 <code>input</code>", "源点云（待变换到目标坐标系）；由数据树选中实体后经 <code>setInputEntity</code> 指定"],
            ["次级输入 <code>secondary</code>", "目标点云；由选中实体后点击「指定目标」<code>setSecondaryEntity</code> 指定；配准算法 <code>needs_secondary = true</code> 时缺失会被校验拒绝"],
            ["真值变换（可选）", "<code>secondary.scalar</code> 前 16 个浮点按行主序携带 GT 4×4 矩阵，用于计算 rre / rte"],
            ["输出变换", "<code>PcdvAlgoOutput.transform[16]</code> 行主序 4×4 刚体变换；源点云经该变换对齐到目标坐标系"],
            ["变换导出 JSON", "<code>{ \"algorithm_id\": \"register.*\", \"transform_row_major\": [16 个浮点数] }</code>，仅当最近结果为 <code>register.*</code> 时允许导出"],
            ["前端显示顺序", "主视口（左）显示源点云或其结果；结果对象在 Split 布局下放入 <code>viewports[1]</code>（右）"],
        ],
    ))
    b.append(E.callout("为什么必须「先指定目标、后指定源」", E.p("在数据树中选中任意实体都会触发 <code>MainWindow::onEntitySelected</code>，它调用当前页签控制器的 <code>setInputEntity(id)</code>——也就是说「选中」会更新源输入。因此推荐顺序是：<strong>①选中目标点云 → 点击「指定目标」；②选中源点云 → 点击「指定源」</strong>。如果最后才指定目标，必须在指定目标后重新选中源点云。截图采集脚本也遵守这一顺序。"), "warn"))
    b.append(E.h2(4, "静态结构：类图"))
    b.append(E.fig_diagram(P, d_class, "1", "配准模块类图（UML Class Diagram）", E.UML_LEGEND_CLASS))
    b.append(E.h2(5, "动态行为：指定输入与执行时序"))
    b.append(E.fig_diagram(P, d_seq, "2", "指定源 / 目标并执行 GeoTransformer+ICP 时序（UML Sequence Diagram）"))
    b.append(E.h2(6, "处理流程：执行、回退与质量评估"))
    b.append(E.fig_diagram(P, d_act, "3", "配准执行与质量评估活动流程（UML Activity Diagram）"))
    b.append(E.h2(7, "交互与状态：配准页签工作流"))
    b.append(E.fig_diagram(P, d_state, "4", "配准页签工作流状态图（UML State Machine Diagram）"))
    b.append(E.h2(8, "指标口径"))
    b.append(E.table(
        ["指标", "定义", "方向", "说明"],
        [
            ["<code>rmse</code>", "配准后源点云到目标点云的最近邻均方根距离（mm）", "越低越好", "对应内点 / 全体点，取决于算法实现"],
            ["<code>rre</code>", "旋转相对误差（度）", "越低越好", "需要 GT 变换；无 GT 时不可计算或记为 0，界面标注仅自评估"],
            ["<code>rte</code>", "平移相对误差（mm）", "越低越好", "需要 GT 变换"],
            ["<code>overlap</code>", "重叠率：配准后源点在目标邻域内的比例", "越高越好", "阈值默认 5 mm，可由算法参数影响"],
            ["<code>quality_score</code>", "<code>overlap · exp(-rmse / thr)</code>", "越高越好", "仅 <code>register.quality-eval</code> 输出，综合重叠率与残差"],
            ["<code>inlier_rmse</code>", "内点 RMSE（内点距离阈值 inlier_dist 内）", "越低越好", "仅质量评估输出"],
            ["<code>elapsed_ms</code>", "执行耗时", "越低越好", "所有算法输出"],
        ],
    ))
    b.append(E.h2(9, "尺度一致性与扩展点"))
    b.append(E.ul([
        "<code>models/register/voxel.json</code> 提供 GeoTransformer 训练体素尺度 <code>voxel_size_cm = 2.5</code>（3DMatch 数据集）；<code>RegisterPreprocess</code> 在推理侧按同一文件归一并提示用户，不静默出错。",
        "<code>RegisterPageController::checkScaleConsistency</code> 为尺度一致性扩展点：后续可在执行前比较当前点云包围盒尺度与训练体素尺度并给出警告。",
        "新增配准算法时：在 <code>pcdv_register.dll</code> 增加 <code>Algo*</code> 类、在 <code>kAlgorithmsJson</code> 与 <code>pcdv_param_schema</code> 注册、在 <code>pcdv_algo_execute</code> 分派，并同步更新 <code>ModelRegistry::validAlgoIds()</code>；控制器无需改动。",
    ]))
    b.append(E.callout("回退语义", E.p("<code>register.icp</code> 是显式经典基线，用户主动选择它<strong>不算降级</strong>；只有 <code>register.geotrans-icp</code> 在模型 / 后端不可用时落入 ICP 才标记为回退并把说明写入 <code>log_text</code>、在指标中记录 <code>backend = classic</code>。"), ""))
    pages.append((f"modules/{SLUG}/design.html", E.module_page(
        SLUG, "design",
        "pcdv_register.dll 的 3 个配准算法、源 / 目标数据契约、回退链、变换导出与配准页签控制器的设计。",
        ["pcdv_register", "GeoTransformer+ICP", "ICP", "质量评估", "RegisterPageController", "transform.export"],
        "\n".join(b))))

    # ------------------------------------------------------------------
    # 使用指南
    # ------------------------------------------------------------------
    g = []
    g.append(E.p("点云配准页签把一份源点云对齐到目标点云：指定源与目标、选择配准算法与参数、执行推理，然后在双视口中检查对齐效果，读取重叠率 / RMSE 等指标，并按需导出 4×4 变换矩阵或切换叠加显示。"))
    g.append(E.h2(1, "准备数据与进入页签"))
    g.append(E.ol([
        "在「文件」页签导入至少两份点云。示例流程：先导入 <code>samples/cube_rgb.asc</code>（3000 点），再导入 <code>samples/plane_defect.xyz</code>（2000 点）。",
        "点击 Ribbon「点云配准」页签（数字键 <code>3</code>），平台自动切换到左右双视口。",
        "在「算法选择」选择 <code>register.geotrans-icp</code>（或 <code>register.icp</code>、<code>register.quality-eval</code>），并确认推理后端。",
    ], "steps"))
    g.append(E.h2(2, "指定目标与源（关键操作顺序）"))
    g.append(E.ol([
        "<strong>先选目标</strong>：在数据树中选中目标点云（示例为 <code>plane_defect.xyz</code>），点击「数据准备」面板的<strong>指定目标</strong>。",
        "<strong>再选源</strong>：在数据树中选中源点云（示例为 <code>cube_rgb.asc</code>），点击<strong>指定源</strong>。",
        "此时源与目标都已就绪：主视口显示源点云，次视口显示目标点云。记住：在数据树中<strong>选中实体本身会更新源输入</strong>，因此顺序必须是「目标 → 源」；若中途改变了选中，重新点一次「指定目标 / 指定源」即可。",
    ], "steps"))
    g.append(E.fig_shot(P, "08_register_ready.png", "1", "配准页签就绪状态：算法 register.geotrans-icp、双视口、指定目标与指定源面板"))
    g.append(E.h2(3, "参数与算法"))
    g.append(E.table(
        ["算法", "参数", "默认 / 范围", "说明"],
        [
            ["GeoTransformer+ICP", "ICP 迭代上限 max_iter", "30（1–200）", "ICP 精配阶段迭代上限"],
            ["GeoTransformer+ICP", "收敛容差 tolerance", "1e-4（1e-8–1.0）", "相邻迭代变换增量低于该值视为收敛"],
            ["GeoTransformer+ICP", "体素尺度 voxel_cm", "2.5（0.1–50）cm", "预处理体素；应与 <code>models/register/voxel.json</code> 训练口径一致"],
            ["ICP", "迭代上限 / 收敛容差", "50（1–500） / 1e-4", "纯 CPU point-to-point ICP 基线"],
            ["配准质量评估", "max_iter / tolerance / inlier_dist", "50 / 1e-4 / 5.0 mm（0.01–1000）", "内点距离阈值决定内点集合与重叠率"],
        ],
    ))
    g.append(E.h2(4, "执行推理与查看结果"))
    g.append(E.ol([
        "确认源与目标均已指定后，点击「配准推理」主按钮。运行期间状态栏显示推理中，可按 <code>Esc</code> 或点「中止」取消。",
        "完成后结果实体出现在数据树「结果」分组（名称形如 <code>cube_rgb.asc · register.geotrans-icp</code>），右视口显示对齐后的点云。",
        "右侧指标面板显示结论与指标：rmse、rre、rte、overlap、elapsed_ms，以及算法 / 后端 / 有无 GT 的快照。",
        "点击「生成对比视图」（compare.register）切到双视口并排对比；点击「叠加显示」（overlay.register）在视口中叠加显示配准结果；点击「评估指标」（eval.register）读取阈值提示。",
    ], "steps"))
    g.append(E.fig_shot(P, "09_register_result.png", "2", "配准执行完成：结果实体入树、右视口显示对齐结果、右侧指标面板显示配准指标与结论"))
    g.append(E.h2(5, "导出变换矩阵"))
    g.append(E.p("点击「导出变换」（<code>transform.export</code>）将最近一次 <code>register.*</code> 结果写出为 JSON 文件。若最近一次结果不是配准算法（或尚未执行），导出会被拒绝并提示。文件格式如下："))
    g.append(E.code("""{
  "algorithm_id": "register.geotrans-icp",
  "transform_row_major": [
    0.99998, 0.00312, -0.00540, 0.0123,
    -0.00310, 0.99999, 0.00021, -0.0045,
    0.00541, -0.00019, 0.99999, 0.0201,
    0.0, 0.0, 0.0, 1.0
  ]
}"""))
    g.append(E.h2(6, "指标解读"))
    g.append(E.table(
        ["指标", "含义", "判断"],
        [
            ["rmse", "配准后源到目标最近邻均方根距离（mm）", "越低越好，通常作为对齐精度的主指标"],
            ["rre / rte", "旋转相对误差（度）/ 平移相对误差（mm）", "仅在提供 GT 变换时有意义；无 GT 时面板标注仅自评估"],
            ["overlap", "重叠率：配准后源点在目标邻域内的比例", "越高说明重叠越充分"],
            ["quality_score", "overlap · exp(-rmse / thr)", "仅质量评估算法输出，越高越好"],
            ["inlier_rmse", "内点 RMSE（mm）", "仅质量评估算法输出，越低越好"],
            ["elapsed_ms", "执行耗时（ms）", "越低越好"],
        ],
    ))
    g.append(E.callout("关于回退与结果解读", E.ul([
        "GeoTransformer+ICP 在模型或推理后端不可用时回退 ICP，Console 日志会写明「已回退 ICP 基线」，指标中的 backend 为 <code>classic</code>；主动选择 <code>register.icp</code> 不算降级。",
        "没有 GT 变换时，rre / rte 无法反映真实误差，指标面板会显示「无 GT，仅自评估」；此时应重点看 rmse 与 overlap，或叠加显示人工核对。",
        "预处理按 <code>models/register/voxel.json</code> 的 <code>voxel_size_cm</code>（默认 2.5 cm）归一；工业件尺度与训练集差异较大时，优先调整 <code>voxel_cm</code> 或使用 ICP 基线。",
    ]), "warn"))
    g.append(E.callout("常见问题", E.ul([
        "<strong>点击执行提示缺少次级输入？</strong> 配准算法需要目标点云：选中目标后点击「指定目标」；执行前确认源与目标两侧都已指定。",
        "<strong>左右视口显示不对？</strong> 左视口是源（主输入），右视口显示结果；在数据树中选中某个实体只会更新源输入，不会改变已指定的目标。",
        "<strong>导出变换提示失败？</strong> 需先成功执行一次 <code>register.*</code> 算法，且最近一次结果属于配准方向。",
        "<strong>配准结果旋转了 90° 或完全不重叠？</strong> 对初始位姿要求较高的深度配准可能落入局部最优；先用 <code>view.*</code> 预设确认两边朝向，或改用 ICP / 提供更接近的初始对齐。",
    ]), "warn"))
    pages.append((f"modules/{SLUG}/guide.html", E.module_page(
        SLUG, "guide",
        "如何使用点云配准页签：指定源与目标、选择算法、执行推理、对比与叠加显示、解读指标并导出 4×4 变换矩阵，含真实截图。",
        ["配准", "源/目标", "GeoTransformer+ICP", "指标", "变换导出"],
        "\n".join(g))))
    return pages
