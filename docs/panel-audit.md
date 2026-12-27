# 工业级 AOI 界面巡检与改造（v1.6，10 轮迭代）

> 做法：先把软件**真的跑起来**，用新增的 `--panelshots=<dir>` 逐面板切换状态截 13 张图（`out/panelshots_iter1/`），
> 对照 PolyWorks / GOM Inspect / ZEISS INSPECT / CloudCompare 一类工业计量与 AOI 软件的界面惯例逐项找差距，
> 再按 10 轮迭代把能落地的差距补上。改造后的截图在 `out/panelshots_iter1/` 与 `out/docshots_iter7/`（均为 2400×1440）。

## 1. 面板巡检（`--panelshots`）

```bash
out/bin/pcdv.exe --panelshots=out/panelshots_iter1     # 13 张功能面板截图，退出码 0 = 全部成功
```

| # | 截图 | 覆盖的面板 / 状态 |
| --- | --- | --- |
| 01 | `01_empty_state.png` | 空态：HUD 引导卡、工作上下文条、空数据树、空属性面板 |
| 02 | `02_data_tree_filter.png` | 数据树名称筛选（"flange"）、分组计数、显隐列眼睛图标、导入 Toast |
| 03 | `03_params_form.png` | 算法参数表单：参数计数、重置默认、9 个参数、空结论面板 |
| 04 | `04_result_metrics.png` | 特征抽取完成：结论/判据统计/指标读数（指标+实测 + 判据+判定）/耗时设备脚注、特征列表 Dock |
| 05 | `05_feature_list_highlight.png` | 特征列表选中「圆孔」行 → 视口高亮该实例、其余点压暗 |
| 06 | `06_properties_result.png` | 属性面板显示算法结果实体（算法 id / 来源 / 点数 / 标量场） |
| 07 | `07_run_history_compare.png` | 运行历史：结论筛选 + 计数摘要 + 语义着色 + 并排对比面板（三态徽标 / Δ 指标表） |
| 08 | `08_command_palette.png` | 命令面板（Ctrl+K）输入「测量」过滤后的动作列表（叠合截图） |
| 09 | `09_shortcuts_help.png` | 快捷键与操作帮助浮层（F1 / Ctrl+/） |
| 10 | `10_toast_notice.png` | 轻提示 Toast（顶部居中、语义色、不遮色标与 HUD 读数） |
| 11 | `11_ai_assistant.png` | AI 助手面板：脚本化内核解释最近运行 + 快捷问题 chips |
| 12 | `12_ai_config_panel.png` | AI 配置面板（Base URL / 模型 / 密钥掩码 / 视觉 / 保存 / 测试连接 / 重置密钥） |
| 13 | `13_console_expanded.png` | Console 展开：运行日志尾部 |

> `--docshots=out/docshots_iter7` 仍走 18 个业务场景（22 张），与面板巡检互补：docshots 证明业务链路，panelshots 聚焦面板本身。

## 2. 差距盘点（Before → 改了什么）

| 面板 | 巡检/对比发现的问题（工业级差距） | 迭代 | 落地 |
| --- | --- | --- | --- |
| 视口空态 | 仅两行灰色提示字，无格式说明、无上手路径、无快捷键入口 | 1 | HUD 空态卡：标题 + 支持格式 + 三步上手（导入数据 / 配置算法 / 执行读结论）+ 快捷键脚注 |
| 数据树 | 只有「名称 / 点数」两列；无筛选；可见性只能右键；分组无计数；结果与点云图标同色 | 2 | 三列（名称 / 点数 / 显）：眼睛图标点击切换显隐；名称筛选框（`dbTreeFilter`）+ 实时过滤；分组行显示 `场景 (n)` / `结果 (n)`；结果行 accent 图标 + tooltip 显示算法；重建后恢复筛选与选中 |
| 全局面包屑 | 只有标题栏与状态栏，换页签/算法后"当前用什么数据、什么算法、上次结论"要翻面板 | 3 | 28px `WorkContextBar`：数据集（选中实体·点数/实体数）· 当前页签与算法 · 后端/设备/就绪 · 最近一次运行与判定（语义色）· 单位 mm；与 `out/ai/context.json` 同一快照源 |
| 指标结果 | 指标名与阈值拼成一个字符串（`f1 / 0.75 ≥`），数值附单位导致 22px 长串溢出；无"判据统计"；耗时/设备被丢掉 | 4 | 两行式工业读数：主行「指标 (单位) + 22px 等宽实测」，次行「✓/✗/· 判据 ≥ 0.75 · 达标/超差/仅记录」；结论卡新增 `判据 N · 达标 a · 超差 b · 仅记录 c`；脚注显示 `耗时 ms · 设备 ort/cpu · 来源`；保留 `metricPass/metricFail/metricBadge*` 全 P0 契约 |
| 运行历史 | 只能按算法/后端筛选；结论没有颜色；无计数；对比面板挤占表格导致列表只剩 1 行 | 5 | 新增结论筛选（全部/合格/不合格/已出结果/失败中止）+ 计数摘要 `共 N 条 · 合格 a · 不合格 b · 已出结果 c`；只染文字语义色；对比面板改**左右并排**（表格与对比同时可读），Dock 打开时高度随窗口伸缩（≥ Token 320） |
| 帮助 | 用户只能靠记忆记 F/G/1–5/Ctrl+K/H/J/\` | 6 | `ShortcutsPanel`（F1 / Ctrl+/ / 命令面板 `help.shortcuts`）：四组 22 条快捷键与鼠标操作，内嵌浮层可 Esc/关闭按钮收起，Ribbon 面板数不变、零新增 SVG |
| 动作反馈 | 只有状态栏一条会被下一条覆盖的文字；导入/导出/推理结果容易错过 | 7 | `ToastHost`：顶部居中、最多 3 条、3.2s 自动消失、语义色（成功绿 / 失败红 / 信息青）+ 图标、1s 去重、不拦截鼠标；接入文件页与四个算法控制器的状态消息；进度类（"推理中"）不弹 |
| 参数表单 | 无参数个数提示；改乱后无法一键回默认；标题行空着 | 8 | 标题行新增 `N 项` 计数 + 「重置默认」按钮（`paramResetDefaults`，schema 默认值 `resetToDefaults()`），无 schema 时隐藏禁用 |
| AI 助手 | 每次都要手打问题；窄栏 320 下长按钮会顶宽主窗口 | 9 | 三枚快捷 chips（解释最近运行 / 对比最近两次 / 工作区状态）一键发送，busy 时禁用；chips 与上下文条采用 Ignored 尺寸策略 + 0 最小宽度，打开 AI 面板稳定保持 1600 逻辑宽（2400×1440 截图） |
| 验证/文档 | 截图只按业务流程拍，没有面板视角；UI 断言未覆盖新控件 | 10 | `--panelshots` 13 张面板巡检截图；`--uitest` 新增 6 项断言（上下文条、数据树筛选/显隐、指标读数、参数重置、帮助浮层、Toast），空场景 35 项 / 带点云 36 项；本文档 + README + UIUX §9.4 |

### 尚未做（下一批 backlog，勿假装完成）

- 工作区级撤销/重做栈（当前仅参数快照 `snapshot_params` 可回滚参数，视图/删实体不可撤销）。
- 视图标注/批注与尺寸测量叠加层、截图导出带标注（当前截图是整窗原样）。
- 多语言界面（仅中文；AI 报告支持 zh/en/ko 切换）。
- 结果对比的并排视口联动（当前只有运行指标对比，无 3D 差分热力叠加）。
- 表格列宽/顺序自定义与用户布局持久化（Dock 几何重启不复原）。

## 3. 十轮迭代与验证

| 迭代 | 变更文件 | 验证证据 |
| --- | --- | --- |
| 1 | `renderer/HudOverlay.cpp` | panelshots `01_empty_state.png` |
| 2 | `app/DBTreeModel.*`、`app/DBTreeWidget.*`、`app/MainWindow.cpp`（数据树容器与筛选框） | panelshots `02_data_tree_filter.png`；uitest `数据树 三列/筛选/显隐` |
| 3 | `app/WorkContextBar.*`、`app/MainWindow.*`（中央容器 + 快照映射） | panelshots 全部顶部条；uitest `上下文条 工作区信息`（切页签随动） |
| 4 | `app/MetricsPanel.cpp` | panelshots `04_result_metrics.png`；uitest `指标表格 …`（独立面板合成 metrics JSON 断言判据统计/脚注/判据） |
| 5 | `app/RunHistoryPanel.*`、`app/MainWindow.cpp`（showRunHistory 高度） | panelshots `07_run_history_compare.png` |
| 6 | `app/ShortcutsPanel.*`、`app/RibbonSetup.cpp`（`help.shortcuts` + 命令面板前缀）、`app/MainWindow.*`（F1 / Ctrl+/） | panelshots `09_shortcuts_help.png`；uitest `快捷键帮助 浮层弹出/收起与条目` |
| 7 | `app/ToastHost.*`、`app/MainWindow.*`（接入与定位） | panelshots `10_toast_notice.png`（另见 02/04/11）；uitest `Toast 轻提示` |
| 8 | `app/AlgorithmParamForm.*` | panelshots `03_params_form.png`；uitest `参数表单 计数与重置默认`（真实 schema 改值→重置比对） |
| 9 | `app/AiAssistantPanel.*`、`app/WorkContextBar.*`（宽度纪律） | panelshots `11/12_ai_*.png` 均 2400×1440；uitest AI 6 项全过 |
| 10 | `app/PanelTour.*`、`app/main.cpp`、`app/CMakeLists.txt`、`app/UiSelfCheck.cpp`、`docs/panel-audit.md`、`README.md`、`docs/UIUX.md` | panelshots 13/13；docshots 22/22；uitest 35/36 PASS |

## 4. 回归结果

```text
pcdv_tests.exe --gtest_brief=1                                 73 tests passed
pcdv.exe --uitest                                               RESULT 35 PASS 0 FAIL   (空场景，+6 项新断言)
pcdv.exe --uitest --open=samples/cube_rgb.asc                   RESULT 36 PASS 0 FAIL
pcdv.exe --docshots=out/docshots_iter7                          DOCSHOTS DONE 22/22     (2400×1440)
pcdv.exe --panelshots=out/panelshots_iter1                      PANELSHOTS DONE 13/13   (2400×1440)
python tools/ai/selftest.py                                     SELFTEST 74 PASS 0 FAIL
python tools/mcp/ai_selftest.py                                 AI_MCP_SELFTEST 25 PASS 0 FAIL
python tools/mcp/selftest.py                                    SELFTEST 48 PASS 0 FAIL
python tools/agent/selftest.py                                  SELFTEST 73 PASS 0 FAIL
```

## 5. 约束与说明

- 不新增 SVG 图标（复用 Lucide 既有 `eye/eye-off/scan-search/history/file-text/circle-check/circle-x/circle-dot`）。
- 新颜色一律取自 `design-tokens.json`（success/danger/warn/accent/…），不新增 Token 镜像文件。
- 面板巡检的 AI 截图使用 `PCDV_AI_MOCK_FILE` 脚本化响应，不依赖网络与密钥；配置面板只显示密钥掩码。
- Toast 不拦截鼠标（`WA_TransparentForMouseEvents`）；帮助浮层为内嵌子控件（不是顶层窗口），因此能随主窗口一起被 `grab()` 截到。
- 数据树筛选/显隐、上下文条、Toast 的 `QWidget` 最小宽度都显式压到 0（或 Ignored 策略），保证打开 AI 面板 / 长数据集名时主窗口仍为 1600 逻辑宽、截图 2400×1440。
