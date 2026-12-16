# -*- coding: utf-8 -*-
"""模块 05：缺陷检测（defect）。"""

from . import engine as E

SLUG = "defect"
P = "../../"


def build():
    pages = []
    d_class = E.class_diagram(
        f"{SLUG}-class", "缺陷检测模块类图（pcdv_defect.dll 与缺陷页签）",
        classes=[
            dict(name="PcdvDefectPlugin", stereotype="«module» pcdv_defect.dll", attrs=[
                "provider_id = \"pcdv.defect\"", "类别数固定 6（0=OK + 5 类缺陷）"],
                methods=[
                    "+ pcdv_algo_abi_version() / pcdv_provider_id()",
                    "+ pcdv_list_algorithms()（7 个算法）",
                    "+ pcdv_param_schema(algo_id)",
                    "+ pcdv_algo_execute(req, out) : PcdvStatus",
                    "+ pcdv_algo_free_output(out)",
                    "+ pcdv_provider_selftest(model_dir, report, cap)"]),
            dict(name="AlgoPointNet2Seg", stereotype="«algorithm» DL", attrs=["6 类逐点语义分割", "model_dir = defect.pointnet2-seg"],
                methods=["+ runPointNet2Seg(req, out, usedBackend, usedDevice)"]),
            dict(name="AlgoPtv3SegNet", stereotype="«algorithm» DL", attrs=["PointTransformer V3 风格分割"],
                methods=["+ runPtv3SegNet(req, out, usedBackend, usedDevice)"]),
            dict(name="AlgoAnomaly3DNet", stereotype="«algorithm» DL", attrs=["无监督逐点异常分数", "model_dir = defect.anomaly-3d"],
                methods=["+ runAnomaly3DNet(req, out, threshold, usedBackend, usedDevice)"]),
            dict(name="AlgoNormalAnomaly", stereotype="«algorithm» classic", attrs=["局部曲率 / 法向异常分阈值", "所有语义 / 异常 DL 算法的回退基线"],
                methods=["+ runNormalAnomaly(req, out, threshold, chunk)"]),
            dict(name="AlgoAnomaly3D / AlgoMultimodalSeg / AlgoTextPromptSeg / AlgoInstanceSeg", stereotype="«algorithm»", attrs=[
                "AlgoAnomaly3D：局部平面残差 + 分位数阈值",
                "AlgoMultimodalSeg：点云曲率 + 深度图梯度融合",
                "AlgoTextPromptSeg：关键词 → 目标类别 + 曲率阈值",
                "AlgoInstanceSeg：前景残差 + 半径搜索 + 并查集连通分量"],
                methods=["+ runAnomaly3D(...) / runMultimodalSeg(...)", "+ runTextPromptSeg(...) / runInstanceSeg(...)"]),
            dict(name="DefectMetrics", stereotype="«namespace»", attrs=["recall_c1 / false_positive_c1 / auc / elapsed_ms (+ instances)"],
                methods=["+ computeDefectMetrics(predLabels, gtLabels, score, n, numClasses)"]),
            dict(name="DefectPageController", stereotype="QObject（继承 AlgorithmPageController）", attrs=[
                "m_highlightOn : bool", "m_lastResult : AlgorithmResult"],
                methods=["+ setHighlight()  // defect.highlight",
                          "+ showClassLegend()  // defect.classes",
                          "+ showDefectCount()  // defect.count",
                          "+ saveReflowSample()  // defect.reflow",
                          "+ onFinished(result)  // 自动切换类别着色 + 高亮"]),
            dict(name="AlgorithmPageController", stereotype="«abstract»", attrs=[],
                methods=["+ activate() / setInputEntity(id)", "+ execute() / abort()", "+ onFinished(result)", "+ onAlgoChanged()"]),
            dict(name="AlgoJobRunner", stereotype="QObject", attrs=["m_inputId / m_depthId"],
                methods=["+ start(algoId, inputId, secondaryId, params, backend, depthId)", "+ cancel()"]),
            dict(name="DefectClasses", stereotype="«json» models/defect.classes.json", attrs=[
                "0 OK #4CAF6D", "1 凹坑 #E5604F", "2 划痕 #E5A83B",
                "3 气泡 #3BA3D2", "4 异物 #8A6FBF", "5 边缘缺损 #E08A3C"], methods=[]),
        ],
        relations=[
            dict(a="PcdvDefectPlugin", b="AlgoPointNet2Seg", kind="dependency", label="分派 / 回退"),
            dict(a="PcdvDefectPlugin", b="AlgoPtv3SegNet", kind="dependency", label="分派 / 回退"),
            dict(a="PcdvDefectPlugin", b="AlgoAnomaly3DNet", kind="dependency", label="分派 / 回退"),
            dict(a="PcdvDefectPlugin", b="AlgoNormalAnomaly", kind="dependency", label="回退基线"),
            dict(a="PcdvDefectPlugin", b="AlgoAnomaly3D / AlgoMultimodalSeg / AlgoTextPromptSeg / AlgoInstanceSeg", kind="dependency", label="分派"),
            dict(a="PcdvDefectPlugin", b="DefectMetrics", kind="dependency"),
            dict(a="DefectPageController", b="AlgorithmPageController", kind="generalization"),
            dict(a="AlgorithmPageController", b="AlgoJobRunner", kind="association", m1="1", m2="1"),
            dict(a="DefectPageController", b="DefectClasses", kind="dependency", label="图例 / 计数名称"),
        ],
        notes=[dict(name="n1", text="多模态算法需要深度图：控制器自动查找场景中\n首个 DepthImage 实体作为 depthId 传入；\n没有深度图时回退曲率基线并在 log_text 说明。", attach="DefectPageController")],
    )
    d_seq = E.sequence_diagram(
        f"{SLUG}-seq", "PointNet++ 缺陷分割、计数与回流训练样本时序",
        participants=[
            dict(id="user", label="用户", kind="actor"),
            dict(id="dpc", label="DefectPageController", kind="object"),
            dict(id="runner", label="AlgoJobRunner（Worker）", kind="object"),
            dict(id="dll", label="pcdv_defect.dll", kind="component"),
            dict(id="inf", label="InferenceManager / ModelRegistry", kind="object"),
            dict(id="doc", label="SceneDocument", kind="object"),
            dict(id="view", label="ViewportLayoutWidget", kind="boundary"),
            dict(id="panel", label="MetricsPanel / 状态栏", kind="boundary"),
        ],
        steps=[
            ("msg", "user", "dpc", "进入缺陷页签（自动 Single 单视口），选择 defect.pointnet2-seg", "async"),
            ("activate", "dpc"),
            ("msg", "dpc", "dpc", "paramSchema → 参数表单（num_classes=6, chunk_points）", "self"),
            ("msg", "user", "dpc", "选中点云输入，点击「缺陷推理」exec.defect", "async"),
            ("msg", "dpc", "runner", "start(algoId, inputId, secondaryId, params, backend, depthId=首个深度图)", "sync"),
            ("activate", "runner"),
            ("msg", "runner", "doc", "取输入点云（及可选深度图）快照", "sync"),
            ("msg", "runner", "dll", "pcdv_algo_execute(req, out)", "sync"),
            ("msg", "dll", "dll", "validateRequest → ensureModelsScanned → initOutput", "self"),
            ("frag_start", "alt", "[模型与后端就绪]"),
            ("msg", "dll", "inf", "runPointNet2Seg：逐点 6 类分割（分块）", "sync"),
            ("msg", "inf", "dll", "out_labels / out_scalar（每点分数）", "reply"),
            ("frag_else", "[NO_MODEL / BACKEND_UNAVAILABLE]"),
            ("msg", "dll", "dll", "freeOutput → runNormalAnomaly(threshold, chunk)", "self"),
            ("msg", "dll", "dll", "log_text「语义分割模型/后端不可用，已回退法向异常基线」", "self"),
            ("frag_end",),
            ("msg", "dll", "dll", "computeDefectMetrics：recall_c1 / false_positive_c1 / auc + elapsed_ms", "self"),
            ("msg", "dll", "runner", "outCloud（带 labels）+ metrics_json + log_text", "reply"),
            ("msg", "runner", "dll", "pcdv_algo_free_output(&out)", "sync"),
            ("deactivate", "runner"),
            ("msg", "runner", "dpc", "finished(AlgorithmResult)", "async"),
            ("msg", "dpc", "doc", "addResult(parentId, algoId, cloud, metricsJson)", "sync"),
            ("msg", "dpc", "view", "结果对象：Shading=Classify、ColorMap=Qualitative8、defectHighlight=true", "async"),
            ("msg", "dpc", "panel", "showResult(metricsJson)；logText 非空时写 Console 警告", "async"),
            ("msg", "dpc", "user", "状态栏「推理完毕」", "reply"),
            ("msg", "user", "dpc", "点击「缺陷计数」defect.count", "async"),
            ("msg", "dpc", "doc", "读取选中结果实体的 cloud.labels", "sync"),
            ("msg", "dpc", "panel", "状态栏「缺陷点 X / 总点数 Y（各类计数）」；无标签则提示先选中结果", "async"),
            ("msg", "user", "dpc", "点击「回流训练样本」defect.reflow", "async"),
            ("msg", "dpc", "doc", "取选中点云与最近结果 metrics / labels", "sync"),
            ("msg", "dpc", "dpc", "写 out/active_learning/<uuid>.ply 与 <uuid>.json（含 labels_histogram）", "self"),
            ("msg", "dpc", "panel", "状态提示「已保存训练样本」", "reply"),
            ("deactivate", "dpc"),
        ],
    )
    d_act = E.activity_diagram(
        f"{SLUG}-activity", "缺陷算法分派与回退流程",
        nodes=[
            dict(id="s", label="", kind="start"),
            dict(id="val", label="validateRequest → ensureModelsScanned → initOutput"),
            dict(id="id", label="按 algorithm_id 分派（7 分支）", kind="decision"),
            dict(id="sem", label="pointnet2-seg / ptv3-seg<br/>尝试语义分割推理"),
            dict(id="anom", label="anomaly-3d：尝试无监督网络<br/>失败回退局部平面残差 + 分位数阈值"),
            dict(id="multi", label="multimodal-seg：尝试融合网络<br/>失败回退深度融合曲率基线（无深度图 → 曲率）"),
            dict(id="text", label="text-prompt-seg：解析 prompt<br/>空提示 → INVALID_ARG；失败回退关键词 + 曲率阈值"),
            dict(id="classic", label="normal-anomaly / instance-seg<br/>确定性经典实现"),
            dict(id="ok", label="执行成功？", kind="decision"),
            dict(id="fb", label="PointNet2 / PTv3 回退 runNormalAnomaly<br/>usedFallback = true，写 log_text"),
            dict(id="met", label="computeDefectMetrics（+ instance-seg 写 instances）<br/>elapsed_ms"),
            dict(id="json", label="makeMetricsJson（device 快照 / has_gt / has_depth）"),
            dict(id="ret", label="返回 PCDV_OK"),
            dict(id="err", label="freeOutput → 返回错误码"),
            dict(id="e", label="", kind="end"),
            dict(id="e2", label="", kind="end"),
        ],
        edges=[
            ("s", "val"), ("val", "id"),
            ("id", "sem", "pointnet2 / ptv3"), ("id", "anom", "anomaly-3d"),
            ("id", "multi", "multimodal"), ("id", "text", "text-prompt"),
            ("id", "classic", "normal-anomaly / instance-seg"),
            ("sem", "ok"), ("anom", "ok"), ("multi", "ok"), ("text", "ok"), ("classic", "ok"),
            ("ok", "met", "是 / 内部回退成功"), ("ok", "fb", "语义分割 NO_MODEL / BACKEND_UNAVAILABLE"),
            ("fb", "met"), ("ok", "err", "其他失败"), ("met", "json"), ("json", "ret"), ("ret", "e"), ("err", "e2"),
        ],
    )
    d_state = E.state_diagram(
        f"{SLUG}-state", "缺陷结果高亮与后处理状态图",
        states=[
            dict(id="s0", label="", kind="start"),
            dict(id="ready", label="就绪（单视口）"),
            dict(id="running", label="缺陷推理中"),
            dict(id="colored", label="结果已着色（类别 + 脉冲高亮）"),
            dict(id="nohi", label="高亮关闭（仅类别着色）"),
            dict(id="counted", label="已统计缺陷计数"),
            dict(id="reflowed", label="已回流训练样本"),
        ],
        transitions=[
            ("s0", "ready", "进入缺陷页签"),
            ("ready", "running", "exec.defect"),
            ("running", "colored", "finished：labels → Classify + Qualitative8 + highlight"),
            ("colored", "nohi", "defect.highlight 关闭"),
            ("nohi", "colored", "defect.highlight 开启"),
            ("colored", "counted", "选中结果实体 → defect.count"),
            ("counted", "reflowed", "defect.reflow"),
            ("colored", "running", "更换输入 / 重跑"),
        ],
    )

    b = []
    b.append(E.p("缺陷检测模块由 <code>pcdv_defect.dll</code>（7 个算法）与 <code>DefectPageController</code> 组成，覆盖有监督语义分割（PointNet++ / PTv3 风格）、无监督 3D 异常、法向异常基线、3D 实例分割、多模态（点云 + 深度图）与文本提示分割。结果以 6 类逐点标签 + 异常分数返回，界面自动切换类别着色与缺陷点 800ms 脉冲高亮，并提供类别图例、缺陷计数与主动学习样本回流。"))
    b.append(E.h2(1, "设计目标与算法清单"))
    b.append(E.table(
        ["算法 id", "名称", "类型", "参数（默认 / 范围）", "回退 / 说明", "指标"],
        [
            ["<code>defect.pointnet2-seg</code>", "点云语义分割（PointNet++）", "DL", "num_classes=6（2–6，夹紧）；chunk_points=250000", "模型 <code>models/defect.pointnet2-seg/1.0.0</code>；不可用回退 <strong>法向异常</strong>", "recall_c1, false_positive_c1, auc, elapsed_ms"],
            ["<code>defect.ptv3-seg</code>", "PointTransformer V3 语义分割", "DL", "threshold=0.02（0.0001–1.0）；chunk_points=250000", "无权重，回退法向异常", "同上"],
            ["<code>defect.anomaly-3d</code>", "3D 无监督异常检测", "DL", "contamination=0.02（0.0001–0.5）；threshold=0.0（0=按比例）；chunk_points=250000", "无权重，回退局部平面残差 + 分位数阈值；类别数固定 2", "auc, elapsed_ms"],
            ["<code>defect.normal-anomaly</code>", "法向量异常检测", "经典", "threshold=0.02（0.0001–1.0）；chunk_points=250000", "局部曲率 / 法向异常分阈值判缺陷（类别数 2）", "recall_c1, false_positive_c1, auc, elapsed_ms"],
            ["<code>defect.instance-seg</code>", "3D 实例分割", "经典", "radius=0.0 mm（0=自动估计，0–10000）；min_points=5（1–10000）；chunk_points=250000", "前景提取 + 半径邻域连通分量（并查集）", "instances, elapsed_ms"],
            ["<code>defect.multimodal-seg</code>", "多模态缺陷检测（点云 + 深度图）", "DL", "threshold=0.02；chunk_points=250000", "融合点云曲率与深度图梯度；无权重 / 无深度图时回退曲率基线", "recall_c1, false_positive_c1, auc, elapsed_ms"],
            ["<code>defect.text-prompt-seg</code>", "文本提示分割", "DL", "prompt=\"凹坑\"（string）；threshold=0.02；chunk_points=250000", "关键词 → 目标类别 + 曲率阈值；<strong>空提示返回 INVALID_ARG</strong>；无权重回退关键词 + 曲率", "recall_c1, false_positive_c1, auc, elapsed_ms"],
        ],
    ))
    b.append(E.h2(2, "缺陷类别表"))
    b.append(E.p("类别表定义在 <code>models/defect.classes.json</code>（version 1），id 0 固定为 OK，与 <code>model.json</code> 的 classes 字段同源。界面中类别着色使用 <code>Qualitative8</code> 调色板，图例对话框直接读取该 JSON 渲染。"))
    b.append(E.table(
        ["id", "类别", "颜色", "含义"],
        [
            ["0", "OK", "<code>#4CAF6D</code>", "正常点；高亮时不着脉冲色"],
            ["1", "凹坑", "<code>#E5604F</code>", "局部凹陷缺陷（c1 常作为主检测类，对应 recall_c1 / false_positive_c1）"],
            ["2", "划痕", "<code>#E5A83B</code>", "线性划伤"],
            ["3", "气泡", "<code>#3BA3D2</code>", "表面气泡 / 鼓包"],
            ["4", "异物", "<code>#8A6FBF</code>", "表面附着异物"],
            ["5", "边缘缺损", "<code>#E08A3C</code>", "零件边缘崩缺"],
        ],
    ))
    b.append(E.h2(3, "职责与源码地图"))
    b.append(E.table(
        ["文件", "职责"],
        [
            ["<code>algorithms/pcdv_defect/DefectProvider.cpp</code>", "7 个 C 导出；算法清单与参数 schema；分派与回退；<code>usedFallback</code> 仅在深度算法真正回退时置位（显式选择经典基线不算降级）；汇总指标与 <code>log_text</code>"],
            ["<code>algorithms/pcdv_defect/AlgoPointNet2Seg.* / AlgoPtv3Seg.*</code>", "逐点语义分割推理入口，输出逐点 labels 与每点分数（out_scalar）"],
            ["<code>algorithms/pcdv_defect/AlgoAnomaly3D.* / AlgoNormalAnomaly.*</code>", "3D 异常检测网络与局部平面残差 / 法向异常基线（后者作为回退）"],
            ["<code>algorithms/pcdv_defect/AlgoInstanceSeg.*</code>", "前景残差 / 标签提取 + 半径搜索 + 并查集连通分量，逐点实例编号，返回实例数"],
            ["<code>algorithms/pcdv_defect/AlgoMultimodalSeg.*</code>", "点云曲率 + 深度图梯度融合；缺少深度图或权重时回退曲率基线并写 log_text"],
            ["<code>algorithms/pcdv_defect/AlgoTextPromptSeg.*</code>", "解析 prompt：空字符串直接 INVALID_ARG；关键词映射目标类别后按曲率阈值分割"],
            ["<code>algorithms/pcdv_defect/DefectAlgoCommon.* / DefectMetrics.*</code>", "公共特征与统一指标（recall_c1 / false_positive_c1 / auc）"],
            ["<code>app/DefectPageController.*</code>", "执行结果着色与高亮切换；类别图例；缺陷计数；主动学习样本回流（<code>out/active_learning/</code>）"],
            ["<code>app/AlgorithmPageController.*</code>", "激活时切 Single 单视口；<code>execute()</code> 自动查找首个 DepthImage 实体作为 <code>depthId</code>；<code>onFinished</code> 对 Defect / Measure 且有 labels 的结果自动套用 Classify + Qualitative8 + defectHighlight"],
        ],
    ))
    b.append(E.h2(4, "结果着色与后处理契约"))
    b.append(E.ul([
        "<strong>自动着色</strong>：<code>AlgorithmPageController::onFinished</code> 检测到结果带 <code>labels</code> 且方向为 Defect / Measure 时，把结果 <code>RenderObject</code> 设为 <code>ShadingMode::Classify</code>、<code>ColorMap::Qualitative8</code> 并开启 <code>defectHighlight</code>；若对象既无 RGB 又有标量场则回退 <code>ScalarLut</code>。",
        "<strong>脉冲高亮</strong>：缺陷点在类别着色基础上叠加 800ms 周期脉冲（由 <code>RenderEngine::setPulseTime</code> 驱动）。",
        "<strong>类别图例</strong><code>defect.classes</code>：读取 <code>models/defect.classes.json</code> 渲染 HTML 列表对话框（类别 id / 名称 / 颜色）。",
        "<strong>缺陷计数</strong><code>defect.count</code>：要求当前选中实体是带 <code>labels</code> 的结果（或含标签点云）；状态栏输出「缺陷点 X / 总点数 Y（各类计数）」，否则提示「请先选中带点标签的缺陷检测结果」。",
        "<strong>回流训练样本</strong><code>defect.reflow</code>：写出 <code>out/active_learning/&lt;uuid&gt;.ply</code> 与 <code>&lt;uuid&gt;.json</code>，JSON 字段包括 <code>id, created_at, source_entity, algo_id, points, ply, metrics, labels_histogram</code>；要求选中非空点云实体。",
    ]))
    b.append(E.h2(5, "静态结构：类图"))
    b.append(E.fig_diagram(P, d_class, "1", "缺陷检测模块类图（UML Class Diagram）", E.UML_LEGEND_CLASS))
    b.append(E.h2(6, "动态行为：推理、计数与回流时序"))
    b.append(E.fig_diagram(P, d_seq, "2", "PointNet++ 缺陷分割、计数与回流训练样本时序（UML Sequence Diagram）"))
    b.append(E.h2(7, "处理流程：分派与回退"))
    b.append(E.fig_diagram(P, d_act, "3", "缺陷算法分派与回退活动流程（UML Activity Diagram）"))
    b.append(E.h2(8, "交互与状态：结果高亮与后处理"))
    b.append(E.fig_diagram(P, d_state, "4", "缺陷结果高亮与后处理状态图（UML State Machine Diagram）"))
    b.append(E.h2(9, "指标口径"))
    b.append(E.table(
        ["指标", "定义", "方向", "说明"],
        [
            ["<code>recall_c1</code>", "主缺陷类（类别 1）的召回率", "越高越好", "有真值标签时计算（<code>has_gt=true</code>）"],
            ["<code>false_positive_c1</code>", "主缺陷类误检率（假阳性比例）", "越低越好", "有真值时计算"],
            ["<code>auc</code>", "基于逐点异常分数的 ROC AUC", "越高越好", "衡量分数排序能力"],
            ["<code>instances</code>", "实例（连通簇）数量", "计数", "仅 <code>defect.instance-seg</code> 输出"],
            ["<code>elapsed_ms</code>", "执行耗时（ms）", "越低越好", "所有算法输出"],
        ],
    ))
    b.append(E.callout("无权重与无 GT 的行为", E.ul([
        "随附仅 <code>defect.pointnet2-seg</code> 有权重（合成数据训练的轻量 ONNX）；其余 DL 算法当前按约定回退到确定性经典基线，并在 <code>log_text</code> 与 Console 中明示「已回退」。",
        "<code>multimodal-seg</code> 需要深度图：控制器自动把场景中首个 <code>DepthImage</code> 实体作为 <code>depthId</code> 传入；若场景中没有深度图，指标 <code>data.has_depth=false</code> 且回退曲率基线。",
        "<code>text-prompt-seg</code> 的 prompt 为空时返回 <code>PCDV_ERR_INVALID_ARG</code>，不会静默执行。",
        "没有真值标签时 <code>has_gt=false</code>，依赖 GT 的 recall / false_positive 指标无意义，界面标注「无 GT，仅自评估」。",
    ]), "warn"))
    b.append(E.h2(10, "扩展点"))
    b.append(E.ul([
        "新增缺陷类别：编辑 <code>models/defect.classes.json</code> 与对应 <code>model.json</code> 的 classes 字段（保持 id 0 = OK），图例与着色自动生效；类别上限受网络输出头（当前固定 6 类）约束。",
        "新增缺陷算法：在 DLL 增加 <code>Algo*</code>、更新 <code>kAlgorithmsJson</code> / <code>pcdv_param_schema</code> / <code>pcdv_algo_execute</code> 分派，并登记到 <code>ModelRegistry::validAlgoIds()</code>；页面与着色逻辑无需改动。",
        "回流样本：<code>out/active_learning/</code> 的 PLY + JSON 可直接作为后续训练管道的输入（本版本不含训练管道）。",
    ]))
    pages.append((f"modules/{SLUG}/design.html", E.module_page(
        SLUG, "design",
        "pcdv_defect.dll 的 7 个缺陷检测算法、类别表、回退链、结果着色 / 高亮、缺陷计数与主动学习回流的设计。",
        ["pcdv_defect", "PointNet++", "PTv3", "异常检测", "实例分割", "多模态", "文本提示", "回流训练样本"],
        "\n".join(b))))

    # ------------------------------------------------------------------
    # 使用指南
    # ------------------------------------------------------------------
    g = []
    g.append(E.p("缺陷检测页签用于从点云中找出表面缺陷并给出逐点类别：选择算法与输入点云（多模态算法还需场景中存在深度图实体）、执行推理、查看类别着色与缺陷脉冲高亮、统计缺陷数量，并把高价值样本回流保存为主动学习数据。"))
    g.append(E.h2(1, "进入页签与准备输入"))
    g.append(E.ol([
        "在「文件」页签导入待检测点云（示例 <code>samples/plane_defect.xyz</code>，2000 点）。",
        "点击 Ribbon「缺陷检测」页签（数字键 <code>4</code>）；平台自动切换到<strong>单视口</strong>，适合聚焦结果高亮。",
        "在「算法选择」选择算法，默认 <code>defect.pointnet2-seg</code>（PointNet++ 6 类语义分割）。点击「算法说明」可查看描述。",
        "在数据树选中待检测点云；右侧参数表单显示该算法的参数（例如类别数固定 6、单块点数 250000）。",
    ], "steps"))
    g.append(E.fig_shot(P, "10_defect_ready.png", "1", "缺陷检测页签就绪：算法 PointNet++、ONNX Runtime 后端、单视口与右侧参数表单"))
    g.append(E.h2(2, "算法、参数与回退"))
    g.append(E.table(
        ["算法", "参数（默认 / 范围）", "行为与回退"],
        [
            ["点云语义分割（PointNet++）", "类别数 num_classes=6（2–6）；单块点数 250000（32768–1000000）", "6 类逐点分割（OK / 凹坑 / 划痕 / 气泡 / 异物 / 边缘缺损）；模型不可用回退法向异常基线与日志明示"],
            ["PointTransformer V3 分割", "曲率阈值 threshold=0.02；chunk_points=250000", "无权重，回退法向异常基线"],
            ["3D 无监督异常检测", "异常比例 contamination=0.02（0.0001–0.5）；绝对阈值 threshold=0.0（0=按比例）；chunk_points", "无权重，回退局部平面残差 + 分位数阈值（2 类：OK / 异常）"],
            ["法向量异常检测", "异常分阈值 threshold=0.02（0.0001–1.0）；chunk_points=250000", "经典基线，局部曲率 / 法向异常分阈值"],
            ["3D 实例分割", "聚类半径 radius=0（0=自动估计，mm）；最小簇点数 min_points=5；chunk_points", "前景提取 + 半径邻域连通分量，输出实例编号与实例数"],
            ["多模态缺陷检测", "threshold=0.02；chunk_points=250000", "融合点云曲率 + 深度图梯度；场景中有深度图实体时自动传入，否则回退曲率基线"],
            ["文本提示分割", "文本提示 prompt=\"凹坑\"（如 凹坑 / 划痕 / 气泡 / 异物 / 边缘缺损）；threshold=0.02；chunk_points", "关键词 → 目标类别 + 曲率阈值；<strong>提示不能为空</strong>（空提示返回参数错误）"],
        ],
    ))
    g.append(E.h2(3, "执行推理与查看结果"))
    g.append(E.ol([
        "点击「缺陷推理」（<code>exec.defect</code>）。运行中可点「中止」或按 <code>Esc</code> 取消。",
        "执行完成后，结果实体加入数据树「结果」分组并显示在单视口中；平台自动把结果切换为<strong>类别着色</strong>（定性 8 色）并开启<strong>缺陷点脉冲高亮</strong>（800ms 周期）。",
        "右侧指标面板显示结论与指标明细（recall_c1、false_positive_c1、auc、elapsed_ms；实例分割另显示 instances）。若没有 GT 标签，会标注「无 GT，仅自评估」。",
        "Console 中若出现「已回退」日志，说明该深度学习算法因模型或后端不可用落到了确定性经典基线，结果仍可用但不应作为模型精度结论。",
    ], "steps"))
    g.append(E.fig_shot(P, "11_defect_result.png", "2", "PointNet++ 推理完成：结果实体入树并在单视口按类别着色显示，右侧为结论与指标区"))
    g.append(E.h2(4, "高亮、类别图例、计数与回流"))
    g.append(E.table(
        ["功能", "入口", "操作与结果"],
        [
            ["缺陷高亮开关", "缺陷页签 → 「缺陷高亮」主按钮（<code>defect.highlight</code>）", "在带 labels 的视口对象上开启 / 关闭脉冲高亮（同时确保 Classify + Qualitative8 着色）"],
            ["类别列表", "缺陷页签 → 「类别列表」（<code>defect.classes</code>）", "弹出图例对话框，列出 0=OK、1=凹坑、2=划痕、3=气泡、4=异物、5=边缘缺损 及对应颜色（读取 <code>models/defect.classes.json</code>）"],
            ["缺陷计数", "先在数据树选中带标签的检测结果 → 「缺陷计数」（<code>defect.count</code>）", "状态栏显示「缺陷点 X / 总点数 Y（各类计数）」；未选中带标签结果时提示先选中结果"],
            ["回流训练样本", "选中点云实体 → 「回流训练样本」（<code>defect.reflow</code>）", "写出 <code>out/active_learning/&lt;uuid&gt;.ply</code> 与同名 <code>.json</code>（含来源、算法、点数、指标与标签直方图）"],
        ],
    ))
    g.append(E.callout("小提示：缺陷计数前先选中结果实体", E.p("选中输入点云时点击「缺陷计数」，状态栏会提示「请先选中带点标签的缺陷检测结果」。请在数据树「结果」分组中点击刚生成的缺陷结果实体，再点击「缺陷计数」。"), ""))
    g.append(E.h2(5, "结果解读与指标"))
    g.append(E.table(
        ["指标 / 现象", "含义", "如何判断"],
        [
            ["recall_c1 / false_positive_c1", "主缺陷类（类别 1，通常为凹坑）召回率 / 误检率", "有真值时看：召回越高越好、误检越低越好"],
            ["auc", "逐点异常分数 ROC AUC", "越高越好，反映分数排序能力"],
            ["instances", "实例连通簇数量", "仅实例分割输出，结合视口检查簇是否合并或过分裂"],
            ["elapsed_ms", "执行耗时（ms）", "越低越好"],
            ["视口红色脉冲点", "被判定为缺陷的点", "脉冲高亮仅覆盖非 OK 标签点；颜色对应类别表"],
        ],
    ))
    g.append(E.callout("常见问题与注意事项", E.ul([
        "<strong>多模态算法结果像是只用了点云？</strong> 确认场景中存在深度图实体（先在文件页签导入 <code>depth_sample.png</code>）；控制器取首个深度图作为输入，没有深度图时会回退曲率基线并在日志说明。",
        "<strong>文本提示分割报参数错误？</strong> <code>prompt</code> 为空字符串会返回 INVALID_ARG；在参数表单填写如「凹坑」「划痕」等关键词。",
        "<strong>结果全是 OK 或全是缺陷？</strong> 阈值与数据尺度不匹配时会这样；可切换经典基线（法向异常、局部平面残差）对比，或调整 threshold / contamination 后重跑。",
        "<strong>缺陷计数提示先选中结果？</strong> 在数据树「结果」分组选中检测结果后再点「缺陷计数」。",
        "<strong>回流样本保存在哪里？</strong> 工作目录下的 <code>out/active_learning/</code>，每个样本一个 PLY + 一个 JSON（字段 <code>id, created_at, source_entity, algo_id, points, ply, metrics, labels_histogram</code>）。",
    ]), "warn"))
    pages.append((f"modules/{SLUG}/guide.html", E.module_page(
        SLUG, "guide",
        "如何使用缺陷检测页签：选择 7 个算法之一、执行推理、解读类别着色与高亮、查看类别图例、统计缺陷数量并回流训练样本，含真实截图。",
        ["缺陷检测", "PointNet++", "类别表", "缺陷计数", "回流训练样本"],
        "\n".join(g))))
    return pages
