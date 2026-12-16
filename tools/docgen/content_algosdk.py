# -*- coding: utf-8 -*-
"""模块 08：算法 SDK 与插件契约（algo-sdk）。"""

from . import engine as E

SLUG = "algo-sdk"
P = "../../"


def build():
    pages = []
    d_class = E.class_diagram(
        f"{SLUG}-class", "算法 SDK 与插件契约类图",
        classes=[
            dict(name="PcdvAlgoApi.h", stereotype="C ABI · 7 导出", attrs=[
                "pcdv_algo_abi_version() : uint32_t（=1）",
                "pcdv_provider_id() : const char*",
                "pcdv_list_algorithms() : const char*（JSON 数组）",
                "pcdv_param_schema(algo_id) : const char*"],
                methods=[
                    "pcdv_algo_execute(req, out) : PcdvStatus",
                    "pcdv_algo_free_output(out) : void",
                    "pcdv_provider_selftest(model_dir, report, cap) : PcdvStatus"]),
            dict(name="PcdvAlgoTypes.h", stereotype="POD + static_assert", attrs=[
                "PcdvStatus（4B）：OK/INVALID_ARG/NO_MODEL/BACKEND_UNAVAILABLE/EXEC_FAILED/ABORTED",
                "PcdvDevice（4B）：Auto/CPU/GPU",
                "PcdvPointBuffer（40B）：xyz/normals/scalar/labels/count",
                "PcdvImageBuffer（24B）：depth/width/height",
                "PcdvAlgoRequest（184B）：input/secondary/depth/ctx/params/algo_id/…",
                "PcdvJobContext（48B）：cancel/progress/log_text/model_dir/model_version/…",
                "PcdvAlgoOutput（112B）：result/secondary/active_learning/reflow/metrics_json/log_text/…"],
                methods=[]),
            dict(name="AlgoProvider", stereotype="主程序侧 · QLibrary", attrs=[
                "m_lib : unique_ptr<QLibrary>", "m_loaded / m_providerId / m_dllPath"],
                methods=[
                    "+ load(dllPath, errText) : bool（校验 abi_version + provider_id）",
                    "+ listAlgorithmsJson() : QString", "+ paramSchema(algoId) : QString",
                    "+ execute(req, out) : PcdvStatus", "+ freeOutput(out) : void",
                    "+ selftest(modelDir, report) : PcdvStatus"]),
            dict(name="ProviderRegistry", stereotype="«singleton» · 主程序侧", attrs=[
                "m_providers : QList<shared_ptr<AlgoProvider>>", "m_algos : QList<AlgoMeta>"],
                methods=[
                    "+ instance() / scanPlugins(pluginsDir)", "+ algorithmsByKind(kind) / allAlgorithms()",
                    "+ findAlgorithm(algoId) : const AlgoMeta*", "+ paramSchema(algoId) : QString",
                    "+ runSelftests(modelDir) : QString", "+ providerFor(algoId) : shared_ptr<AlgoProvider>"]),
            dict(name="AlgoMeta", stereotype="«struct»", attrs=[
                "id / name / kind / type / description / backend", "needsSecondary / paramSchemaRef / modelDir",
                "providerDll / metrics / paramSchemaJson"], methods=[]),
            dict(name="AlgoOutput", stereotype="DLL 侧 · algo_common", attrs=["out : PcdvAlgoOutput*"],
                methods=[
                    "+ initOutput(out) / freeOutput(out)", "+ allocXyz(count) / allocScalar(count) / allocLabels(count)",
                    "+ makeMetricsJson(algoId, paramsJsonObj, metrics, …)", "+ setCStr(field, text)"]),
            dict(name="AlgoValidate", stereotype="DLL 侧 · algo_common", attrs=[],
                methods=[
                    "+ validateRequest(req, out) : PcdvStatus", "+ cancelled(req) : bool",
                    "+ reportProgress(req, ratio, stage)", "+ algoIdMatches(algoId, kind) : bool"]),
            dict(name="AlgoInfer / AlgoModelScan", stereotype="DLL 侧 · algo_common", attrs=[
                "ensureModelsScanned(req)：按 ctx.model_dir 幂等扫描"],
                methods=[
                    "+ loadSotaBackend(req, algoId, usedBackend, usedDevice, err) : IInferenceBackend*",
                    "+ inferHostF32(be, in, shape, out, …) : PcdvStatus"]),
            dict(name="四个 Provider 插件", stereotype="pcdv_*.dll", attrs=[
                "pcdv_denoise.dll：denoise（5 算法）", "pcdv_register.dll：register（3 算法）",
                "pcdv_defect.dll：defect（7 算法）", "pcdv_measure.dll：measure（2 算法）"], methods=[]),
        ],
        relations=[
            dict(a="AlgoProvider", b="PcdvAlgoApi.h", kind="dependency", label="dlsym 七个导出"),
            dict(a="ProviderRegistry", b="AlgoProvider", kind="composition", label="拥有", m1="1", m2="0..*"),
            dict(a="ProviderRegistry", b="AlgoMeta", kind="composition", label="聚合目录", m1="1", m2="0..*"),
            dict(a="ProviderRegistry", b="ProviderRegistry", kind="association", label="按 algoId 路由"),
            dict(a="PcdvAlgoApi.h", b="PcdvAlgoTypes.h", kind="dependency", label="参数 / 返回类型"),
            dict(a="四个 Provider 插件", b="PcdvAlgoApi.h", kind="realization", label="导出实现"),
            dict(a="四个 Provider 插件", b="AlgoOutput", kind="dependency"),
            dict(a="四个 Provider 插件", b="AlgoValidate", kind="dependency"),
            dict(a="四个 Provider 插件", b="AlgoInfer / AlgoModelScan", kind="dependency"),
        ],
        notes=[dict(name="n1", text="ABI 版本 = 1。POD 布局由 static_assert 固化：\nRequest 184B / PointBuffer 40B / ImageBuffer 24B /\nJobContext 48B / Output 112B；\n输出内存由 DLL 分配，主程序只能通过\npcdv_algo_free_output 归还（禁止跨 CRT free）。", attach="PcdvAlgoTypes.h")],
    )
    d_seq = E.sequence_diagram(
        f"{SLUG}-seq", "插件加载握手、同步执行与自检时序",
        participants=[
            dict(id="app", label="main / MainWindow", kind="actor"),
            dict(id="reg", label="ProviderRegistry", kind="object"),
            dict(id="prov", label="AlgoProvider", kind="object"),
            dict(id="dll", label="pcdv_*.dll", kind="component"),
            dict(id="run", label="AlgoJobRunner（工作线程）", kind="component"),
        ],
        steps=[
            ("msg", "app", "reg", "scanPlugins(\"out/bin/plugins\")", "sync"),
            ("activate", "reg"),
            ("msg", "reg", "reg", "遍历 pcdv_*.dll，逐个构造 AlgoProvider 并 load()", "self"),
            ("msg", "reg", "prov", "load(dllPath, errText)", "sync"),
            ("msg", "prov", "dll", "QLibrary::load → resolve 7 个符号", "sync"),
            ("msg", "prov", "dll", "pcdv_algo_abi_version() 与 pcdv_provider_id()", "sync"),
            ("msg", "dll", "prov", "abi=1, provider_id=\"pcdv_denoise\"", "reply"),
            ("msg", "prov", "dll", "pcdv_list_algorithms() → JSON 数组", "sync"),
            ("msg", "dll", "prov", "算法清单元信息", "reply"),
            ("msg", "prov", "reg", "true（失败则 WARN 写入 Console 并跳过该 DLL）", "reply"),
            ("msg", "reg", "app", "算法目录就绪（Ribbon 下拉 / 参数表单数据源）", "reply"),
            ("deactivate", "reg"),
            ("msg", "app", "run", "execute(algoId, req)（点击「开始执行」）", "async"),
            ("msg", "run", "reg", "providerFor(algoId) → 共享 AlgoProvider", "sync"),
            ("msg", "run", "prov", "execute(&req, &out)", "sync"),
            ("msg", "prov", "dll", "pcdv_algo_execute(&req, &out)", "sync"),
            ("activate", "dll"),
            ("msg", "dll", "dll", "validateRequest → ensureModelsScanned → 算法执行（可 cancelled / reportProgress）", "self"),
            ("msg", "dll", "prov", "PcdvStatus + out（DLL 堆分配 xyz/scalar/labels/metrics_json/log_text）", "reply"),
            ("msg", "prov", "run", "状态码 + PcdvAlgoOutput", "reply"),
            ("msg", "run", "app", "结果转 AlgorithmResult → SceneDocument 入库实体 + 指标面板", "async"),
            ("msg", "run", "prov", "freeOutput(&out)（唯一合法释放通道）", "sync"),
            ("msg", "prov", "dll", "pcdv_algo_free_output(&out)", "sync"),
            ("deactivate", "dll"),
            ("msg", "app", "reg", "可选：runSelftests(modelDir)（启动 --selftest）", "sync"),
            ("msg", "reg", "prov", "selftest(modelDir, report) → pcdv_provider_selftest", "sync"),
            ("msg", "prov", "reg", "报告文本；聚合为「[provider_id] status=N」逐段输出", "reply"),
        ],
    )
    d_act = E.activity_diagram(
        f"{SLUG}-activity", "请求校验与错误码返回流程",
        nodes=[
            dict(id="s", label="", kind="start"),
            dict(id="n0", label="pcdv_algo_execute(req, out) 入口"),
            dict(id="n1", label="req / out 非空，且 out 已由 initOutput 初始化？", kind="decision"),
            dict(id="e1", label="返回 INVALID_ARG（1）"),
            dict(id="n2", label="req->algo_id 属于本 provider 且与 kind 匹配？", kind="decision"),
            dict(id="e2", label="返回 INVALID_ARG（1）"),
            dict(id="n3", label="input.count > 0 且 xyz 非空？", kind="decision"),
            dict(id="e3", label="返回 INVALID_ARG（1）"),
            dict(id="n4", label="算法需要 secondary / depth 且已提供？", kind="decision"),
            dict(id="e4", label="返回 INVALID_ARG（1）"),
            dict(id="n5", label="params_json 可解析并夹紧到 schema 范围？", kind="decision"),
            dict(id="n6", label="使用默认值 / 夹紧并记录 warning"),
            dict(id="n7", label="ensureModelsScanned(req) 幂等扫描模型目录"),
            dict(id="n8", label="算法执行（分块；周期检查 cancelled → 返回 ABORTED(5)）"),
            dict(id="n9", label="DL 后端可用？", kind="decision"),
            dict(id="n10", label="推理执行；模型缺失 NO_MODEL(2)、后端不可用 BACKEND_UNAVAILABLE(3)"),
            dict(id="n11", label="回退经典基线并在 log_text 写明「已回退」"),
            dict(id="n12", label="成功：写 result / metrics_json / log_text，返回 OK(0)"),
            dict(id="e", label="", kind="end"),
            dict(id="e9", label="", kind="end"),
            dict(id="note", label="任何异常在 DLL 内捕获并转成\nEXEC_FAILED(4)，不跨 ABI 抛异常；\n输出只在返回 OK 时有效。", kind="note"),
        ],
        edges=[
            ("s", "n0"), ("n0", "n1"),
            ("n1", "e1", "否"), ("n1", "n2", "是"),
            ("n2", "e2", "否"), ("n2", "n3", "是"),
            ("n3", "e3", "否"), ("n3", "n4", "是"),
            ("n4", "e4", "否"), ("n4", "n5", "是"),
            ("n5", "n6", "否"), ("n5", "n7", "是"), ("n6", "n7"),
            ("n7", "n8"), ("n8", "n9"),
            ("n9", "n10", "是"), ("n9", "n11", "否（无权重 / 后端不可用）"),
            ("n10", "n12", "成功"), ("n10", "n11", "失败则回退"),
            ("n11", "n12"), ("n12", "e"),
            ("e1", "e9"), ("e2", "e9"), ("e3", "e9"), ("e4", "e9"),
            ("e9", "note", "", "dashed"),
        ],
    )
    d_state = E.state_diagram(
        f"{SLUG}-state", "DLL 生命周期与模型扫描幂等状态图",
        states=[
            dict(id="s0", label="", kind="start"),
            dict(id="file", label="plugins/pcdv_*.dll 位于磁盘"),
            dict(id="loaded", label="QLibrary 已加载\n符号解析完成"),
            dict(id="verified", label="ABI 校验通过\n（abi_version=1，provider_id 非空）"),
            dict(id="registered", label="已注册\n（AlgoMeta 进入目录，schema 可惰性拉取）"),
            dict(id="running", label="执行中\n（工作线程内，同步调用）"),
            dict(id="scanned", label="模型目录已扫描\n（m_scanned = true，幂等）"),
            dict(id="rejected", label="加载失败\n（WARN 写入 Console，跳过）"),
        ],
        transitions=[
            ("s0", "file", "启动 ProviderRegistry::scanPlugins"),
            ("file", "loaded", "QLibrary::load + resolve"),
            ("loaded", "rejected", "导出缺失 / load 失败"),
            ("loaded", "verified", "abi_version == 1"),
            ("verified", "rejected", "ABI 或 provider_id 不符"),
            ("verified", "registered", "pcdv_list_algorithms 解析入库"),
            ("registered", "running", "execute / selftest"),
            ("running", "registered", "返回状态码并 freeOutput"),
            ("running", "scanned", "首次 ensureModelsScanned(modelDir)"),
            ("scanned", "scanned", "后续调用直接返回（同一 / 同一目录幂等）"),
            ("scanned", "running", "下一次 execute"),
        ],
    )

    b = []
    b.append(E.p("算法 SDK 是主程序与四个算法 DLL 之间的唯一契约面：一组纯 C ABI 导出函数、一组固定布局的 POD 结构体，以及薄薄的主程序侧加载器（<code>AlgoProvider / ProviderRegistry</code>）与 DLL 侧公共助手（<code>algo_common</code>）。它保证“换实现不换边界”：任何算法都可以独立编译成 DLL，主程序不重新链接；任何越界都被收敛成 <code>PcdvStatus</code> 返回码。"))
    b.append(E.h2(1, "设计目标"))
    b.append(E.ul([
        "<strong>C ABI 稳定</strong>：仅 7 个 <code>PCDV_API</code> 导出函数与 POD 参数，无 STL / Qt / 异常跨边界；ABI 版本号 = 1，<code>static_assert</code> 固化字段偏移与结构体大小。",
        "<strong>内存归属清晰</strong>：输出缓冲区只在 DLL 内分配，主程序只能调用 <code>pcdv_algo_free_output</code> 归还，避免跨 CRT <code>free</code>。",
        "<strong>插件即目录</strong>：<code>ProviderRegistry::scanPlugins</code> 扫描 <code>plugins/pcdv_*.dll</code>，握手校验后解析 <code>pcdv_list_algorithms</code> 聚合为算法目录，Ribbon 算法下拉与参数表单完全由它驱动。",
        "<strong>统一校验与回退</strong>：<code>algo_common</code> 把参数校验、取消/进度上报、SOTA 模型加载与回退、指标 JSON 生成等重复逻辑集中，四个 DLL 只写算法本体。",
        "<strong>可自检</strong>：每个 DLL 实现 <code>pcdv_provider_selftest</code>，聚合为 <code>pcdv.exe --selftest</code>，在无 GUI 环境验证四 DLL 的加载、模型可见性与最小执行链路。",
    ]))
    b.append(E.h2(2, "七导出 C ABI 契约"))
    b.append(E.code("""PCDV_API uint32_t    pcdv_algo_abi_version(void);                          // 固定返回 1\nPCDV_API const char* pcdv_provider_id(void);                              // 如 "pcdv_denoise"\nPCDV_API const char* pcdv_list_algorithms(void);                          // JSON 数组（AlgoMeta 字段）\nPCDV_API const char* pcdv_param_schema(const char* algo_id);              // 参数表 JSON，驱动 UI 表单\nPCDV_API PcdvStatus  pcdv_algo_execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out); // 同步执行\nPCDV_API void        pcdv_algo_free_output(PcdvAlgoOutput* out);          // 唯一合法释放通道\nPCDV_API PcdvStatus  pcdv_provider_selftest(const char* model_dir, char* report, size_t cap);"""))
    b.append(E.table(
        ["POD 结构体", "大小", "关键字段（偏移由 static_assert 锁定）"],
        [
            ["<code>PcdvStatus</code> / <code>PcdvDevice</code>", "4B / 4B", "OK=0, INVALID_ARG=1, NO_MODEL=2, BACKEND_UNAVAILABLE=3, EXEC_FAILED=4, ABORTED=5；Auto / CPU / GPU"],
            ["<code>PcdvPointBuffer</code>", "40B", "xyz@0, normals@8, scalar@16, labels@24, count@32"],
            ["<code>PcdvImageBuffer</code>", "24B", "depth@0（uint16_t*）, width, height（可选单位 / id 字段）"],
            ["<code>PcdvAlgoRequest</code>", "184B", "algo_id, input, secondary, depth, device, ctx, params_json 等"],
            ["<code>PcdvJobContext</code>", "48B", "cancel（原子标志）、progress 回调、log_text/model_dir/model_version、host 用户数据"],
            ["<code>PcdvAlgoOutput</code>", "112B", "result、secondary、active_learning_cloud、reflow、metrics_json、log_text、device 快照"],
        ],
    ))
    b.append(E.h2(3, "主程序侧与 DLL 侧结构"))
    b.append(E.table(
        ["层", "组件", "职责"],
        [
            ["主程序侧", "<code>algo_sdk/AlgoProvider.*</code>", "封装 <code>QLibrary</code>：<code>load()</code> 解析 7 符号并校验 ABI；包装 <code>execute / freeOutput / selftest / listAlgorithmsJson / paramSchema</code>，失败以 <code>bool / PcdvStatus</code> 返回"],
            ["主程序侧", "<code>algo_sdk/ProviderRegistry.*</code>", "单例：<code>scanPlugins(dir)</code>、<code>algorithmsByKind(kind)</code>、<code>allAlgorithms()</code>、<code>findAlgorithm(id)</code>、<code>paramSchema(id)</code>（惰性拉取缓存）、<code>providerFor(id)</code>、<code>runSelftests(modelDir)</code>"],
            ["DLL 侧", "<code>algorithms/algo_common/AlgoOutput.*</code>", "<code>initOutput / freeOutput / allocXyz / allocScalar / allocLabels / makeMetricsJson / setCStr</code>"],
            ["DLL 侧", "<code>AlgoValidate.*</code>", "<code>validateRequest(req, out)</code>（返回 INVALID_ARG 并写 log_text）、<code>cancelled(req)</code>、<code>reportProgress(req, ratio, stage)</code>、<code>algoIdMatches(algo_id, kind)</code>"],
            ["DLL 侧", "<code>AlgoInfer.h / AlgoModelScan.*</code>", "<code>loadSotaBackend(req, algoId, usedBackend, usedDevice, err)</code>（内部调用 <code>InferenceManager::load</code>）、<code>inferHostF32</code>（主机端张量 ↔ <code>TensorView</code>）、<code>ensureModelsScanned(req)</code> 幂等扫描模型目录"],
            ["四个插件", "<code>algorithms/pcdv_{denoise,register,defect,measure}/</code>", "各自实现 7 导出（Provider.cpp）+ 算法类 + 指标构建器；通过 <code>CMake</code> 输出到 <code>out/bin/plugins/</code>"],
        ],
    ))
    b.append(E.h2(4, "静态结构：类图"))
    b.append(E.fig_diagram(P, d_class, "1", "算法 SDK 与插件契约类图（UML Class Diagram）", E.UML_LEGEND_CLASS))
    b.append(E.h2(5, "动态行为：加载握手、执行与自检时序"))
    b.append(E.fig_diagram(P, d_seq, "2", "插件加载握手、同步执行与自检时序（UML Sequence Diagram）"))
    b.append(E.h2(6, "请求校验与错误码流程"))
    b.append(E.fig_diagram(P, d_act, "3", "请求校验与错误码返回活动流程（UML Activity Diagram）"))
    b.append(E.h2(7, "状态机：DLL 生命周期与模型扫描幂等"))
    b.append(E.fig_diagram(P, d_state, "4", "DLL 生命周期与模型扫描幂等状态图（UML State Machine Diagram）"))
    b.append(E.h2(8, "返回码与约定"))
    b.append(E.table(
        ["返回码", "值", "典型触发", "调用方动作"],
        [
            ["<code>PCDV_OK</code>", "0", "执行成功，输出有效", "读取输出并入库实体 / 指标面板"],
            ["<code>PCDV_INVALID_ARG</code>", "1", "空指针、未知 algo_id、缺少输入/辅助点云/深度图、空提示词等", "弹出 WARN / 提示修正参数；<code>log_text</code> 说明缺少项"],
            ["<code>PCDV_NO_MODEL</code>", "2", "算法需要权重但模型目录中无可用 <code>ModelSpec</code>", "SOTA 算法通常已内部回退基线；直返时按错误提示"],
            ["<code>PCDV_BACKEND_UNAVAILABLE</code>", "3", "四后端均不可用或加载失败", "同上：调用方决定回退基线或报错"],
            ["<code>PCDV_EXEC_FAILED</code>", "4", "算法内部异常 / 空结果", "弹出错误并写 Console；不产生实体"],
            ["<code>PCDV_ABORTED</code>", "5", "用户点击取消，<code>cancelled(req)</code> 检出", "状态栏显示已取消，不产生实体"],
        ],
    ))
    b.append(E.h2(9, "扩展新算法的约定"))
    b.append(E.ol([
        "在对应 <code>algorithms/pcdv_&lt;kind&gt;/</code> 下新增算法类（实现 <code>run / metrics</code>）与参数表条目（<code>paramSchema</code> 增加字段与范围）。",
        "在 <code>list_algorithms</code> 中追加 <code>AlgoMeta</code>（id、name、kind、type、backend、metrics、needsSecondary 等），<code>execute</code> 按 <code>algo_id</code> 分派。",
        "若为学习型算法：通过 <code>algo_common/AlgoInfer.h</code> 的 <code>loadSotaBackend</code> 接入 <code>InferenceManager</code>，失败时回退确定性基线并在 <code>log_text</code> 写明；在 <code>models/&lt;algo_id&gt;/&lt;version&gt;/model.json</code> 声明清单。",
        "同步更新文档：<code>docs/modules/&lt;模块&gt;/design.html</code> 与 <code>guide.html</code>（由 <code>tools/docgen/content_&lt;模块&gt;.py</code> 生成），以及 <code>docs/architecture.html</code> 中涉及的算法表与契约。",
        "运行 <code>scripts/build.sh --clean</code> 后执行 <code>pcdv.exe --selftest</code> 与 <code>pcdv_tests.exe</code> 验证新算法注册与最小执行。",
    ], "steps"))
    b.append(E.callout("不保留历史修改记录", E.p("按项目文档约定，算法新增 / 调整时直接更新上述 HTML 的当前内容并重新生成，不追加变更日志章节。"), "info"))
    pages.append((f"modules/{SLUG}/design.html", E.module_page(
        SLUG, "design",
        "七个 C ABI 导出、POD 布局约束、主程序侧插件加载器与 DLL 侧公共助手的完整契约设计。",
        ["C ABI", "PcdvAlgoTypes", "AlgoProvider", "ProviderRegistry", "algo_common", "selftest"],
        "\n".join(b))))

    # ------------------------------------------------------------------
    # 使用指南
    # ------------------------------------------------------------------
    g = []
    g.append(E.p("算法 SDK 面向两类读者：使用 <code>pcdv.exe</code> 的验证人员（如何用 <code>--selftest</code> 与 Console 确认四个 DLL 已正确加载）和扩展算法的开发者（如何新增算法并同步维护文档）。界面中没有单独的「SDK 页面」——SDK 的可见表现是 Ribbon 里的算法下拉、参数表单、Console 日志与状态栏反馈。"))
    g.append(E.h2(1, "在界面上观察 SDK 工作"))
    g.append(E.fig_shot(P, "06_denoise_ready.png", "1", "Ribbon 算法下拉与参数表单均由 ProviderRegistry 的 AlgoMeta 与 param_schema 驱动（图为去噪页签）"))
    g.append(E.ul([
        "<strong>算法下拉</strong>：点开任一算法页签的算法选择框，列表条目来自各 DLL 的 <code>pcdv_list_algorithms</code>。",
        "<strong>参数表单</strong>：切换算法时，参数控件按该算法 <code>pcdv_param_schema</code> 动态重建，含默认值、范围与说明。",
        "<strong>Console</strong>：按 <code>Ctrl+`</code> 展开。启动时可见插件扫描与「模型注册表扫描：N 条」；执行时可见实际算法 id、状态码、回退提示。",
        "<strong>状态栏</strong>：显示当前推理后端与设备、最近一次执行结果摘要。",
    ]))
    g.append(E.fig_shot(P, "16_console.png", "2", "Console 中查看插件加载、模型扫描与执行日志"))
    g.append(E.h2(2, "命令行自检：确认四个 DLL 健康"))
    g.append(E.code("""> out\\bin\\pcdv.exe --selftest\n[pcdv_denoise] status=0\n...（denoise 各算法最小执行摘要）...\n[pcdv_register] status=0\n...\n[pcdv_defect] status=0\n...\n[pcdv_measure] status=0\n..."""))
    g.append(E.ul([
        "程序先扫描 <code>out/bin/plugins/</code> 下所有 <code>pcdv_*.dll</code> 并校验 ABI，再扫描 <code>models/</code>，最后逐个调用 <code>pcdv_provider_selftest</code>。",
        "每个 DLL 输出形如 <code>[provider_id] status=N</code> 的段落；<code>status=0</code> 表示该插件自检通过。若报告包含 <code>FAIL</code> 或任一 <code>status != 0</code>，进程返回非零退出码。",
        "自检不打开窗口，可在 CI / 无桌面会话执行；它同时验证了 DLL 加载、模型可见性与各算法最小执行路径。",
    ]))
    g.append(E.h2(3, "回归验证命令"))
    b2 = E.code("""# 1) 配置并构建（产物与缓存均在 E 盘 out/ 下）\ncmake -S . -B out\\release-build -G Ninja -DCMAKE_BUILD_TYPE=Release ^\n-DCMAKE_PREFIX_PATH="D:/Qt/6.5.3/msvc2019_64"\ncmake --build out\\release-build\n\n# 2) 单元测试（43 项）\nout\\bin\\pcdv_tests.exe\n\n# 3) 四 DLL 自检（status=0）\nout\\bin\\pcdv.exe --selftest\n\n# 4) 无头 UI 验收（19/20 项通过基线）\nout\\bin\\pcdv.exe --uitest\n\n# 5) 重新采集 UI 截图（供本套文档使用）\nout\\bin\\pcdv.exe --docshots=docs\\assets\\screenshots\n\n# 6) 重新生成全部 HTML 文档\npython tools\\docgen\\build_docs.py""")
    g.append(b2)
    g.append(E.h2(4, "如何新增一个算法（并维护文档）"))
    g.append(E.ol([
        "在 <code>algorithms/pcdv_&lt;kind&gt;/</code> 下实现算法类，补齐参数 schema、指标构建与回退策略。",
        "把新算法加入该 DLL 的 <code>list_algorithms</code> 与 <code>execute</code> 分派；学习型算法通过 <code>loadSotaBackend</code> 接入推理层并准备 <code>models/&lt;algo_id&gt;/&lt;version&gt;/model.json</code>。",
        "重新构建后运行 <code>pcdv.exe --selftest</code> 与 <code>pcdv_tests.exe</code>，确认新算法出现在输出与界面算法下拉中。",
        "更新对应 <code>tools/docgen/content_&lt;模块&gt;.py</code> 中的类图、时序图、参数表与指南文字，执行 <code>python tools\\docgen\\build_docs.py</code> 重新生成 <code>docs/</code> 下的 HTML；如新增了算法页签或全局能力，同时更新 <code>docs/architecture.html</code> 与首页模块总览。",
    ], "steps"))
    g.append(E.callout("常见问题", E.ul([
        "<strong>Console 提示某插件加载失败？</strong> 检查该 DLL 是否在 <code>out/bin/plugins/</code>、是否与主程序同为 x64 Release、ABI 版本是否为 1；失败插件会被跳过，其余插件继续可用。",
        "<strong>界面算法列表少了某个算法？</strong> 以 <code>--selftest</code> 输出为准：若插件段落缺失，说明 DLL 未扫描到或 ABI 校验未通过。",
        "<strong>参数改了但界面没变？</strong> 参数表单来自 <code>pcdv_param_schema</code>，需确认修改的是当前算法 id 的 schema，并重新构建 DLL。",
    ]), "warn"))
    pages.append((f"modules/{SLUG}/guide.html", E.module_page(
        SLUG, "guide",
        "如何用界面与 --selftest 确认四个算法 DLL 的健康状态、执行回归验证，以及新增算法时如何同步维护文档。",
        ["--selftest", "Console", "插件", "新增算法", "回归验证"],
        "\n".join(g))))
    return pages
