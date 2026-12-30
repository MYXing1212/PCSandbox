# -*- coding: utf-8 -*-
"""模块 03：点云去噪（denoise）。"""

from . import engine as E

SLUG = "denoise"
P = "../../"


def build():
    pages = []
    d_class = E.class_diagram(
        f"{SLUG}-class", "去噪模块类图（pcdv_denoise.dll 与去噪页签）",
        classes=[
            dict(name="PcdvDenoisePlugin", stereotype="«module» pcdv_denoise.dll", attrs=[
                "provider_id = \"pcdv.denoise\"", "kAlgorithmsJson（6 个算法描述）"],
                methods=[
                    "+ pcdv_algo_abi_version() : uint32", "+ pcdv_provider_id() : const char*",
                    "+ pcdv_list_algorithms() : const char*", "+ pcdv_param_schema(algo_id)",
                    "+ pcdv_algo_execute(req, out) : PcdvStatus", "+ pcdv_algo_free_output(out)",
                    "+ pcdv_provider_selftest(model_dir, report, cap)"]),
            dict(name="AlgoDmr", stereotype="«algorithm» DL", attrs=["1024 点 patch 推理", "模型目录 denoise.dmrdenoise"],
                methods=["+ runDmr(req, out, usedBackend, usedDevice) : PcdvStatus"]),
            dict(name="AlgoScoreDenoise", stereotype="«algorithm» DL", attrs=["score 场引导去噪", "模型目录 denoise.score-denoise"],
                methods=["+ runScoreDenoise(req, out, usedBackend, usedDevice)"]),
            dict(name="AlgoUpsampleNet", stereotype="«algorithm» DL", attrs=["PU-Net 上采样 / 补全", "模型目录 denoise.upsample"],
                methods=["+ runUpsampleNet(req, out, factor, usedBackend, usedDevice)"]),
            dict(name="AlgoSor", stereotype="«algorithm» classic", attrs=["kNN 平均距高斯剔除"],
                methods=["+ runSor(req, out, knn, stdMul, chunk) : PcdvStatus"]),
            dict(name="AlgoRor", stereotype="«algorithm» classic", attrs=["k 近邻距离超过 μ+kσ 剔除"],
                methods=["+ runRor(req, out, knn, radiusMul, chunk) : PcdvStatus"]),
            dict(name="AlgoUpsampleGeo", stereotype="«fallback» classic", attrs=["几何细分上采样"],
                methods=["+ runUpsample(req, out, factor, knn, smoothing, chunk)"]),
            dict(name="DenoiseMetrics", stereotype="«namespace»", attrs=["chamfer / p2p_mse / point_ratio / elapsed_ms"],
                methods=["+ computeDenoiseMetrics(outXyz, outCount, gtXyz, gtCount, inCount) : MetricsResult"]),
            dict(name="AlgoValidate / AlgoOutput", stereotype="«algo_common»", attrs=[],
                methods=["+ validateRequest(req, out)", "+ initOutput(out) / freeOutput(out)",
                          "+ allocXyz / allocScalar / allocLabels", "+ makeMetricsJson(...)", "+ setCStr(...)"]),
            dict(name="AlgorithmPageController", stereotype="«abstract» QObject", attrs=[
                "m_kind : AlgorithmKind", "m_inputId / m_secondaryId", "m_form : AlgorithmParamForm*",
                "m_metrics : MetricsPanel*", "m_runner : AlgoJobRunner*"],
                methods=["+ activate() / setInputEntity(id)", "+ execute() / abort()",
                          "+ onAlgoChanged() / onFinished(result)", "# execute()（子类回调）"]),
            dict(name="DenoisePageController", stereotype="QObject", attrs=["m_lastResult : AlgorithmResult"],
                methods=["+ onCompare()  // compare.denoise → Split", "+ chooseTrainingSet()",
                          "+ addSyntheticNoise()  // N(0, 0.004²), seed 20261206"]),
            dict(name="InferenceManager / ModelRegistry", stereotype="«inference»", attrs=[],
                methods=["+ loadSotaBackend(modelDir, preferred)", "+ infer(tensor) / status()", "+ scan(modelsDir)"]),
        ],
        relations=[
            dict(a="PcdvDenoisePlugin", b="AlgoDmr", kind="dependency", label="分派"),
            dict(a="PcdvDenoisePlugin", b="AlgoScoreDenoise", kind="dependency"),
            dict(a="PcdvDenoisePlugin", b="AlgoUpsampleNet", kind="dependency"),
            dict(a="PcdvDenoisePlugin", b="AlgoSor", kind="dependency", label="分派 / DMR 回退"),
            dict(a="PcdvDenoisePlugin", b="AlgoRor", kind="dependency", label="分派 / Score 回退"),
            dict(a="PcdvDenoisePlugin", b="AlgoUpsampleGeo", kind="dependency", label="回退"),
            dict(a="PcdvDenoisePlugin", b="DenoiseMetrics", kind="dependency"),
            dict(a="PcdvDenoisePlugin", b="AlgoValidate / AlgoOutput", kind="dependency"),
            dict(a="AlgoDmr", b="InferenceManager / ModelRegistry", kind="association", label="loadSotaBackend → infer"),
            dict(a="DenoisePageController", b="AlgorithmPageController", kind="generalization"),
            dict(a="AlgorithmPageController", b="PcdvDenoisePlugin", kind="dependency", label="经 ProviderRegistry 调用", m1="1", m2="0..1"),
        ],
        notes=[dict(name="n1", text="DLL 侧 ModelRegistry 是独立单例；\n每次 execute / selftest 先调用\nensureModelsScanned(req) 按 ctx.model_dir 幂等扫描。", attach="PcdvDenoisePlugin")],
    )
    d_seq = E.sequence_diagram(
        f"{SLUG}-seq", "DMR-Denoise 执行与前后对比时序",
        participants=[
            dict(id="user", label="用户", kind="actor"),
            dict(id="ctrl", label="DenoisePageController", kind="object"),
            dict(id="runner", label="AlgoJobRunner（Worker）", kind="object"),
            dict(id="dll", label="pcdv_denoise.dll", kind="component"),
            dict(id="inf", label="InferenceManager / ModelRegistry", kind="object"),
            dict(id="doc", label="SceneDocument", kind="object"),
            dict(id="panel", label="MetricsPanel", kind="boundary"),
            dict(id="view", label="ViewportLayoutWidget", kind="boundary"),
        ],
        steps=[
            ("msg", "user", "view", "切到「点云去噪」页签（自动 Split 双视口）", "async"),
            ("msg", "user", "ctrl", "选择算法 denoise.dmrdenoise、选中输入点云", "async"),
            ("activate", "ctrl"),
            ("msg", "ctrl", "ctrl", "paramSchema → 参数表单；显示算法说明 / 阈值提示", "self"),
            ("msg", "user", "ctrl", "点击「去噪推理」exec.denoise", "async"),
            ("msg", "ctrl", "runner", "start(algoId, inputId, secondaryId, params, backend)", "sync"),
            ("activate", "runner"),
            ("msg", "runner", "doc", "取输入点云快照 PointCloud", "sync"),
            ("msg", "doc", "runner", "PcdvPointBuffer 视图", "reply"),
            ("msg", "runner", "dll", "pcdv_algo_execute(&req, &out)", "sync"),
            ("msg", "dll", "dll", "validateRequest → ensureModelsScanned → initOutput", "self"),
            ("frag_start", "alt", "[模型与后端就绪]"),
            ("msg", "dll", "inf", "runDmr：ORT 会话加载模型，1024 点 patch 上层分块推理", "sync"),
            ("msg", "inf", "dll", "去噪后点云 / usedBackend / usedDevice", "reply"),
            ("frag_else", "[NO_MODEL / BACKEND_UNAVAILABLE]"),
            ("msg", "dll", "dll", "freeOutput → runSor(20, 1.0, 250000)", "self"),
            ("msg", "dll", "dll", "log_text =「DMR-Denoise 模型/后端不可用，已回退 SOR 基线」", "self"),
            ("frag_end",),
            ("msg", "dll", "runner", "outCloud + metrics_json + log_text", "reply"),
            ("msg", "runner", "dll", "pcdv_algo_free_output(&out)", "sync"),
            ("deactivate", "runner"),
            ("msg", "runner", "ctrl", "finished(AlgorithmResult, status)", "async"),
            ("msg", "ctrl", "doc", "addResult(parentId, algoId, outCloud, metricsJson)", "sync"),
            ("msg", "doc", "ctrl", "结果实体 id（group=result）", "reply"),
            ("msg", "ctrl", "view", "新建 RenderObject；Split 下放入 viewports[1]", "async"),
            ("msg", "ctrl", "panel", "showResult(metricsJson, algoId, backend, hasSecondary)", "async"),
            ("msg", "ctrl", "user", "状态栏「推理完毕」；warn 日志写入 Console", "reply"),
            ("deactivate", "ctrl"),
            ("msg", "user", "ctrl", "compare.denoise / eval.denoise", "async"),
            ("msg", "ctrl", "view", "原图（左）与去噪结果（右）并排对比 / 刷新指标", "async"),
        ],
    )
    d_act = E.activity_diagram(
        f"{SLUG}-activity", "pcdv_algo_execute 去噪分派与回退流程",
        nodes=[
            dict(id="s", label="", kind="start"),
            dict(id="val", label="validateRequest(req, out)<br/>校验 ABI、algo_id、点云与参数"),
            dict(id="scan", label="ensureModelsScanned(req)<br/>按 ctx.model_dir 幂等扫描"),
            dict(id="id", label="按 algorithm_id 分派", kind="decision"),
            dict(id="dmr", label="runDmr：加载 denoise.dmrdenoise 的 ONNX<br/>分块 chunk_points → patch 推理"),
            dict(id="score", label="runScoreDenoise：score 场引导去噪<br/>无权重回退 runRor(knn, radius_mul)"),
            dict(id="up", label="runUpsampleNet：因子 factor<br/>无权重回退几何细分 runUpsample"),
            dict(id="sor", label="runSor(knn=20, std_mul=2.0)"),
            dict(id="ror", label="runRor(knn=8, radius_mul=2.0)"),
            dict(id="ok", label="执行成功？", kind="decision"),
            dict(id="fb", label="DMR 专用：释放并回退 SOR<br/>写 log_text「已回退 SOR 基线」"),
            dict(id="metrics", label="computeDenoiseMetrics<br/>chamfer · p2p_mse · point_ratio + elapsed_ms"),
            dict(id="json", label="makeMetricsJson（algorithm / params /<br/>backend·device 快照 / data 点数快照）"),
            dict(id="ret", label="init 输出 → 返回 PCDV_OK"),
            dict(id="err", label="freeOutput → 返回错误码"),
            dict(id="e", label="", kind="end"),
            dict(id="e2", label="", kind="end"),
        ],
        edges=[
            ("s", "val"), ("val", "scan"), ("scan", "id"),
            ("id", "dmr", "denoise.dmrdenoise"), ("id", "score", "denoise.score-denoise"),
            ("id", "up", "denoise.upsample"), ("id", "sor", "denoise.sor"), ("id", "ror", "denoise.ror"),
            ("dmr", "ok"), ("score", "ok"), ("up", "ok"), ("sor", "ok"), ("ror", "ok"),
            ("ok", "metrics", "是"), ("ok", "fb", "DMR 回退条件：NO_MODEL / BACKEND_UNAVAILABLE"),
            ("fb", "metrics", "SOR 成功"), ("fb", "err", "失败"),
            ("metrics", "json"), ("json", "ret"), ("ret", "e"), ("err", "e2"),
        ],
    )
    d_state = E.state_diagram(
        f"{SLUG}-state", "去噪实验工作流状态图",
        states=[
            dict(id="s0", label="", kind="start"),
            dict(id="idle", label="未就绪（无算法 / 无输入）"),
            dict(id="ready", label="就绪（Split 双视口）"),
            dict(id="running", label="推理中（后台线程）"),
            dict(id="done", label="已出结果（结果入右视口）"),
            dict(id="compared", label="对比 / 评估完成"),
            dict(id="aborted", label="已中止"),
        ],
        transitions=[
            ("s0", "idle", "进入去噪页签"),
            ("idle", "ready", "选择算法 ∧ 选中点云输入"),
            ("ready", "idle", "切换算法 / 输入被移除"),
            ("ready", "running", "exec.denoise"),
            ("running", "done", "finished(PCDV_OK)"),
            ("running", "aborted", "Esc / abort.denoise → cancel()"),
            ("aborted", "ready", "状态复位"),
            ("done", "compared", "compare.denoise / eval.denoise"),
            ("done", "ready", "更换输入 / 重新执行"),
        ],
    )

    b = []
    b.append(E.p("点云去噪模块由独立的 <code>pcdv_denoise.dll</code> 与 GUI 侧 <code>DenoisePageController</code> 组成，提供 6 个算法 id：3 个深度学习算法（DMR-Denoise、ScoreDenoise、PU-Net 上采样）、2 个经典基线（SOR、ROR）与 1 个 SOTA 方法解析移植（DSNet 渐进路由去噪，法向相似判别 ρ + 反向单调对数决策路由 + 多级 MLS-jet 投影 + 补丁拼接，无外部权重）。页签的固定工作流是「选择算法 → 指定输入 → 参数配置 → 执行 → 结果入右视口 → 与左视口原图并排对比 → 评估指标」。"))
    b.append(E.h2(1, "设计目标与算法清单"))
    b.append(E.table(
        ["算法 id", "名称", "类型", "参数 schema（默认值）", "模型 / 回退", "指标"],
        [
            ["<code>denoise.dmrdenoise</code>", "DMR-Denoise（深度学习）", "DL", "chunk_points=250000（32768–1000000）；device_mode=auto（auto/gpu/cpu）", "模型 <code>models/denoise.dmrdenoise/1.0.0</code>（官方 MIT 权重转 ONNX）；不可用回退 <strong>SOR(20, 2.0)</strong>", "chamfer, p2p_mse, point_ratio, elapsed_ms"],
            ["<code>denoise.score-denoise</code>", "ScoreDenoise（深度学习）", "DL", "knn=8（3–64）；radius_mul=2.0（0.1–5）；chunk_points=250000", "无权重，回退 <strong>ROR(knn, radius_mul)</strong>", "chamfer, p2p_mse, point_ratio, elapsed_ms"],
            ["<code>denoise.upsample</code>", "PU-Net 上采样 / 补全（深度学习）", "DL", "factor=2（2–8）；knn=6（3–16）；smoothing=0.3（0.0–1.0）", "无权重，回退几何细分上采样（factor、knn、smoothing）", "point_ratio, elapsed_ms"],
            ["<code>denoise.sor</code>", "统计离群点移除（SOR）", "经典", "knn=20（4–200）；std_mul=2.0（0.1–5）；chunk_points=250000", "纯 CPU，确定性", "chamfer, p2p_mse, point_ratio, elapsed_ms"],
            ["<code>denoise.ror</code>", "半径离群点剔除（ROR）", "经典", "knn=8（3–64）；radius_mul=2.0（0.1–5）；chunk_points=250000", "纯 CPU，确定性", "chamfer, p2p_mse, point_ratio, elapsed_ms"],
            ["<code>denoise.dsnet</code>", "DSNet 渐进路由去噪（解析移植）", "经典（SOTA 方法）", "patch_size=1000（64–8192）；seed_k=5（1–40）；num_modules=4（1–4）；min_depth=1（1–4）；gamma=0.1（0.01–2）；stage_knn=16（8–64）；kernel_sigma=0.8（0.3–1.5）", "无外部权重；CPU 确定性（法向相似 ρ → 反向单调对数决策 → 多级 MLS-jet 投影 → 指数权补丁拼接）", "chamfer, p2p_mse, point_ratio, rho_mean, stage_mean, elapsed_ms"],
        ],
    ))
    b.append(E.h2(2, "职责与源码地图"))
    b.append(E.table(
        ["文件", "职责"],
        [
            ["<code>algorithms/pcdv_denoise/DenoiseProvider.cpp</code>", "7 个 C ABI 导出；算法清单与 6 份参数 schema JSON；<code>pcdv_algo_execute</code> 分派与 DMR / ScoreDenoise / Upsample 的模型回退；汇总指标与 <code>log_text</code>"],
            ["<code>algorithms/pcdv_denoise/AlgoDmr.*</code>", "DMR-Denoise 推理：1024 点 patch、上层按 <code>chunk_points</code> 分块，返回实际 backend / device"],
            ["<code>algorithms/pcdv_denoise/AlgoScoreDenoise.* / AlgoUpsample.*</code>", "score 场去噪与学习型上采样入口；无权重时返回 <code>NO_MODEL</code> 触发 Provider 回退"],
            ["<code>algorithms/pcdv_denoise/AlgoSor.* / AlgoRor.*</code>", "SOR / ROR 经典基线，纯 CPU 确定性实现"],
            ["<code>algorithms/pcdv_denoise/AlgoDsNet.*</code>", "DSNet 解析移植：单位球归一、FPS 补丁、法向相似 ρ、反向单调对数决策 Γ、多级 MLS-jet 投影（法向门控 + 色散保边）、指数权补丁拼接（详见 <code>docs/dsnet.md</code>）"],
            ["<code>algorithms/pcdv_denoise/DenoiseMetrics.*</code>", "统一去噪指标：chamfer、p2p_mse、point_ratio"],
            ["<code>app/DenoisePageController.*</code>", "去噪页签动作：<code>compare.denoise</code>（切 Split 并排）、<code>data.train.denoise</code>（选择训练集目录）、<code>data.noise.denoise</code>（对选中点云叠加高斯噪声 N(0,0.004²)，seed 20261206，命名「· 合成噪声」）"],
            ["<code>app/AlgorithmPageController.*</code>", "四方向共享基类：算法切换、schema 表单、输入校验、后台执行、结果入场景、指标展示、布局联动"],
            ["<code>app/AlgoJobRunner.*</code>", "后台线程执行、取消令牌、结果回传"],
        ],
    ))
    b.append(E.h2(3, "接口契约与指标口径"))
    b.append(E.table(
        ["指标", "定义", "方向", "备注"],
        [
            ["<code>point_ratio</code>", "输出点数 / 输入点数", "—", "去噪通常 <1；上采样 = factor；SOR/ROR 反映保留比例"],
            ["<code>chamfer</code>", "输出点云与参考（次级输入或 GT）的双向最近邻平均距离", "越低越好", "无 GT 时仅作自评估（MetricsPanel 标注「无 GT，仅自评估」）"],
            ["<code>p2p_mse</code>", "点对点均方误差", "越低越好", "同上"],
            ["<code>elapsed_ms</code>", "DLL 内 execute 墙钟耗时（毫秒）", "越低越好", "每次执行写入 metrics_json"],
        ],
    ))
    b.append(E.code("""// metrics_json 结构（所有算法一致）
{
  "algorithm_id": "denoise.dmrdenoise",
  "params": { "chunk_points": 250000, "device_mode": "auto" },
  "device": { "backend": "ort", "device": "cpu" },     // 回退 / 经典算法时为 classic / cpu
  "data":   { "points_in": 3000, "points_out": 3000 },
  "metrics": [
    { "key": "point_ratio", "value": 1.0, "unit": "ratio", "higher_is_better": false },
    ...
  ],
  "thresholds": { ... }                                 // 来自 model.json，供 MetricsPanel 判定达标 / 超标
}"""))
    b.append(E.h2(4, "静态结构：类图"))
    b.append(E.fig_diagram(P, d_class, "1", "去噪模块类图（UML Class Diagram）", E.UML_LEGEND_CLASS))
    b.append(E.h2(5, "动态行为：DMR-Denoise 执行与对比时序"))
    b.append(E.fig_diagram(P, d_seq, "2", "DMR-Denoise 执行与前后对比时序（UML Sequence Diagram）"))
    b.append(E.h2(6, "处理流程：分派、回退与指标汇总"))
    b.append(E.p("所有算法入口先做统一校验，再按 <code>algorithm_id</code> 分派。DL 算法返回 <code>PCDV_ERR_NO_MODEL</code> 或 <code>PCDV_ERR_BACKEND_UNAVAILABLE</code> 时，Provider 释放已分配输出、调用对应经典基线并把回退说明写入 <code>log_text</code>；指标中的 backend / device 快照如实记录真实执行路径（回退后为 <code>classic / cpu</code>）。"))
    b.append(E.fig_diagram(P, d_act, "3", "pcdv_algo_execute 去噪分派与回退活动流程（UML Activity Diagram）"))
    b.append(E.h2(7, "交互与状态：去噪实验工作流"))
    b.append(E.fig_diagram(P, d_state, "4", "去噪实验工作流状态图（UML State Machine Diagram）"))
    b.append(E.h2(8, "输入准备辅助"))
    b.append(E.ul([
        "<strong>训练集</strong>（<code>data.train.denoise</code>）：选择训练集目录并在状态栏提示当前训练集路径，用于记录实验配置；本版本不包含训练管道。",
        "<strong>合成噪声</strong>（<code>data.noise.denoise</code>）：复制当前选中点云并叠加高斯噪声 N(0, 0.004²)（固定种子 20261206），生成命名带「· 合成噪声」的新实体并自动选中，便于在没有真实噪声样例时验证去噪效果与指标变化。",
        "<strong>外置 GT</strong>：<code>PcdvAlgoRequest.secondary</code> 可携带参考点云或真值；<code>secondary.scalar</code> 前 16 个浮点可携带配准真值矩阵（由配准算法使用）。",
    ]))
    b.append(E.h2(9, "设计决策与权衡"))
    b.append(E.table(
        ["决策", "理由 / 权衡"],
        [
            ["DMR 失败回退 SOR 而非直接报错", "保持「任何机器上都能跑完闭环」；同时在 log_text 与 Console 明示回退，避免误当模型精度"],
            ["ScoreDenoise / Upsample 回退到与语义最接近的基线（ROR / 几何细分）", "回退结果仍满足算法契约（上采样输出点数 = factor × 输入）"],
            ["分块参数 <code>chunk_points</code> 对所有算法暴露", "统一参数表单风格；大点云避免一次性占满显存"],
            ["指标统一由 Provider 计算并写入 metrics_json", "UI 不重复实现指标口径；CSV 导出与并排对比天然一致"],
            ["去噪结果在 Split 布局下固定放入 <code>viewports[1]</code>", "左视口保留原输入、右视口显示结果，形成稳定对比约定"],
        ],
    ))
    pages.append((f"modules/{SLUG}/design.html", E.module_page(
        SLUG, "design",
        "pcdv_denoise.dll 的 5 个去噪 / 上采样算法、回退链、统一指标口径与去噪页签控制器的设计。",
        ["pcdv_denoise", "DMR-Denoise", "SOR", "ROR", "PU-Net", "DenoisePageController"],
        "\n".join(b))))

    # ------------------------------------------------------------------
    # 使用指南
    # ------------------------------------------------------------------
    g = []
    g.append(E.p("点云去噪页签用于验证 3 个学习型去噪算法与 2 个经典基线：选算法、选输入点云、调参数、执行推理，然后在双视口中对比原图与结果，并从右侧指标面板读出结论。"))
    g.append(E.h2(1, "进入页签与准备输入"))
    g.append(E.ol([
        "先在「文件」页签导入一份点云（例如 <code>samples/cube_rgb.asc</code> 或 <code>samples/sphere_noisy.txt</code>）。",
        "点击 Ribbon「点云去噪」页签或按数字键 <code>2</code> 进入。平台自动切换到左右双视口：左视口显示原始输入，右视口预留给去噪结果。",
        "在「算法选择」下拉框选择算法（默认 DMR-Denoise）。点「算法说明」可查看算法描述与配置提示。",
        "在左侧数据树选中要处理的点云实体；选中后它成为当前输入，左视口显示该点云。",
    ], "steps"))
    g.append(E.fig_shot(P, "06_denoise_ready.png", "1", "去噪页签就绪状态：算法选择 DMR-Denoise、ONNX Runtime 后端、Split 双视口（左原图）、右侧参数表单（单块点数 250000 / 设备 auto）与待执行结论区"))
    g.append(E.h2(2, "算法与参数"))
    g.append(E.table(
        ["算法", "参数", "默认 / 范围", "说明"],
        [
            ["DMR-Denoise", "单块点数 chunk_points", "250000（32768–1000000）", "大点云分块大小，影响显存峰值与吞吐"],
            ["DMR-Denoise", "设备 device_mode", "auto（auto / gpu / cpu）", "auto 优先 GPU，无 GPU 自动落 CPU"],
            ["ScoreDenoise", "ROR 邻域点数 knn / 半径倍数 radius_mul", "8（3–64） / 2.0（0.1–5）", "回退 ROR 基线时使用；chunk_points 同上"],
            ["PU-Net 上采样", "上采样倍数 factor / 邻域点数 knn / 切向平滑系数 smoothing", "2（2–8） / 6（3–16） / 0.3（0.0–1.0）", "factor 决定输出点数倍增；无权重时走几何细分"],
            ["SOR", "邻域点数 knn / 标准差倍数 std_mul", "20（4–200） / 2.0（0.1–5）", "kNN 平均距离超过 μ+std_mul·σ 的点判为离群"],
            ["ROR", "邻域点数 knn / 半径倍数 radius_mul", "8（3–64） / 2.0（0.1–5）", "k 近邻距离超过 μ+radius_mul·σ 的点判为离群"],
        ],
    ))
    g.append(E.p("参数表单由算法 DLL 的 <code>pcdv_param_schema</code> 动态生成，切换算法时字段与范围即时刷新；右侧同时选择推理后端（默认 ONNX Runtime，可切换 LibTorch / TensorRT / Open3D-ML，后端不可用时状态灯灰显）。"))
    g.append(E.h2(3, "执行推理与查看结果"))
    g.append(E.ol([
        "点击 Ribbon「去噪推理」主按钮（或使用智能助手输入「去噪推理」）。按钮变为运行态，「中止」按钮可用，状态栏显示「推理中」。",
        "推理在后台线程执行，UI 保持可交互；需要停止时按 <code>Esc</code> 或点「中止」。",
        "完成后在左侧数据树「结果」分组出现新实体（名称形如 <code>cube_rgb.asc · denoise.dmrdenoise</code>）；该结果同时显示在右视口，左视口保留原图。",
        "右侧「指标」区显示结论（绿色「已出结果」或红色超标项）、backend / device 快照、以及指标明细（<code>point_ratio</code>、<code>chamfer</code>、<code>p2p_mse</code>、<code>elapsed_ms</code>）。",
        "点击「生成对比视图」（compare.denoise）可再次对齐双视口对比；点击「评估指标」（eval.denoise）查看阈值提示。",
    ], "steps"))
    g.append(E.fig_shot(P, "07_denoise_result.png", "2", "DMR-Denoise 执行完成：结果实体出现在数据树「结果」分组并显示在右视口，右侧显示结论与指标明细"))
    g.append(E.h2(4, "指标解读"))
    b = E.table(
        ["指标", "含义", "如何判断"],
        [
            ["point_ratio", "输出点数 / 输入点数", "去噪会剔除离群点，比值略小于 1；上采样应约等于 factor"],
            ["chamfer", "输出与参考点云的双向最近邻平均距离（mm）", "越低越接近参考；无 GT 时为自评估参考值"],
            ["p2p_mse", "点对点均方误差", "越低越好，用于同数据不同算法横向比较"],
            ["elapsed_ms", "执行耗时（ms）", "越低越好；用于比较不同后端 / 设备"],
        ],
    )
    g.append(b)
    g.append(E.callout("无 GT 时的指标", E.p("如果当前场景没有提供参考点云 / 真值，指标面板会标注「无 GT，仅自评估」。此时 chamfer / p2p_mse 只反映与自身输入的关系，适合比较同一输入上不同算法的相对变化，不能当作精度结论。"), "warn"))
    g.append(E.h2(5, "辅助功能与回退提示"))
    g.append(E.ul([
        "<strong>合成噪声</strong>：在数据准备面板点击「合成噪声」，对选中点云叠加固定种子高斯噪声生成新实体（名称带「· 合成噪声」），便于在干净样例上验证去噪效果。",
        "<strong>训练集</strong>：点击「训练集」选择目录，用于在实验记录中标明训练数据来源（本版本不执行训练）。",
        "<strong>回退提示</strong>：DMR-Denoise 在模型或后端不可用时回退 SOR 基线；ScoreDenoise 回退 ROR；PU-Net 回退几何细分。回退信息会出现在 Console 日志（<code>Ctrl+`</code> 展开）中，并以「已回退」明示；指标快照记录实际的 <code>backend / device</code>。",
        "<strong>取消任务</strong>：运行中可按 <code>Esc</code> 或点击「中止」，DLL 在分块边界轮询取消标记并返回 <code>PCDV_ERR_ABORTED</code>。",
    ]))
    g.append(E.callout("常见问题", E.ul([
        "<strong>提示「请先选择输入点云」？</strong> 在左侧数据树选中一个点云实体（深度图与结果实体也可作为输入，但必须是点云类型）。",
        "<strong>结果没出现在右视口？</strong> 确认当前处于双视口布局（可点击悬浮层「布局 → 双」或再次点「生成对比视图」）。",
        "<strong>指标显示超标（红色）？</strong> 指标阈值来自对应 <code>models/<algo>/<ver>/model.json</code>；检查数据是否与阈值标定匹配。",
        "<strong>推理很慢？</strong> 降低「单块点数」、确认后端选择的是 CPU / GPU 与预期一致；大点云可先降低 LOD 点预算只影响显示不影响计算。",
    ]), "warn"))
    pages.append((f"modules/{SLUG}/guide.html", E.module_page(
        SLUG, "guide",
        "如何使用点云去噪页签：选择算法与输入、调整参数、执行推理、在双视口对比结果并解读指标，含真实截图。",
        ["DMR-Denoise", "SOR", "ROR", "上采样", "双视口对比"],
        "\n".join(g))))
    return pages
