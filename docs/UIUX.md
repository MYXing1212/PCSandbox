# 鉴云 CloudSentry（内部工程代号 PCDV）— UI/UX 设计方向文档

> 产品正式名称：**鉴云 CloudSentry**（用户 Phase 0 已拍板，见 `docs/decisions/OPEN-DECISIONS.md`；`PCDV` 仅作内部工程代号——exe/DLL/目录/CMake 目标继续用 `pcdv` 前缀，窗口标题 / 关于框 / 安装器 / 文档显示名用 CloudSentry）。**界面语言：中文**。
> 生成日期：2026-12-03 | 设计师：颜好看 | 状态：设计方向裁决（Phase 2 细化 DESIGN.md 前的方向基线）；本轮增量更新见 §13 变更记录
> 设计寄存器：**Product 寄存器**（工具型工业软件，标杆是"赢得熟悉感"而非独特性）
> 三轴刻度：Variance=3 / Motion=2 / Density=6（工业工具：可预测布局、功能性动效、较高信息密度）
> **继承裁决（本轮全部继承、不变）**：全深色主题 Dark-only（§2）；中文界面；四页签四区布局（§5）；HUD 由 **Qt 覆盖层**（QWidget/QPainter 叠于 QOpenGLWidget 之上）绘制、不进 GLSL（§7.1）；**SARibbon 双层主题注入**——SARibbonBar 原生暗色主题 + 全局 QSS Token 注入（§1.5 / §12，架构 §2.4 已对齐）；主色钢青 `#2A8FBD`；字体 Noto Sans SC + JetBrains Mono；图标库 Lucide。
> 知识库依据：`references/design-systems/token-standard.md`（四层 Token + 9 节契约）+ `references/industries/enterprise.md`（企业管理/高密度数据工具——与工业视觉 AOI 场景最接近的一份；目录另存 ai-native / content-platform / ecommerce / saas-b2b，均偏消费/研发/内容，不匹配检测工位）。
> 竞品证据（2026-12-03 联网复核）：CloudCompare 官方 GUI Wiki + User Manual、PolyWorks|Inspector 官网 + GOM Inspect Suite 计量流程资料、Autodesk Fusion 2025-03 Dark Blue 主题官方说明。

---

## 0. 裁决摘要（TL;DR）

| 决策项 | 裁决 | 理由 |
|---|---|---|
| 对标品牌 | **CloudCompare（布局范式）+ Fusion 360（Ribbon + Dark Blue 主题）+ Blender（工作区页签）+ PolyWorks/GOM（色谱语义 + 深色模式）** | CloudCompare 是点云工具事实标准布局（用户明确对标）；Fusion 360 证明 Ribbon + 深色主题是工业 CAD 肌肉记忆；Blender"每页签一个工作流"对应四页签；PolyWorks/GOM 的发散色谱语义与深色工位动机直接支撑 §7 与 §2 |
| 视觉方向 | **全深色主题（Dark-only），视口采用双档深色背景** | 详见 §2 裁决理由 |
| 主色 | **钢青色 Steel Cyan `#2A8FBD`（激活/选中/CTA）** | 工业感强、在深色背景上对比度好、与点云 ColorMap 无色相冲突风险低（避开紫粉、避开默认靛蓝 #6366F1） |
| 字体 | 中文 UI：**思源黑体 Noto Sans SC**；数据/坐标：**JetBrains Mono** | 中文为主工业软件，黑体最稳；等宽字体保证点数、坐标、指标数值对齐不跳 |
| 图标库 | **Lucide（ISC，约 1900+ 描边图标，已锁定）** | 详见 §9 |
| 推理后端 | **四种全支持、4 选 1**：libtorch / ONNX Runtime GPU / TensorRT / Open3D 内置 ML | 本轮变更：由双后端扩为四种（§13 变更记录）；后端选择器 + 状态栏展示当前后端（§6.6、§5.2） |
| 算法收敛 | **MVP 每方向 1 个 SOTA**，结果面板相应简化 | 本轮变更：去掉多算法对比矩阵，聚焦单 SOTA 的前后对比（§6.5） |

---

## 1. 竞品调研结论

### 1.1 CloudCompare（布局范式来源）

来源：cloudcompare.org 官方 Wiki GUI 文档 + v2.6.1 User Manual

结构要素（已被验证 15 年的点云工具布局）：
- **菜单栏 + 主工具栏 + 标量场工具栏 + 插件工具栏 + 视图工具栏**（多工具栏分层，按功能域分组）
- **DB Tree（数据库树）**：左侧，管理所有加载实体（点云/网格/标量场），支持拖拽成组、Ctrl/Shift 多选、右键上下文菜单
- **Properties 面板**：左侧 DB Tree 下方，展示选中实体的属性（名称/可见性/包围盒/变换历史/标量场参数）
- **中央 3D 视口**：支持多视口（3D Views > New），可链接相机
- **Console 控制台**：底部，输出操作日志、算法结果、警告与错误
- 交互：左键旋转、中键平移、滚轮缩放、ALT+左键拖矩形框选、Ctrl+左键多选

**对本平台的启示**：DB Tree + Properties + 多视口 + Console 的四区结构直接继承——这是点云用户（也是本平台用户）已有的心智模型，不要另发明。

### 1.2 Fusion 360（Ribbon 交互 + 深色主题来源）

- 2025 年 3 月官方正式推出 **Dark Blue 深色主题**（用户呼声多年后落地）——证明深色已是工业 CAD 主流诉求
- Ribbon 特点：**每页签 = 一个工作流域**（SOLID / SURFACE / MESH / ASSEMBLY），页签内按 Panel 分组（大图标按钮 + 大字号组标签），上下文页签（选中某类实体时才出现的页签）
- 视口环境背景与 UI 主题联动（Dark Blue 主题配 Dark Sky 环境）
- 深色主题下的适配细节：时间轴滚动条可见性恢复、激活组件高亮色调整、对话框/tooltip 全主题化、图标一致性更新

**对本平台的启示**：四个页签的 Ribbon 结构 = "工作流页签"模式（文件 / 去噪 / 配准 / 缺陷检测各为一页签，各自包含算法选择→参数→执行→结果评估的完整闭环）。深色主题必须覆盖到 tooltip、对话框、滚动条等最后一公里。

### 1.3 Blender（工作区页签哲学）

- 顶部 Workspace 页签 = **预设的窗口布局 + 面向特定任务的编辑器组合**，切换页签即切换工作环境
- 深色主题为默认且被用户强烈认同："绝大多数三维软件界面都是暗色的，一方面避免光污染，一方面更彰显专业感"
- 左侧工具栏（按模式变化）+ 右上大纲（Outliner）+ 右下属性（Properties）——**左树右属性**结构与 CloudCompare 一致

**对本平台的启示**：页签切换时右侧属性面板内容随之切换（算法参数面板上下文化），不是所有面板常驻——降低认知负荷。

### 1.4 工业计量软件：PolyWorks|Inspector / GOM Inspect Suite（色谱语义 + 深色模式来源）

来源：PolyWorks|Inspector 官网产品页 + GOM Inspect Suite 计量流程资料（2026-12-03 复核）。

- **偏差色谱语义已形成行业惯例**：GOM 将实测点云与名义 CAD 逐点比对，用色带表达偏差——蓝=材料多余（正偏差）、红=材料缺失（负偏差）、绿=在公差带内。这是计量工程师的既有读图心智。
- **发散型色带 + 0 居中对称**是误差可视化的标准做法，直接支持本平台 §7 选用 `coolwarm`（蓝—灰—红）作为误差/残差色带。
- **PolyWorks 2026 新增深色模式**，官方理由正是"提升长时间检测时的视觉舒适度"——与 §2 全深色裁决的动机完全一致（8 小时工位友好）。
- **统一工作区 + 不同颜色功能区**：GOM Inspect Suite 用颜色区分工作区让功能划区一目了然；对本平台的启示是四个 Ribbon 页签即四个工作流域（§6），但**不用彩色块区分页签**（避免装饰色），而用选中下划线 + 文字。
- **结果导向**：PolyWorks/GOM 的终点都是"检测报告"，偏差图只是中间态——印证本平台"验证结果面板 + 批量报告导出"必须是一等公民（§6.5、§11）。

### 1.5 Qt 桌面深色主题工程实践（QSS 可实现性验证）

来源：腾讯云开发者社区《Qt桌面软件的多主题风格界面》 + 掘金/CSDN《Qt6 暗色主题实战：QSS 打造工业风深色界面》

关键工程结论（直接约束我们的设计 Token）：
- **禁用纯黑 #000000** → 用深灰 #121212~#1E1E1E 表达深度感（本项目取 `#14161A` 系）
- **层级"越靠前越亮"**：底层最暗 → 面板 → 弹窗逐级提亮（本项目：视口 #0D1013 < 主面板 #1A1D21 < 浮层 #22262B）
- **文字避免纯白 #FFFFFF** → 用 #E0E0E0 系浅灰（本项目主文本 `#DCE3EA`）
- **强调通过 1px 边框而非大面积阴影**（QSS 的 box-shadow 支持有限，边框方案可实施性最好）
- **对比度必须实测**：警告/错误色在深色背景上容易掉对比度（如 #FF5252 在 #121212 上仅 3.8:1）→ 语义色需要专门校准
- **图标必须 SVG + 单色可变色**：SVG 内 fill 用 currentColor / 主题专属色，提供 icons / icons_on_dark 双套（TubeInspectSimu 已有此结构，直接继承）
- QSS 实战要点：滚动条必须自定义（默认 Qt 滚动条在暗色下非常突兀）、选中态用半透明主色背景（`rgba(accent, 0.25)`）、输入框 focus 用 1px 主色边框

**结论：本设计方向的全部 Token 均可用 Qt QSS + SARibbon 主题机制实现，无不可实施项。**

---

## 2. 视觉方向裁决：全深色主题（Dark-only）

**裁决：全深色主题，不做浅色主题**（架构上预留 Token 主题化，但 MVP 只交付深色）。

理由：

1. **视口需求决定基调**：点云着色评估（法线着色/高度渐变/缺陷热力图）需要低亮度中性背景衬托高饱和数据色。CloudCompare/Blender/Fusion 360（Dark Blue）全部走深色路线，浅色 UI + 深色视口的混搭会在视口边界产生强烈亮度跳变，长时间使用造成视觉疲劳。
2. **深色视口背景对 ColorMap 友好**：viridis（深紫起点）/inferno（黑起点）类感知均匀色图的低值端在浅色背景上会"消失"，深色视口下全色程可辨。
3. **工业用户工作环境**：计量/检测工位多为受控照明，深色 UI 减少屏幕与环境光反差，8 小时班次友好（Fusion 用户社区对 Dark Mode 的核心诉求即此）。
4. **降低 MVP 成本**：双主题 = 所有组件双倍状态校验。MVP 锁定深色，Token 架构保证未来可加浅色主题（所有颜色经 Token 引用，禁止硬编码）。

**视口背景双档设计**（渲染对标 CloudCompare 的细节）：
- 默认档：`#0D1013`（近黑深灰蓝，衬托点云）
- 棋盘/中性档：`#3A3F46`（中灰，用于对比白/亮色点云时的备选，类似 Blender 的"视口背景可切换"）
- 视口内网格线：`#2A2F37`（比背景亮一档，不与数据争抢）

---

## 3. 配色基调（Design Token 化）

### 3.1 四层 Token 架构（遵循 token-standard.md）

```
A1-identity（品牌核心，不可省略）
├── --bg            #14161A   应用底色（最暗层）
├── --surface       #1A1D21   面板/Ribbon/停靠区背景
├── --surface-warm  #22262B   浮层/弹出/悬浮高亮背景
├── --fg            #DCE3EA   主文本
├── --fg-2          #A8B3BF   次级文本（面板标签）
├── --muted         #6B7684   辅助文本（说明/占位）
├── --meta          #4A5361   三级元数据（禁用态/时间戳）
├── --border        #2E343D   默认边框（1px 分隔主力）
├── --border-soft   #232830   内部行分隔
├── --accent        #2A8FBD   钢青主色（激活页签/选中/CTA）
├── --accent-hover  #3BA3D2   主色悬停
├── --accent-active #1F7298   主色按下
├── --accent-on     #FFFFFF   主色背景上的前景（唯一允许纯白处）
├── --font-display  "Noto Sans SC", "Microsoft YaHei", sans-serif
├── --font-body     "Noto Sans SC", "Microsoft YaHei", sans-serif
├── --font-mono     "JetBrains Mono", "Cascadia Mono", "Consolas", monospace

A2-semantic（语义色，已在深底上校准对比度 ≥4.5:1）
├── --success       #4CAF6D   成功（推理完成/指标达标）
├── --warn          #E5A83B   警告（参数越界/GPU 未就绪）
├── --danger        #E5604F   错误（推理失败/显存不足）
├── --info          #2A8FBD   信息（与 accent 同源）

B-slot（组件别名）
├── --viewport-bg-1 #0D1013   视口默认背景
├── --viewport-bg-2 #3A3F46   视口中性档背景
├── --grid-line     #2A2F37   视口网格
├── --selection-bg  rgba(42,143,189,0.25)  树/表选中背景
├── --ribbon-tab-active-underline  2px solid var(--accent)

C-extension（点云渲染专属，ColorMap 见 §6）
├── --cmap-*        viridis/turbo/coolwarm 等色带（纹理生成，不走 QSS）
├── --defect-ok     #4CAF6D   缺陷面板-合格
├── --defect-ng     #E5604F   缺陷面板-缺陷
```

### 3.2 色彩纪律

- **中性色 85%+**：整个 UI 只有中性灰阶 + 1 个钢青主色
- **主色使用 ≤2 处/屏**：当前页签下划线 + 主操作按钮（推理/执行）。树选中、输入 focus 用主色的半透明/边框形态，不计入
- **语义色仅用于状态**：进度条、日志分级、指标达标/超标，绝不做装饰
- **深色层级靠亮度递进不靠阴影**：`#14161A → #1A1D21 → #22262B → #2E343D`
- **禁用项**：紫粉渐变（P0）、纯黑 #000 背景、纯白 #fff 正文、默认靛蓝 #6366F1

---

## 4. 字体方案

| 用途 | 字体 | 说明 |
|---|---|---|
| UI 全局（含 Ribbon、面板、对话框） | **思源黑体 Noto Sans SC**（回退 Microsoft YaHei UI、PingFang SC） | 中文为主工业软件，黑体可读性最强；Windows 打包需随附字体或确认用户机器有雅黑回退 |
| 数据/坐标/日志/指标数值 | **JetBrains Mono**（回退 Cascadia Mono、Consolas） | 点数（48,235,902）、坐标、FPS、指标数值必须等宽——数字跳动时小数点/千分位不对齐是工业软件大忌 |

字号层级（桌面 96 DPI 基准，Product 寄存器固定阶梯）：

| 层级 | 字号 | 用途 |
|---|---|---|
| 视口叠加信息 | 12px mono | 坐标/FPS/点数 HUD |
| 辅助文字 | 12px | 属性面板字段名 |
| 正文/控件 | 13px | 按钮、输入框、树节点 |
| 表头/组标签 | 13px Medium | Ribbon Panel 标签 |
| 页签标题 | 14px Medium | Ribbon Tab |
| 面板标题 | 16px Semibold | 属性面板分组标题 |

字重三级：Regular 400（正文）/ Medium 500（表头、按钮）/ Semibold 600（面板标题、对话框标题）。
字距：正文 0；ALL CAPS（如英文指标缩写 RMSE/AUROC）≥0.06em；无 Hero 展示字（工具软件不需要）。

---

## 5. 整体布局结构

### 5.1 ASCII 布局图（桌面 ≥1280px 主工作分辨率）

```
┌──────────────────────────────────────────────────────────────────────────┐
│ [应用按钮] │ 文件 │ 点云去噪 │ 点云配准 │ 缺陷检测 │        [快速访问栏][窗口]│  ← Ribbon 页签栏 (28px)
├──────────────────────────────────────────────────────────────────────────┤
│  [导入] [导出]  │  [视图控制组]  │  [渲染控制组]  │      当前页签的 Panel 组  │  ← Ribbon 面板区 (88px)
│  (大图标32+标签) │ (俯/仰/前/后/..)│ (着色模式/点大小)│  (算法选择/参数/执行)   │
├──────────┬──────────────────────────────────────────────┬──────────────────┤
│ DB Tree  │                                      ┌───────│ 属性/算法参数面板  │
│ (数据树)  │              中央视口区               │ 颜色  │ ┌──────────────┐ │
│          │   ┌──────────────┬──────────────┐    │ 标尺  │ │ (上下文化)     │ │
│ ▸ 场景    │   │   视口 1     │   视口 2     │    │       │ │ 文件页签: 实体 │ │
│   ▸ 点云A │   │  (单视口/    │  (分屏对比:  │    │ 0.0   │ │  属性/变换/标量│ │
│   ▸ 点云B │   │   四视口可   │  去噪前|后)  │    │  ┆    │ │  场           │ │
│   ▸ 标量场│   │   切换)      │              │    │ 1.0   │ │ 算法页签: 算法 │ │
│   ▸ 结果  │   │             │              │    │       │ │  选择/参数/评  │ │
│          │   │  [LOD点数HUD]│ [LOD点数HUD] │    │       │ │  估指标        │ │
│ (280px)  │   └──────────────┴──────────────┘    │(60px) │ └──────────────┘ │
│          │   视口底部: 模式切换器 [单视口|双视口|四视口]│       │   (320px)        │
├──────────┴──────────────────────────────────────┴───────┴──────────────────┤
│日志/进度:[状态灯][任务42%][后端:ORT-GPU][设备:GPU][显存8.2/24GB][FPS]│  ← 状态栏 (24px)
│ Console: > [2026-12-03 14:22:01] INFO 加载 pointcloud_0042.ply (48.2M 点)   │  ← 日志面板 (可折叠 120px)
└──────────────────────────────────────────────────────────────────────────┘
```

区域尺寸（4px 网格）：
- Ribbon：页签栏 28px + 面板区 88px（大图标 32px + 8px 间距 + 标签）
- 左侧 DB Tree：280px（可折叠至 32px 图标条）
- 右侧属性/参数面板：320px（可折叠）
- 颜色标尺：60px（贴视口右缘，随 ColorMap 联动）
- 底部状态栏 24px + 日志面板 120px（默认展开，可折叠到 24px）
- 视口区分隔条 4px（`--border` 色，拖拽可调整比例）

### 5.2 布局规则

- **左树右属性**继承 CloudCompare/Blender 双重验证的心智模型，中央视口永远是主角
- 右侧面板**上下文化**：文件页签显示实体属性（包围盒/变换/标量场），三个算法页签显示算法选择+参数+评估指标——切换页签即切换面板内容（Blender 工作区模式）
- 分屏对比视图（视口 2）为去噪/配准页签的**默认布局**：左边原始点云、右边处理结果、中间滑动分割条（before/after 对比是算法验证平台的核心动作）
- 状态栏常驻：运行状态灯（绿/黄/红）+ 任务进度 + **当前推理后端（4 选 1，如 `ONNX Runtime GPU`）+ 设备（GPU/CPU）** + GPU 显存 + FPS——算法工程师盯着长任务跑时全程依赖它；后端与设备显示沿用 PRD 约定「后端与设备显示在状态栏」，本轮由双后端扩展为四种（§6.6）
- 后端状态灯语义：libtorch / ONNX Runtime GPU / TensorRT 就绪=success，Open3D 内置 ML 就绪=success；未就绪（无 CUDA / 模型未导出对应格式）=warn 灰化且不可选；切换后端=即时更新此段文字，无需重启动应用
- 所有面板可停靠/浮动/折叠（Qt DockWidget 天然支持），但**默认布局锁定**上述结构，保证新手开箱可预测

### 5.3 间距与栅格（4px 网格）

桌面工具软件采用紧凑 4px 基准网格（区别于 Web 的 8px 网格——工位屏幕寸土寸金，密度优先）：

| Token | 值 | 用途 |
|---|---|---|
| `--space-1` | 4px | 图标与文字间距、紧凑列表行内 |
| `--space-2` | 8px | 同组按钮间距、Ribbon 组内部 |
| `--space-3` | 12px | 表单元素间距、面板内边距（紧凑） |
| `--space-4` | 16px | 面板标准内边距、分组间距 |
| `--space-6` | 24px | 面板大分组间距 |
| `--space-8` | 32px | 对话框内边距 |

- **栅格**：无固定网页栅格；DockWidget 按区域比例分配（左树 280px / 右面板 320px / 视口弹性填充），分隔条 4px 可拖拽。
- **圆角**：工具软件极克制——sm 4px（Badge/输入框）、md 6px（按钮/面板角落）、无大圆角；禁止 ≥16px 过度圆角。
- **阴影**：视口/面板用 1px `--border` 分隔，**不用投影**（QSS box-shadow 有限且工业软件扁平更专业）；仅浮层菜单/弹出对话框允许 0 4px 12px rgba(0,0,0,0.4)。
- **分辨率基准**：96 DPI / 100% 缩放，主工作分辨率 ≥1280px；高分屏需处理 devicePixelRatio（点大小与字体同步缩放）。

---

## 6. 四个页签的 Ribbon 内容规划

### 6.1 文件页签（默认）

| Panel 组 | 内容 | 图标语义 |
|---|---|---|
| 导入 | 导入点云（PLY/PCD/LAS/E57）、导入深度图（PNG/TIFF 16bit）、最近文件 | 文件夹+下载 |
| 导出 | 导出点云、导出结果（CSV/PNG 截图）、导出报告 | 上传 |
| 视图控制 | 俯视/仰视/前视/后视/左视/右视、等轴测、贴合包围盒、显示网格、显示坐标轴 | 立方体/网格 |
| 渲染控制 | 着色模式（法线/高度/强度/分类/标量场）、ColorMap 选择（viridis/turbo/coolwarm/灰度）、点大小滑条、LOD 开关与级别 | 调色板 |
| 视口布局 | 单视口/双视口（对比）/四视口、相机链接开关 | 分屏 |
| 主题 | 视口背景档位（默认/中性） | 圆形色板 |
| 记录 | **运行历史**（`history`）、**运行对比**（`chart-no-axes-combined`）两个 large action：打开**独立底部 Dock**「运行历史」（默认隐藏，**不与 Console 合并页签**）/ 非模态「运行对比」对话框。**不新增 Ribbon 页签**（新增页签会打乱 `switchTab(index)`、数字键 1–5 与探针页签序） | 历史 / 对比 |

> 文件页签 Panel 数 4 → 5，仍在「每页签 Panel ≤6」的 Ribbon 规则内；两个新 action 均为普通 large action（非 accent 主按钮），文件页签仍只有 0 个 accent 实色主按钮（执行主按钮只存在于三个算法页签）。图标只复用既有 Lucide 文件，不新增 SVG。

### 6.2 点云去噪页签

| Panel 组 | 内容 |
|---|---|
| 算法选择 | MVP 锁定 **1 个 SOTA：DMR-Denoise**（MIT，可商用；下拉仅展示当前 SOTA，预留扩展位）；经典基线 SOR 用于对照；每项附一句话说明与出处 |
| 数据准备 | 训练集选择、合成噪声参数（高斯 σ / 离群率）、验证集划分 |
| 参数配置 | 上下文参数区（随算法切换动态表单）：邻域半径、批大小、迭代次数、后处理阈值 |
| 执行 | 「去噪推理」主按钮（accent 色，全 Ribbon 唯一实色大按钮）、「训练此算法」次按钮、进度显示 |
| 评估 | Chamfer 距离 / P2P 均方误差 / 噪声残差指标展示（mono 字体），「生成对比视图」 |

### 6.3 点云配准页签

| Panel 组 | 内容 |
|---|---|
| 算法选择 | MVP 锁定 **1 个 SOTA：GeoTransformer**（MIT；直接输出 4×4 变换，无需 RANSAC；下拉仅展示当前 SOTA，预留扩展位）；经典基线 ICP 精配用于对照 |
| 源/目标 | 从 DB Tree 指定源与目标点云（拖入槽位） |
| 参数配置 | 采样数、特征维度、对应关系阈值；经典基线 ICP 保留迭代次数与收敛阈值（GeoTransformer 无需 RANSAC / ICP 迭代项，参数区随算法上下文切换） |
| 执行 | 「配准推理」主按钮、「训练此算法」次按钮；可中止 |
| 评估 | RMSE / 重叠率 / 旋转平移误差指标；「叠加显示结果」（红绿叠加对比） |

### 6.4 缺陷检测页签

| Panel 组 | 内容 |
|---|---|
| 算法选择 | MVP 锁定 **1 个 SOTA：PointNet++ 有监督语义分割**（自有实现，无第三方 license 风险；下拉仅展示当前 SOTA，预留扩展位）；经典基线法向量异常检测用于对照 |
| 参数配置 | 体素大小、类别数（OK / 凹坑 / 划痕 / 气泡…可编辑）、置信度阈值、最小缺陷面积 |
| 执行 | 「缺陷推理」主按钮、「训练此算法」次按钮 |
| 评估 | 每类缺陷召回率 / 误检率指标；有 GT 时附 AUROC；「缺陷高亮显示」开关（缺陷点按类别着色，阈值超标区用 --defect-ng 红色标记） |

**Ribbon 规则**：每页签 Panel 组 ≤6 个、每组按钮 ≤7 个（认知负荷 ≤4 原则的 Ribbon 落地）；每页签只有 1 个 accent 实色主按钮（执行动作）。

**算法显示名 ↔ 注册 id 映射（与架构 v2.0 §6.x 单一口径）**：UI 下拉展示中文/英文显示名，逻辑与日志一律用注册 id，不在 UI 另造别名：

| 页签 | UI 显示名 | 注册 id（架构已确认） | 类型 |
|---|---|---|---|
| 点云去噪 | DMR-Denoise | `denoise.dmrdenoise` | SOTA（MIT） |
| 点云去噪 | 统计离群点移除 SOR | `denoise.sor` | 经典基线 |
| 点云配准 | GeoTransformer + ICP | `register.geotrans-icp` | SOTA（MIT） |
| 点云配准 | ICP 精配 | `register.icp` | 经典基线 |
| 缺陷检测 | PointNet++ 有监督语义分割 | `defect.pointnet2-seg` | SOTA（自有实现） |
| 缺陷检测 | 法向量异常检测 | `defect.normal-anomaly` | 经典基线 |

> 六个 id 为架构 Phase 1 全量算法清单（`<kind>.<algo>` kebab-case，架构 §11.1 / 时序图 §8），由 `pcdv_list_algorithms()` 统一导出，用于 DLL `algorithm_id`、`models/` 目录名、结果实体 `algoId` 与报告元信息。UI 下拉显示名与本表一致，**最终以 `pcdv_list_algorithms()` 返回为准**（运行时若返回项与表不符，以返回值为准并记 Console WARN），不在 UI 另造别名或预设额外 id。

### 6.5 验证结果面板信息层级（三个算法页签共用）

验证平台的核心不是"跑算法"，而是"判断算法好坏"。结果面板按 **结论 → 证据 → 明细** 三层组织，用户第一眼看到结论，向下逐层展开证据（渐进披露，避免一次性淹没）：

| 层级 | 名称 | 内容 | 视觉权重 | 字体 |
|---|---|---|---|---|
| L1 结论层 | 判定条 | 合格 / 不合格徽章 + 置信度；一句话结论（如"配准 RMSE 0.082mm，优于阈值 0.1mm"） | 最高：面板顶部常驻，状态色（success/danger）+ 13px Medium | mono 数值 |
| L2 指标层 | 定量指标网格 | 3-4 个核心指标 2 列网格：去噪=Chamfer/P2P MSE/残差均值；配准=RMSE/重叠率/旋转误差/平移误差；检测=每类缺陷召回率/误检率（有 GT 时附 AUROC） | 中：数值 16px mono 加粗，标签 12px muted，阈值越界值染 danger 色 | mono |
| L3 证据层 | 对比/热力/明细 | before/after 分屏视口 + 误差热力图色卡 + 缺陷列表（可选中联动视口高亮） | 视口为主，列表行 hover 高亮 | mono 数值 + 12px 正文 |

- **阈值可视化**：每个指标旁显示阈值线（如 `RMSE 0.082 / ≤0.100`），达标 success、越界 danger，不达标项左侧不放色条（避免彩色左边框 AI 味），仅数值染色。
- **GT 对照**：存在 GT 标注时，L1 结论层明确标注"与 GT 比对"来源；无 GT 时标注"无 GT，仅自评估"，避免用户误读指标可信度。
- **状态覆盖**：Loading=骨架指标块 + 进度；Empty="尚无推理结果，点击执行"引导；Error=失败原因 + 重试；Populated=上表三层；Edge=超长文件名截断、超多缺陷类目折叠"其他"。
- **报告导出**：L1 层右上角「导出报告」按钮（次按钮，非 accent），导出 PDF/CSV，含三层全部内容与视口截图。

#### 6.5.0 结论词与判定提示（2026-12-23 锁定的文案口径）

- **run 级结论词只有三个**：`合格` / `不合格` / `已出结果`（`pass` / `fail` / `unknown`）。**`已出结果` 必须带原因**，三类原因文案：
  1. `无 GT 通道（未绑定参考标签）`
  2. `缺少判定指标：<点出缺的轴与指标名>（尚未配置 <缺的 key>）`——例：`缺少判定指标：aabb_y_dev、aabb_z_dev（尚未配置 nominal_y / nominal_z）`；**不得写成笼统的「指标缺失」**
  3. `未配置验收规则（仅报告）`
- **执行状态与结论分开**：`已失败` / `已中止` 属执行状态，**不得充当结论**，也不得把 `unknown` 写成「失败」。
- **结论徽标 tooltip 必须写全**（家族 + 参与判定的指标与阈值 + 阈值来源）：
  - `结论判定：defect 家族 · 必达 precision ≥ 0.80、recall ≥ 0.85、f1 ≥ 0.80 · 来源：默认阈值`
  - `结论判定：register 家族 · 必达 rmse ≤ 5.0 mm · 来源：默认阈值（尺度相关，量级不同请用预设覆盖）`
  - `结论判定：measure.dimensions · 按 AABB 公差带判定（无固定阈值数值）· 来源：公差带`
  - 有预设覆盖时：`来源：预设覆盖（rmse ≤ 0.5 mm）+ 默认（precision ≥ 0.80）`
  - 该 tooltip 是 register 默认阈值兜底的可解释性入口，缺失会被误当算法缺陷报障。
- **measure 家族**：`measure.dimensions` 未配置名义尺寸/公差时只写「未配置名义尺寸与公差，仅出测量值」，**不得出现合格/不合格徽标**；`measure.primitive-seg` 本 MVP 无验收规则，只出测量值（扁平度 / 基元计数等），同样**不得出现合格/不合格徽标**。
- **与「结果一致」徽标的分工**：一致徽标 tooltip 只讲抽样口径（固定文案，见 §9.1）；结论徽标 tooltip 讲判定依据与阈值来源，两者不混用。
- **运行历史表的「结论」列同源**：列头 id `col_verdict`，词表锁死 `合格 / 不合格 / 已出结果`（不得出现「通过 / 达标 / PASS」）；`status != succeeded` 的行结论列显示 `—`；不在「状态」列里拼 `完成 · 合格`（两维度要能分别过滤）。列序：时间 / 算法 / 后端 / 输入 / 状态 / 结论 / 主指标（`col_time/col_algo/col_backend/col_input/col_status/col_verdict/col_metric`）。

#### 6.5.1 「评测明细」卡片位（新增，仅当结果含评测对象时出现）

结果 `metrics_json` 含评测对象（逐类别的混淆矩阵 / 逐类 P/R/F1 / 阈值-召回曲线）时，在 L2 指标层之下、L3 证据层之上追加一张独立卡片 **「评测明细」**；不含评测对象的结果（去噪、配准这类无类目的任务）**不出现该卡片，也不留空占位**。

| 区块 | 内容 | 视觉规范 |
|---|---|---|
| 混淆矩阵 | 行 = GT 类、列 = 预测类；类名顺序取评测对象自带的类别顺序（UI 不自造类别）；单元格为计数 | 表头行 `bSlot.treeHeaderBg`，单元格 `font-mono` 12px 右对齐；对角（预测正确）= `success` 文字，非对角非零 = `danger` 文字，0 值显示 `·`（`meta`）；**不给单元格铺底色、不加色边框**（规避彩色块 AI 味）。首行首列固定（类名过长按 8 字省略 + tooltip） |
| 每类 P/R/F1 | 三行式：类名 / P / R / F1（值 mono 12px，≥2 位小数；无该类样本时显示 `—`） | 数值右对齐；列标题 P/R/F1 用 `text-xs` `muted`；仅数值染色（低于阈值的项 `danger`） |
| PR 曲线 | 单条折线 + 网格 + 坐标轴刻度（召回率为横轴、精确率为纵轴） | **单色 `accent` 折线**（1.5px，无渐变、无填充面积、无发光）+ `borderSoft` 网格 + 轴标签 `text-xs` `meta`；由 QPainter 自绘 QWidget（objectName `evalPrCurve`），随卡片宽度自适应重绘 |

- **只读**：卡片内不做阈值二次编辑、不做类别重命名（要改阈值走参数表单）。卡片标题行右侧只放一个次级按钮「查看完整矩阵」。
- **类目 >4 时**：卡片内矩阵只给「行=GT 类 / 列=预测类 / 共 N 类（N×N）」摘要 + 「查看完整矩阵」按钮 → 打开**非模态对话框**（复用「运行对比」对话框的表格样式与字号），矩阵可横纵滚动。**不在 320px 右栏硬塞 N×N 表**。
- **状态**：Loading = 骨架区（卡片头 + 两行占位条）；Error = 卡片内一行原因 + 「重试」；Empty = 卡片不出现；Edge = 类目 >4 折叠为摘要 + 对话框；数值缺失/非法（NaN）显示 `—` 并在 tooltip 说明来源字段。
- **文件与 token**：`app/EvalDetailCard.{h,cpp}`（新，含 `EvalPrCurve` 自绘控件）、`app/EvalMatrixDialog.{h,cpp}`（类目 >4 时用）；颜色全部走既有 Token（`accent` / `success` / `danger` / `meta` / `muted` / `borderSoft` / `bSlot.treeHeaderBg`），不新增色值；`--uitest` 19 项断言不新增，验收由 `--probe` 的 `eval.*` 步骤承担（稳定 objectName：`evalDetailCard`、`evalMatrix`、`evalPrCurve`、`evalFullMatrixButton`）。

**MVP 简化（本轮变更）**：每方向收敛为 **1 个 SOTA**（去噪 = DMR-Denoise；配准 = GeoTransformer；检测 = PointNet++ 有监督语义分割），去掉原「多算法并列对比矩阵」——L1 结论层只呈现单 SOTA 相对 GT / 基线的判定；L2 指标数量收敛到 3-4 个核心指标（去噪 = Chamfer/P2P MSE；配准 = RMSE/重叠率；检测 = 每类缺陷召回率/误检率，有 GT 时附 AUROC）；L3 证据层固定为「SOTA 前 / 后」双视口对比 + 热力图（检测方向为逐点缺陷类别着色），不再有算法切换行。后端信息（4 选 1）作为 L1 结论层的一行元数据显示（如 `后端 ONNX Runtime GPU · 设备 GPU`），保证评估可复现。

### 6.6 推理后端选择器（四种全支持，4 选 1）

本轮变更核心：推理后端由双后端（ONNX + LibTorch）扩展为**四种全部支持**，用户在算法页签统一选择、全局生效，状态栏实时同步（§5.2）。

**四个后端选项**（下拉/分段选择器，默认 `ONNX Runtime GPU`，未就绪项灰化不可选）：

| 后端显示名 | 内部标识（与架构单一口径） | 设备 | 就绪条件 | 适用场景 |
|---|---|---|---|---|
| ONNX Runtime GPU | `ort` | GPU（CUDA EP，无 CUDA 时 CPU EP 回退） | ORT 运行库 + 模型 `.onnx` 存在 | 默认主后端；SOTA 模型导出 ONNX 后首选 |
| LibTorch | `torch` | GPU / CPU | TorchScript 模型 `.pt` 存在 | 难导出 ONNX 的自定义算子模型兜底 |
| TensorRT | `trt` | GPU（NVIDIA） | NVIDIA 驱动 + engine 已构建 | 低延迟 / 高吞吐推理，engine 首次构建给进度提示 |
| Open3D 内置 ML | `open3d` | CPU（部分 GPU） | Open3D 模块可用 | SOR / ICP / 法向异常等**经典基线 / 几何算子**（Open3D 内置 ML 非独立深度学习推理引擎），无需外部模型文件 |

**标识单一口径（与架构 v1.2 对齐）**：UI 内部变量直接用 `ort | torch | trt | open3d`（等同 `device_hint_json.backend` 枚举，见 ARCHITECTURE §5.2 / ADR-020），不再另设 `ort-gpu/libtorch/tensorrt/open3d-ml` 展示级标识；表中「后端显示名」列仅为中文 UI 呈现文案，不参与逻辑判断。切换后端时 UI 传入的 backend 值即该枚举。

**就绪状态数据来源（与架构 v1.2 对齐）**：UI 就绪灯（success/warn 灰化）与状态栏后端段**只依赖** `InferenceManager::backend_status()` 返回的 `BackendStatus{ id, ready, reason, cudaAvailable, modelFilePresent, engineFilePresent, device }`，不在 UI 侧硬编码探测 CUDA / 文件是否存在。就绪判定：ort=ORT 库 + `.onnx` 在；torch=libtorch 可加载 + `.pt` 在；trt=NVIDIA 驱动 + engine 已构建；open3d=Open3D 模块可用。刷新时机：切换后端 / 应用启动 / 训练完成后（150ms 收敛）。`reason` 字段用于 Empty/Error 态文案，不暴露技术堆栈细节。

**控件规范**：
- 位置：三个算法页签 Ribbon 面板区共用一组「推理后端」下拉（文件页签不显示）；与「执行」主按钮同组，位于其上方。
- 形态：下拉框（4 项 + 图标 + 就绪状态点），label「推理后端」，宽度适配最长项；选中项右侧 8px 状态点（success/warn）。
- 选中反馈：切换后端 → 状态栏后端段即时更新（150ms）， tooltip 显示设备与模型格式；若当前算法不支持所选后端 → 下拉旁 danger 文字「该算法不支持此后端」+ 执行按钮 disabled。
- 状态覆盖：Loading=切换时短暂 spinner（检测就绪）；Empty=无可用后端时提示「请检查模型文件与运行环境」；Error=后端加载失败原因 + 重试；Edge=切换后端时已有结果保留并标注「结果来自旧后端 X」，避免误读。
- **与「每方向 1 个 SOTA」的关系**：后端选择与算法 SOTA 是正交两轴——算法页签选「跑哪个 SOTA」，后端选择器选「用什么引擎跑」，4 选 1 全局生效；MVP 不展示多后端性能对比矩阵（结果面板聚焦单 SOTA 的前后对比，见 §6.5）。

---

## 7. 点云渲染视觉规范（ColorMap）

| 着色模式 | ColorMap | 用途 |
|---|---|---|
| 高度/深度标量 | **viridis**（默认） | 感知均匀、色盲友好、深底可辨、灰度打印不失效 |
| 缺陷置信度热力 | **turbo** | 需要高对比快速定位缺陷区域时的彩虹观感（Google 改进型，无 jet 假等值线） |
| 误差/残差（配准、去噪偏差） | **coolwarm**（发散，蓝-灰-红） | 有符号数据天然区分正负偏差，0 为中心对称映射 |
| 法线着色 | RGB 编码（x,y,z → R,G,B） | 几何形态评估标准做法（CloudCompare 同款） |
| 分类着色 | 定性色板（8 类循环：蓝/绿/黄/橙/红/紫/青/棕，从 ColorMap 采样保证深底可辨） | 语义分割结果 |
| 强度 | 灰度 | 深度图原始强度 |

实现要求：ColorMap 以 256 项 LUT 纹理传入 GLSL shader（视口渲染层实现，不走 QSS）；颜色标尺（色卡）贴视口右缘实时联动，显示数值范围与单位；NaN/越界点显示中灰 `#6B7684`。

### 7.1 视口视觉元素规范（对标 CloudCompare 的 3D View 标准元素）

CloudCompare 用户手册明确 3D 视图含 6 类标准元素（Scale / Orientation triad / Bounding box / 活动标量场名 / 临时显示信息 / Color gradient）。本平台逐项对齐：

| 元素 | 规范 | 色值 / Token | 默认态 |
|---|---|---|---|
| 视口背景 | 默认档近黑深灰蓝，衬托高饱和数据色；中性档中灰用于亮色点云对比 | `--viewport-bg-1 #0D1013` / `--viewport-bg-2 #3A3F46` | 默认档 |
| 坐标轴三色轴 | X 红 / Y 绿 / Z 蓝（沿用 CloudCompare 事实标准，工程用户零学习成本）；轴线 2px，三角箭头端 | `#E5604F` / `#4CAF6D` / `#2A8FBD` | 右下角常驻，可关 |
| 地面网格 | 比背景亮一档的细线，1px，仅作空间参照不与数据争抢 | `--grid-line #2A2F37` | 开（G 键切换） |
| 包围盒 | 选中实体的 AABB，1px 虚线 + 8 个角点标记；颜色取 accent 半透明 | `rgba(42,143,189,0.7)` | 选中时显示 |
| 法线 | 以线段显示（CloudCompare 2.13+ 同款），线长可调、默认黄色，密度过高时自动抽稀 | `#E5A83B`（黄，区别于数据色带） | 关（法线着色模式可开） |
| 选择高亮 | 点选：6px accent 圆环脉冲一次（150ms）；框选：半透明填充 + 1px 边框；选中点集提亮一档 | `rgba(42,143,189,0.25)` / `#3BA3D2` | 交互时出现 |
| 误差热力图 | 有符号误差用发散 coolwarm（蓝负—灰零—红正，0 居中对称）；缺陷置信度用 turbo；色卡贴右缘显示数值范围+单位 | LUT 256 项纹理（见 §7） | 误差/检测页签结果态 |
| HUD 信息 | 左上角：点数（mono 千分位）+ LOD 级别 + FPS；左下角：Scale 标尺（带单位）；右上：当前活动标量场名 | `--fg-2 #A8B3BF`，12px mono | 常驻，可折叠 |

**色彩纪律**：视口内只有数据色（ColorMap）+ 三色坐标轴是彩色；UI 装饰色一律中性灰，避免与色带语义冲突导致误读。热力图色卡与 3D 点颜色由同一 LUT 数组生成（单一数据源，架构已确认 `ColorMapLut`）。

---

## 8. 交互模式定义

| 交互 | 操作 | 视觉反馈 |
|---|---|---|
| 轨道旋转 | 左键拖拽 | 视口实时重绘；指针变为 grab/grabbing |
| 平移 | 中键拖拽（或 Space+左键） | 同上 |
| 缩放 | 滚轮 | 以指针为锚点缩放；LOD 级别 HUD 随之变化 |
| 框选 | Alt+左键拖矩形 | 半透明 accent 填充矩形（rgba(42,143,189,0.15)）+ 1px accent 边框 |
| 点选 | Ctrl+左键单击点云 | 选点半径 6px accent 圆环脉冲一次（150ms），信息写入属性面板 |
| 测量工具 | Ribbon 激活后两点点击 | 两点连线 + mono 字体距离标签（白底深字小气泡，避开被点云遮挡） |
| 分屏对比 | 去噪/配准页签默认双视口 + 中间分割条拖拽 | 分割条 4px accent 高亮；两侧相机默认同步（可断开） |
| 长任务 | 推理/训练执行 | 主按钮转 Loading 态（spinner + 文字"推理中 42%"）；状态栏进度条同步；可中止按钮 |
| 键盘 | 1/2/3/4 切换页签、F 贴合包围盒、G 网格开关、Esc 中止/退出工具 | 命令冒烟在状态栏左端显示当前模式 |

约束：所有面板控件 Tab 键序可达、focus-visible 用 1px accent 边框（QSS focus 策略）、动效仅 150-200ms 状态过渡（Motion=2：无装饰性动画，唯一例外是缺陷点 800ms 循环脉冲——它承载"哪里有缺陷"的信息，是功能性动效）。

---

## 9. 图标系统选型

| 候选 | 数量/风格 | 许可 | 优势 | 风险 |
|---|---|---|---|---|
| **Lucide（推荐）** | ~1900 描边、24px 网格 2px 描边 | ISC（可商用可修改） | 语义覆盖最全（含 3D/layer/scan/box 等工程隐喻）、strokeWidth 可调适配深色、社区活跃周更、单色可 currentColor 变色 | 无 filled 变体，激活态靠颜色区分（可接受） |
| Tabler Icons | 6000+ 描边+填充 | MIT | 数量最大、仪表板隐喻多 | 风格略密，与 SARibbon 大按钮搭配略重 |
| Phosphor | 9000（6 字重） | MIT | 描边/填充/双 tonal 全有、选中态可换 filled | 6 字重需锁定规则，选择面大易失控 |

**推荐 Lucide**，理由：
1. **与现有资产兼容**：TubeInspectSimu 的 icons/icons_on_dark 双套结构要求 SVG 单色可变色——Lucide 的 currentColor 模式天然匹配
2. **尺寸体系匹配**：24px 网格原生支持 16/20/24 三档（Ribbon 大图标 32px 时按 stroke 2px 等比放大仍清晰）
3. **工业隐喻齐全**：box/boxes、layers、scan、axis-3d、move-3d、ruler、crosshair、grid-3x3 等均有
4. **许可干净**：ISC 许可，工业软件商用无负担

图标纪律（P0-1 落地）：
- 全项目**锁定 Lucide 一套**，不混用；TubeInspectSimu 旧图标仅保留 SARibbon 自身资源（应用按钮等），业务图标统一换 Lucide
- 尺寸三档：16px（行内/树节点）/ 20px（按钮内）/ 24px（独立/Ribbon 中图标）/ 32px（Ribbon 大按钮，等比 stroke）
- 深色主题一套 currentColor 方案，不再需要双套 PNG（SVG fill=currentColor + QSS color 控制）
- 缺失语义的自绘图标（如"点云""LOD"）按 Lucide 网格/描边规范补齐，进项目自有 `resources/icons/lucide-extended/`

### 9.1 图标语义清单（按功能区，供架构师锁定 Lucide 图标资产时对照）

> 架构已在 `docs/ARCHITECTURE.md` v1.2 §2.4 锁定 Lucide（`resources/icons/lucide/`，fill=currentColor）。下表是业务图标语义需求清单；命名用 Lucide 官方 kebab-case 名，缺失项进 `lucide-extended/`（与官方 `lucide/` 同属一套图标系统，不引入第二图标库）。QRC 打包契约：`app/resources.qrc` 前缀 `/icons/lucide/` 与 `/icons/lucide-extended/`，C++ 经 `QIcon(":/icons/...")` 引用；Phase 3 前端须逐项对照本清单，禁缺项、禁 emoji 顶替。

| 功能区 | 语义 | Lucide 名称（建议） | 尺寸 |
|---|---|---|---|
| 文件 | 导入点云 / 导出 / 最近文件 / 报告 | `folder-open` / `upload` / `history` / `file-text` | 32（Ribbon 大）/ 20 |
| 视图控制 | 俯/仰/前/后/左/右 / 等轴测 / 贴合 / 网格 / 坐标轴 | `scan` / `box` / `maximize-2` / `grid-3x3` / `axis-3d`(扩展) | 20 / 16 |
| 渲染控制 | 调色板 / 点大小 / LOD / 法线 / 背景档 | `palette` / `circle-dot` / `layers-3` / `move-3d` / `contrast` | 20 |
| 视口布局 | 单/双/四视口 / 相机链接 | `square` / `columns-2` / `layout-grid` / `link` / `unlink` | 20 |
| 数据树 | 点云 / Mesh / 标量场 / 结果 / 可见性 | `point-cloud`(扩展) / `triangle` / `palette` / `list-tree` / `eye` / `eye-off` | 16 |
| 去噪页签 | 算法 / 参数 / 执行 / 评估 / 对比视图 | `wand-sparkles`(算法) / `sliders-horizontal` / `play` / `chart-no-axes-combined` / `columns-2` | 32 / 20 |
| 配准页签 | 源 / 目标 / 叠加显示 / 中止 | `import` / `crosshair` / `blend` / `square` | 20 |
| 缺陷页签 | 缺陷高亮 / 类别 / 计数 / 合格判定 | `scan-search` / `tags` / `hash` / `circle-check` / `circle-x` | 20 |
| 全局 | 运行/完成/警告/错误状态 / 折叠 / 中止 | `loader`(loading) / `circle-check` / `triangle-alert` / `circle-x` / `chevron-down` / `octagon-x` | 16 |
| 推理后端（§6.6） | 后端下拉 / LibTorch / ONNX Runtime / TensorRT / Open3D / 就绪点 | `cpu` / `brain-circuit`(扩展) / `boxes` / `gauge`(扩展) / `box` / `circle-check`(复用状态点) | 16 |
| 运行历史 / 对比 / 命令面板 / Agent 面板（2026-12-23 新增，**零新增 SVG**，只复用既有资产） | 运行历史入口与页签 / 运行对比与趋势 / 命令面板与实例列表 / 执行与进行中 / 通过（TP）/ 失败（FP·拦截）/ 漏检（FN）与中止 | `history` / `chart-no-axes-combined` / `list-tree` / `play` / `circle-check` / `circle-x` / `octagon-x` | 16（列表项、步骤行）/ 20（按钮内、页签标签） |
| 对比视图的「结果一致」徽标三态 | 结果一致（严格）/ 结果一致（抽样）/ 不同 | `circle-check` / `history` / `circle-x`（**必须配文字**：`结果一致（严格）` `结果一致（抽样）` `不同`） | 16 |

**P0-1 落地**：上述全部为 Lucide 描边 SVG，`stroke=currentColor`，QSS `color` 控制变色；无任一 emoji；尺寸严格 16（行内/树）/20（按钮内）/24（独立）/32（Ribbon 大按钮，按 24 网格等比放大 stroke）。

> **2026-12-23 增量口径（本轮新增 UI 的图标纪律）**：运行历史 / 对比 / 命令面板 / Agent 面板只允许复用上表既有图标名（`history`、`chart-no-axes-combined`、`list-tree`、`play`、`circle-check`、`circle-x`、`octagon-x`），**不新增 SVG**——探针 `design.icon_style` 断言图标库恰好 official=42 + extended=4，任何新增都会让该步 FAIL。折叠/展开指示一律用**文字**（`展开` / `收起`）或既有 `chevron-down`，不引入箭头新图标。
> **「结果一致」徽标三态**（历史 / 对比视图 / 报告 runs 页共用）：`结果一致（严格）``circle-check` / `结果一致（抽样）``history` / `不同``circle-x`，必须带文字（不得只靠颜色）。tooltip 固定文案：「抽样一致不保证未采样区间相同；需要对 ≤2M 点云全量哈希才能严格一致」。**文案禁用「等价」**（工业语境会被读成"质量相当/可互换"）；**禁止**把 sampled 表述为「可复现保证」，也禁止写作「完全一致」。

---

## 9.2 点云测量「特征识别」与特征列表（2026-12-24 迭代 5）

> 目标：在工业点云软件常见「特征树 + 属性/详情 + 选中高亮」范式上，把自动特征抽取与逆向建模做成测量页签的一等交互；**不新增 SVG**（仍只用既有 Lucide 图标），不引入新颜色 Token。

**Ribbon「点云测量」页签（保持 6 个 Panel）**

| Panel | 按钮（icon） | 说明 |
|---|---|---|
| 算法选择 | 算法下拉 + 算法说明（`wand-sparkles`） | 不变 |
| **特征识别** | 特征抽取（`scan-search`）/ 逆向建模（`box`）/ 特征列表（`list-tree`，可勾选）/ 导出 STEP（`upload`） | 4 个 medium action，2×2 排布；「特征抽取」「逆向建模」一键切算法并执行；「特征列表」与右侧 Dock 显示态双向同步；「导出 STEP」无结果时给状态栏提示 |
| 参数配置 / 推理后端 / 执行 | 不变（唯一 accent 主按钮仍是「测量推理」） | — |
| 评估与输出 | 评估指标 / 导出测量报告（`file-text`） | 原「测量输出」Panel 并入此处，保证 Page 签 Panel 数 ≤6 |

**特征列表 Dock（`featureListDock`，右栏下半区，默认隐藏）**

- 位置：`splitDockWidget(propertiesDock, featureListDock, Qt::Vertical)`，宽度与属性栏同为 `property-panel-width`（320）；**不叠视口、不与底部 Console 争宽**。特征结果产生后自动显示并调整上下比例（下栏约 45%，260–400px 夹紧）。
- 结构（自上而下）：摘要（可换行，`fg-2`，可选中复制）→ 4 列表格（`特征`：`平面 #1`/`圆孔 #7`；`尺寸`：紧凑关键尺寸；`点`；`置信`：两位小数）→ 详情条（完整几何/点数/残差 RMS 与最大/置信/DL 一致率；未选中显示交互提示）→ 右上角「清除高亮」（`octagon-x`，未选中禁用）。
- 状态：空态（尚无特征抽取结果，明确写下一步操作）/ 有数据（摘要 + 表格）/ 选中（当前行 + 详情条 + 清除可用）/ 低置信（`confidence < 0.5` 仅把数值染 `warn`，不加边框、不铺底）/ 实体删除（自动清空并提示重新抽取）。
- 交互：单选行 → 视口高亮该特征 label；再点「清除高亮」或清除选中 → 恢复。悬停任意列显示完整详情 Tooltip。
- 禁止：假数据占位、表格横向撑破 320 栏（`QSizePolicy::Ignored` + 列省略）、在视口上方悬浮遮挡。

**视口特征高亮（着色器统一通道）**

- `RenderObject::highlightLabel`（0=关闭）驱动 `points.frag` 的 `u_highlightLabel` / `u_highlightColor`（颜色取渲染调色板 `selection`=`--selection-solid`，不硬编码）。
- 命中点：向强调色混合 62% + 提亮 16%，`alpha=1`；其余点：压向中灰暗部并 `alpha×0.38`。规则在任意着色模式（分类/标量/强度/RGB）之上生效。
- 特征抽取/逆向建模结果默认 `Classify + Qualitative8` 并**关闭缺陷脉冲**（标签覆盖 ~80% 点，脉冲会把整片点云糊成 NG 色）；其余带标签的测量/缺陷结果行为不变。
- 状态栏文案：「已高亮特征标签 #N（其余点压暗，「清除高亮」恢复）」「已清除特征高亮」；长文案 `QLabel` 改为 `QSizePolicy::Ignored` + Tooltip 全量文本，不得把主窗口顶宽（实测曾被长摘要从 1600 撑到 1935 逻辑像素）。

**无头验收断言（`--uitest`，迭代 5 新增 3 项）**

1. 特征列表 Dock 结构：停靠存在、4 列、空态文案非空、默认隐藏；
2. 特征 Ribbon 动作：4/4 命中且可用、特征列表开关可勾选并与 Dock 可见性双向联动；
3. 表解析（合成 metrics）：类型/几何文本/标签、摘要（构成/归属/均置信/DL/边界补全）、选中详情与清除恢复。

---

## 9.3 AI 助手面板与写操作审批条（2026-12-27，v1.5，参考 MossFlow）

> 参考 <https://www.pointscloud.com.cn/>（MossFlow v4.2.7）的 AI 助手界面：把「AI 是能操作工作区的 Agent」落成右栏对话面板，写操作先审批。

| 项 | 规范 |
|---|---|
| 入口 | 文件页签「智能助手」Panel（保持 5 Panel、零新增 SVG）：large action「AI 助手」（`ai.assistant`，图标 `wand-sparkles`，checkable）；快捷键 `Ctrl+J`；原指令框 `nlCommandEdit` 保留做本地短指令 |
| 容器 | `aiAssistantDock`（右栏，与属性面板**横向分栏**、同宽 `property-panel-width` 320px、默认隐藏、可拖出浮动）；`aiAssistantPanel` 宽 320、`QSizePolicy::Ignored`、`minimumWidth(0)`；Dock 宽度不再顶大主窗口 |
| 结构（自上而下） | 状态条 `aiStatusLabel`（`模式 · 模型 · 密钥掩码（来源）`）+「配置」`aiConfigBtn` → 会话条 `aiSessionCombo` / `aiNewSessionBtn` / `aiDeleteSessionBtn` → 配置面板 `aiConfigPanel`（默认折叠：`aiBaseUrlEdit` / `aiModelEdit` / `aiKeyEdit`(Password，占位显示当前掩码) / `aiVisionCheck` / `aiSaveBtn` / `aiTestBtn` / `aiResetKeyBtn` / `aiConfigStatus`）→ 对话记录 `aiTranscript`（QTextBrowser，气泡：你=fg、AI=accent、工具/提示=muted、错误=warn，背景 `surface-warm`；只允许四类角色，不用 emoji）→ 审批条 `aiApprovalBar`（默认隐藏：`aiApprovalLabel` 写 `写操作需批准：<tool>` + 影响面；`aiApproveBtn` 批准 / `aiRejectBtn` 拒绝）→ 输入区 `aiInput`（58px `QPlainTextEdit`）+ `aiSendBtn`（`scan-search` 图标） |
| 状态与空态 | 未启动：`AI 助手未启动`；启动中：`AI 内核启动中…`；就绪：`在线模型/离线指令/脚本化测试 · <model> · 密钥 <mask>（<source>）`，处理中追加 ` · 思考中…`；会话空：一行 muted 提示可问的示例；内核缺失/启动失败：状态条明示并回退本地 `CommandIntent`（并发 `statusHint` 到状态栏） |
| 审批 | 写工具（`run_algorithm` / `ui_set_params` / `restore_snapshot` / `undo_snapshot` / `build_reports` / `create_skill` / `update_skill`）触发 `need_approval` 事件后显示审批条；点「批准」才发 `approval allow=true`，点「拒绝」回填 `USER_REJECTED` 且不产生任何写入；审批条出现期间不阻塞输入但单飞行（发送按钮禁用、`思考中…`） |
| 交互约束 | 对话进行中禁止切换/删除会话（桥侧同样拒绝并发，返回 `BUSY` 事件）；`--uitest` 以 `PCDV_AI_MOCK_FILE` 脚本化内核，断言 6 项（Dock 结构 14 控件、开关联动、mock 对话、`ui_action→view.grid` 生效、拒绝不落盘、`ui_capture_view` 整窗截图）；`--docshots` 新增 `17_ai_assistant.png`、`18_ai_approval.png`（共 22 张） |
| 禁止项 | 不在面板内嵌任何密钥明文（只显示掩码）；不在 Ribbon 新增页签；不引入新图标库/新 SVG；不完全透传桥事件到 UI（`ui_request` 由主窗口白名单执行）；错误不得静默（必须有错误气泡或状态栏提示） |

## 9.4 工业级工作台细节（2026-12-27，v1.6，10 轮迭代）

> 用 `--panelshots` 逐面板截图后对照工业计量/AOI 惯例补齐的 10 处；完整前后对比与截图索引见 `docs/panel-audit.md`。

| 区域 | 规范 |
|---|---|
| HUD 空态 | 视口中央引导卡（600×274 上限，小视口 `qBound(280, w-64, 600)`）：标题 + 支持格式 + ①导入数据 ②配置算法 ③执行读结论 三步 + 快捷键脚注；仍为纯 QPainter 绘制，不进 GL、不拦鼠标 |
| 数据树 | `dbTreeDock` 内为 `dbTreePane`：顶部 `dbTreeFilter`（`scan-search` 前导图标 + 清除按钮，占位「筛选名称…」）+ `DBTreeWidget` 三列（`名称 / 点数 / 显`，列宽 Stretch / 68 / 30；第 3 列 `eye` / `eye-off` 点击切换可见性，禁选中）；分组行 `场景 (n)` / `结果 (n)`；结果行图标用 accent；筛选时不匹配子行隐藏、空组隐藏、命中组自动展开；`modelReset` 排队后恢复筛选与选中 |
| 工作上下文条 | `WorkContextBar`（`workContextBar`，28px，位于 Ribbon 下视口上）：数据集（选中实体·点数 或 实体数·合计点）/ 当前（页签标题 · 算法 id 或「未选择算法」）/ 后端（显示名 · 设备；未就绪 warn 色 +「（未就绪）」）/ 最近运行（`run_id · 合格/不合格/未判定`，按判定着色）/ 右端「单位 mm · 视口坐标 X/Y/Z」；值标签 `QSizePolicy::Ignored + setMinimumWidth(0)`，横向压缩不改窗口宽；与 `out/ai/context.json` 同一 `workspaceContext()` 快照 |
| 指标读数 | `MetricsPanel` L2 改两行式：主行 `key (unit)`（12px fg-2，超长省略带 tooltip）+ 实测值（`metricValue/metricPass/metricFail` 22px 等宽，纯数值不带单位）；次行 `metricVerdictIcon`（✓ success / ✗ danger / · muted，16px）+ `metricThreshold`「判据 ≥ 0.75 · 达标 / ≤ … · 超差 / 判据 — · 仅记录」；结论卡追加 `metricCounts`「判据 N · 达标 a · 超差 b · 仅记录 c」；指标卡底 `metricFoot`「耗时 N ms · 设备 ort/cpu · 来源 …」；保留 `metricBadgePass/Fail/Warn`、`metricDimHint`、`metricPrimitiveHint` 契约 |
| 运行历史 | 工具栏新增结论筛选 `runFilterVerdict`（全部结论 / 合格 / 不合格 / 已出结果 / 失败中止）与计数 `runCountsLabel`「共 N 条 · 合格 a · 不合格 b · 已出结果 c」；列语义色只染文字（合格 success、不合格 danger、失败/中止 danger/warn、已出结果 fg-2）；对比区与运行列表**左右并排**（列表:对比 = 3:2，对比最小宽 360，Δ 表 200px 上限）；Dock 打开高度 `max(Token 320, 窗口高×40%)` |
| 快捷键帮助 | `ShortcutsPanel`（`shortcutsPanel`，内嵌浮层 820px 宽，`Qt::Popup` 之外不新建顶层窗）：`shortcutsTitle`「快捷键与操作帮助」+ `shortcutsCloseBtn`；四组卡：文件与数据 5 / 执行与面板 6 / 视图与相机 8 / AI 助手 4 = 23 条（键帽 `shortcutKey` 150px 等宽 + 说明 `shortcutDesc`）；入口：`F1`、`Ctrl+/`、命令面板「快捷键与操作帮助」（`help.shortcuts`，Palette 分类「帮助」）；`Esc` 或关闭按钮收起 |
| Toast | `ToastHost`（`toastHost`，中央容器子控件、`WA_TransparentForMouseEvents`）：顶部居中（`w = qBound(260, 中央宽/3, 420)`，y=上下文条下 12），最多 3 条；单卡 `toastCard`（`surface-warm` 底 + 1px `border-soft` + 左侧 3px 语义条 + `circle-check/circle-x/circle-dot` 图标 + `toastText` 12px fg）；分级：失败/错误/无效/无法/不存在/未就绪/拒绝→error，已/完成/成功/就绪/通过→success，其余 info；3.2s 自动消失（QPointer 守卫），同文案 1s 去重，「推理中」进度不弹；来源：文件页与四个算法页 `statusMessage` |
| 参数表单 | `AlgorithmParamForm` 标题行 = `sectionTitle` + `paramCountLabel`「N 项」+ `paramResetDefaults`「重置默认」（`history` 14px 图标，schema 为空时隐藏禁用）；`resetToDefaults()` 用 `m_defaults`（schema default）经 `applyValues` 回填 |
| AI 助手 | 转录区下方新增三枚快捷 chips `aiQuickExplain`「解释最近运行」/`aiQuickCompare`「对比最近两次」/`aiQuickState`「工作区状态」（11px，Ignored+最小宽 0，三枚平分），点击 = 填入输入框并发送；busy 时与发送按钮一起禁用 |
| 面板巡检与自检 | `--panelshots=<dir>` 13 张（`01_empty_state` … `13_console_expanded`）；`--uitest` 新增 6 项断言：上下文条（切页签随动）、数据树三列/筛选/显隐、指标读数（独立 `MetricsPanel` 合成数据）、参数重置（真实 schema）、快捷键浮层、Toast 分级；空场景 35 项、带点云 36 项 |

**禁止项（沿用并新增）**：新颜色只用 Token（success/danger/warn/accent/muted/fg-2）；不新增 SVG；toast 不得遮挡色标条/左上 HUD 读数（固定顶部居中）；任何新面板必须把横向最小宽度压到不把主窗口顶宽（打开 AI 面板仍 1600 逻辑宽 → 2400×1440 截图）；不用 emoji 作图标。

## 9.5 智能分割工作台（2026-12-29，v1.8，Ribbon 第 6 页签）

> 详细算法/模型/导出与 10 轮审计记录见 `docs/segmentation.md`；本节锁定 UI/交互契约。

| 区域 | 规范 |
|---|---|
| Ribbon 页签 | 新增第 6 个 Category「智能分割」（快捷键 `6`；CommandIntent 关键词：智能分割/图像分割/分割推理/segment/seg）。5 个 Panel（≤6）：`图像输入`（导入图像 `folder-open` / 深度+RGB `import` / 示例图像 `file-text`，Large）· `提示工具`（点提示 `crosshair` / 矩形 `box` / 圆形 `circle-dot` / 套索 `lasso`（新增 Lucide 图标，属既有库）/ 清除提示 `octagon-x`，Medium，前 4 个 checkable 互斥）· `模型与执行`（`segModelCombo` Wide 190px + 「执行分割」`play` 唯一 accent 主按钮）· `传统辅助`（`segAssistCombo` 170px + 「相似物体」`layers-3` checkable 默认开）· `结果导出`（导出结果包 `upload` / 导出掩膜 `list-tree` / 导出叠加图 `palette` / 显示叠加 `eye` checkable / 清除结果 `x`） |
| 模型下拉内容 | 按注册表顺序分组：**自训 DL**（PromptUNet · U-Net / PromptASPP · 多尺度（**默认**）/ SaliencyNet · 显著性）→ 分隔线 → **开源 SOTA**（SlimSAM · SAM 蒸馏（8bit）/ MobileSAM · TinyViT / SAM 2.1 Hiera-Tiny（uint8）/ DINOv3-Proto · ViT-S/16（免训练）/ PicoSAM3 · 超轻框提示（1.37M））→ 分隔线 → 传统三项（图割 / 区域生长 / 分水岭）。每项 tooltip 附「描述 + 来源 + 许可」；模型文件缺失（或 `data_file`/解码器外置权重缺失）时该项禁用并标「（未就绪）」，用 `filesReady()` 判定不加载会话（启动不变慢）。辅助下拉：无后处理 / 引导滤波细化 / 区域生长精修 / 分水岭修边 / 图割融合（默认）/ DeepRefine 细化 |
| 画布覆盖层 | `SegCanvasWidget`（objectName `segCanvas`）为 `m_views` 子控件，仅页签 6 可见，`resize/move/show` 事件同步 `setGeometry(m_views->rect())` 并 `raise()`；不拦截其它页签；空态卡片 460–660×330（标题/说明/①②③步骤/支持格式与手势脚注，Token 配色灰底圆角）；有图时左上 HUD（两行：文件·尺寸·类型·位深·缩放；提示计数·实例数·相似数·耗时·引擎+辅助，`accent` 3px 竖条）+ 底部 34px 工具提示条（左：当前工具操作提示；右：悬停像素 `x/y · RGB · D`） |
| 画布交互 | 点工具：左键正点（绿 `+` 圆点 r=8px 白描边）/ `Shift+左键` 负点（红 `−`）；矩形/圆形/套索：左键拖拽实时预览（虚线 accent + 淡填充；圆形含半径线）；松开生效（最小尺寸 4px / 4px / 3 点）；区域提示替换旧区域与旧点，已有区域时点选可叠加；滚轮 1.25×/格以光标为锚缩放（0.5–16×，HUD 显示百分比）、中键拖拽平移、双击复位；悬停实时刷新像素读数 |
| 叠加层 | 实例色取自 `pcdv::seg::instanceColor(label)`（12 色定性调色板，主目标=accent 蓝）；alpha：普通主 108 / 相似 86；选中实例 175；有选中时其它压暗为主 85 / 相似 58；勾选隐藏的实例不绘制；徽标 `1 主` / `2`…（选中实例徽标加 1.8px 白描边）；点/区域提示始终绘制在叠加层之上；显示通道=原图时底图为 RGB/灰度；深度伪彩（Viridis，无效像素 `nanPoint` 灰）/ 深度灰度（无效像素 24 灰）仅换底图，叠加层不变 |
| 右栏面板 | `SegmentationPanel`（`segmentationPanel`）为 `m_rightStack` 第 3 页（页签 6 时显示；`propertiesDock` 标题临时改为「智能分割」，其它页签恢复「属性 / 算法参数」）。结构：图像信息 `segImageInfo`（文件·尺寸·类型·位深；深度时追加深度文件/位深/有效像素/标定范围与 scale/offset）→ 显示通道 `segDisplayCombo`（无深度时禁用并禁用第 2/3 项，有深度时启用）→ 提示与结果 `segPromptInfo`（工具 + 提示摘要；SaliencyNet 附「可无提示自动分割」说明；DINOv3-Proto 附「需点/区域提示（建议配图割融合）」；PicoSAM3 附「仅框提示（请用矩形/圆/套索框选目标；点提示为近似）」）/ `segSummary`（引擎+辅助·实例数·相似数·主目标占比·耗时·深度加权/自动分割/DL/note）→ 参数（`segFindSimilarCheck`、`segSimilaritySlider` 50–98 默认 78、`segDepthWeightSlider` 0–100 默认 65（无深度禁用）、`segMinAreaSlider` 2–100 默认 12，均带右对齐数值标签）→ 实例列表 `segInstanceSummary` + `segInstanceTable`（4 列：实例/面积/相似/占比；行色块与画布徽标同色；`1 主目标` / `n 相似`；checkbox 勾选显隐；`ResizeToContents` + 无横向滚动）→ 空态 `segInstanceEmpty` / 详情 `segInstanceDetail`（选中行显示 面积/占比/bbox/均值 RGB/深度） |
| 交互信号闭环 | 画布点/区域 → 控制器追加提示 → **自动重算**；下拉切换/滑块释放（180ms 防抖）/ 相似物体开关 → 有提示或 Saliency 时自动重算；实例行选中 → `selectRow(label)` → `canvas.setSelectedLabel` + 详情条更新 + 状态栏；checkbox → `hiddenLabels` → 画布重绘叠加；导入新图 → 清空提示/结果/缩放/显示通道=原图；`清除提示` 同时清结果；`清除结果` 保留提示 |
| 反馈与宽度纪律 | 状态栏 `statusMessage` 显示所有动作；toast 仅关键事件（导入成功/失败、导出成功、分割失败、清除结果、显式「执行分割」完成），避免自动重算连点导致 toast 堆叠遮挡 HUD；`SegmentationPanel` 内所有标签 `wordWrap + Ignored + minWidth 0`、滑块/表格 `Ignored`，保证 320px 右栏与窗口 1600×960 逻辑尺寸不被撑宽（uitest 断言窗口尺寸不变）；HUD/toast/状态栏超长文本省略 + tooltip |
| 导出反馈 | 导出成功：toast + 状态栏「已导出分割结果包：out/exports/seg_<ts>（4 文件）」；单文件导出显示绝对路径；`--segshots` 截图 `13_seg_export.png` 验证 toast |
| 上下文条 | 页签 6：`智能分割 · <文件名> · <类型> · <N 实例 / 尚无结果>`；`workspaceContext().segmentation` 含 active/image/prompts/options/result{engine,assist,dl_used,instances,similar,elapsed_ms,note,list}/last_export |
| 无头验收 | `--uitest` 共 9 项分割断言：页签结构/模型下拉/画布对齐（含 SOTA 5 条目与来源许可 tooltip）、工具互斥、RGB 点提示自动分割+相似目标（6 实例）、实例选中/逐实例显隐/详情、清除提示、深度+RGB 自动配对+深度加权+显示通道切换+导出（4 文件/掩膜像素数/JSON）、传统模型切换+页签还原、**开源 SOTA 模型实跑（SlimSAM 点提示 + DINOv3-Proto+图割 + PicoSAM3 矩形框，窗口宽度不变）**；空场景 **44** 项、带点云 **45** 项。`--segshots` **18** 张实机交互截图（`01_seg_empty` … `14_seg_zoom` + `15_seg_slimsam` / `16_seg_dinov3_proto` / `17_seg_sam2`（权重未拉取时自动 SKIP）/ `18_seg_picosam3`）；SOTA 后端与权重分发见 `docs/segmentation.md` §6.4 / §13 |

**禁止项**：不得在画布组件里堆业务逻辑（只发手势/收状态）；不得新增第二套实例调色板（必须用 `instanceColor`）；DL 模型不可用时不得静默换成经典结果（必须显式报错或下拉禁用）；不得为分割页签再新增会撑宽右栏的最小宽度；不得用 emoji 作图标。

## 10. 组件状态基线（QSS 落地检查表）

每个交互控件至少覆盖：default / hover / pressed / focus / disabled / loading / error。

| 组件 | 关键状态定义 |
|---|---|
| Ribbon 主按钮（执行） | accent 实色；hover=accent-hover；pressed=accent-active；disabled=灰面+meta 字；loading=spinner 替换图标+可中止 |
| Ribbon 普通按钮 | surface-warm 面+1px border；hover 边框亮一档；checked（模式类工具）= accent 半透明底+accent 边框 |
| 输入框/数值框 | #17181A 底+1px border；focus=1px accent 边框；error=1px danger 边框+danger 提示文字在字段下方 |
| DB Tree | 选中=selection-bg 半透明；hover=亮一档；拖拽目标=accent 虚线框 |
| 进度条 | 4px 高、accent 填充、不确定态=accent 来回扫（150ms ease） |
| 状态灯 | 8px 圆点：success/warn/danger，含 800ms 脉冲（运行中） |
| 空状态 | 视口无数据：视口中央 muted 色 12px 提示"导入点云或深度图开始"+主按钮引导；DB Tree 空：无实体的占位说明 |

---

## 11. 禁止清单（本项目 Do Not）

1. 紫色→粉色渐变任何形态（P0）
2. emoji 作功能图标（P0）——正则 `[\x{1F300}-\x{1F9FF}\x{2600}-\x{27BF}]` 扫描必须零命中
3. 硬编码颜色——QSS 与代码一律引用 Token（唯一例外 #fff 作为 accent-on）
4. Lorem ipsum / 占位假文——所有示例数据用真实格式（如 `pointcloud_0042.ply (48.2M 点)`）
5. 纯黑 #000 背景 / 纯白 #fff 正文
6. 默认靛蓝 #6366F1 及 Tailwind 默认色
7. 卡片彩色左边框强调（AI 模板味）
8. 装饰性毛玻璃/发光边框
9. 动效 >400ms 或纯装饰动画
10. 千篇一律 Hero 结构（本软件无营销页，工作区即首屏）

---

## 12. 后续工作

- Phase 2：产出 `design-system/MASTER.md` + `design-tokens.json` + `design-tokens.css`（QSS 生成规则）+ 四页签各自的 `pages/*.md` Override
- 已对齐（无需再确认）：SARibbon 双层主题注入机制（架构 §2.4）；HUD 归属 Qt 覆盖层（架构已裁决文本走 Qt、不进 GL）
- 与 PM 确认：评估指标的最终清单（影响评估 Panel 的字段设计）；后端选择器与 PRD 中 `device_hint_json` 的 `backend` 枚举值需统一（UI 显示名 ↔ `ort|torch|trt|open3d` 内部标识映射，见 §6.6）

---

## 13. 变更记录（Change Log）

> 增量更新只追加，不重写历史裁决。既有裁决（Dark-only / 中文界面 / 四页签四区 / HUD 归属 Qt 覆盖层 / SARibbon 双层主题注入 / 钢青主色 / Noto Sans SC + JetBrains Mono / Lucide 图标库）全部继承不变。

| 日期 | 变更项 | 变更前 | 变更后 | 影响章节 |
|---|---|---|---|---|
| 2026-12-03 | 产品正式名称 | 文档标题仅写工程代号 PCDV | 明确产品正式名 **鉴云 CloudSentry**，PCDV 降为内部工程代号；界面语言中文 | 文档标题、§0 |
| 2026-12-03 | 推理后端 | 双后端（ONNX 主 + LibTorch 兜底） | **四种全支持、4 选 1**：libtorch / ONNX Runtime GPU / TensorRT / Open3D 内置 ML；新增后端选择器规范 | §0、§5.1/5.2、§6.6、§9.1、§12 |
| 2026-12-03 | 算法与结果面板 | 每方向多 SOTA + 经典基线对比矩阵 | **MVP 每方向 1 个 SOTA**（去噪 PointCleanNet / 配准 FCGF+ICP / 检测 PointNet++），结果面板简化为前后对比，去掉多算法对比矩阵 | §6.2/6.3/6.4、§6.5、§0 |
| 2026-12-03 | 竞品调研补充 | 3 个竞品 | 新增 PolyWorks/GOM 工业计量软件（色谱语义 + 深色模式来源） | §1.4、§0 |
| 2026-12-03 | 新增细化章节 | — | §5.3 间距栅格、§6.5 结果面板层级、§7.1 视口元素规范、§9.1 图标语义清单 | 各对应章节 |
| 2026-12-03 | 三个 SOTA 具体选型（PM 收敛名单，本条覆盖上条算法行） | 去噪 PointCleanNet（CC BY-NC 4.0 禁商用，已排除）/ 配准 FCGF+ICP / 检测 PointNet++（有监督分割） | **去噪 DMR-Denoise（MIT）/ 配准 GeoTransformer（MIT，直接输出变换、无需 RANSAC）/ 检测 PointCore（无监督少样本异常检测，输出异常热力图）**；每方向保留 1 经典基线，UI 结构不变；PointCore 仓库 LICENSE 缺失、商用授权待用户裁决，UI 文案中性不写死「已获授权」 | §6.2/6.3/6.4、§6.5、§4、§13 |
| 2026-12-03 | 与架构 v1.2 接口契约对齐 | 后端内部标识 UI 用 `ort-gpu/libtorch/tensorrt/open3d-ml`、就绪探测未定义接口、Open3D 描述偏「内置 ML 引擎」 | 后端内部标识统一为 `ort/torch/trt/open3d`（与 `device_hint_json.backend` 单一口径，ADR-020）；就绪灯与状态栏只依赖 `InferenceManager::backend_status()`、不硬编码探测；Open3D 适用场景改「经典基线/几何算子」；§9.1 补 `lucide-extended` QRC 打包契约与 Phase 3 对照要求；缺陷页签图标语义改「异常热力/异常分数」（配合 PointCore） | §6.6、§9.1、§13 |
| 2026-12-03 | 缺陷 SOTA 最终回退 PointNet++（用户最终裁决，覆盖上两条检测算法行） | 检测 PointCore（仓库 LICENSE 404、无授权不可商用） | **检测改回 PointNet++ 有监督语义分割（自有实现，无第三方 license 风险）**；参数恢复类别数/置信度阈值；指标改每类召回率/误检率 + 有 GT 附 AUROC；移除「LICENSE 缺失 / 中性表述禁令」字样；图标语义恢复「缺陷高亮/类别/计数」。去噪 DMR-Denoise、配准 GeoTransformer、四后端契约均不变 | §6.4、§6.5、§9.1 |
| 2026-12-03 | 算法注册 id 显示名映射（架构 v2.0 同步） | UIUX 未列注册 id | §6 补「显示名 ↔ 注册 id」映射：`denoise.dmrdenoise` / `register.geotrans-icp` / `defect.pointnet2-seg`（架构已确认），经典基线 id 待架构 `pcdv_list_algorithms()` 确定后补、UI 不预设 | §6（Ribbon 规则后）、§13 |
| 2026-12-03 | 补齐三个经典基线 algo_id（架构 v2.0 §11.1） | §6 映射表仅 3 个 SOTA id，经典基线标注「待补」 | 补入 `denoise.sor` / `register.icp` / `defect.normal-anomaly`，全量六个 id 与架构 §11.1 一一对应；显示名与 §6.2/6.3/6.4 对齐；保留「以 `pcdv_list_algorithms()` 返回为准」说明 | §6（Ribbon 规则后）、§13 |
| 2026-12-23 | 文件页签新增第 5 个 Panel「记录」（迭代 2 落点） | 文件页签 4 个 Panel（导入 / 导出 / 深度图显示 / 智能助手），无历史与对比入口 | 新增「记录」Panel：large action「运行历史」（`history`）打开底部运行历史 Dock、「运行对比」（`chart-no-axes-combined`）打开非模态对比对话框；**不新增 Ribbon 页签**，Panel 数 5 ≤ 6 合规；两个 action 非 accent 主按钮 | §6.1、§6.5 |
| 2026-12-23 | 结果面板新增「评测明细」卡片位（迭代 3 落点） | §6.5 只有 L1 结论 / L2 指标 / L3 证据三层，无逐类评测可视化 | 新增 §6.5.1：`metrics_json` 含评测对象时在 L2 与 L3 之间追加「评测明细」卡片——混淆矩阵（对角 success / 非对角 danger，只染数值不铺底）+ 每类 P/R/F1 表 + PR 曲线（**单色 accent 折线** + `borderSoft` 网格）；类目 >4 折叠为摘要 + 非模态完整矩阵对话框；只读、不新增色值、不新增图标 | §6.5、§6.5.1 |
| 2026-12-23 | 结果面板层级与数值口径（迭代 2 落点） | L1 结论卡内混排 70–80 字口径说明；指标 key 与阈值拼成 `chamfer / 50 ≤`；值统一 22px mono + `'g',6`，320px 右栏数值被裁 | L1 结论 / L2 关键指标（≤3，阈值独立第三列，值 22px）/ L3 全量明细（折叠，值 16px）/ L4 口径与来源（折叠，默认收起）；值精度 `'g',4`，`elapsed_ms` 取整不再拼单位；长 key 省略号 + tooltip。**run 级结论词保持 `合格 / 不合格 / 已出结果`（unknown 附一行原因），不写「失败」**（失败/中止是执行状态，不是 verdict） | §6.5 |
| 2026-12-23 | 新增运行历史 / 对比 / 命令面板 / Agent 面板的图标语义口径 | §9.1 图标语义清单未含这些入口 | 本轮新增 UI **零新增 SVG**（探针断言图标库恰好 official=42 / extended=4），只复用既有 7 个语义名：`history`（运行历史）、`chart-no-axes-combined`（运行对比 / 趋势）、`list-tree`（命令面板 / 实例列表）、`play`（执行 / 进行中）、`circle-check`（通过）、`circle-x`（失败 / 误报）、`octagon-x`（漏检 / 中止）；对比视图的**「结果一致」徽标三态**：结果一致（严格）= `circle-check`、结果一致（抽样）= `history`、不同 = `circle-x`，tooltip 固定「抽样一致不保证未采样区间相同；需要对 ≤2M 点云全量哈希才能严格一致」（文案不用「等价」） | §9.1、§6.1、§6.5 |

| 2026-12-23 | 运行历史 Dock 与表结构定稿（架构拍板） | 曾考虑 `tabifyDockWidget(consoleDock, runHistoryDock)` 合并页签；历史表 6 列无 run 级结论 | 运行历史为**独立底部 Dock、默认隐藏**（不与 Console 合并；Console objectName/折叠高度/`Ctrl+\`` 行为零改动）；历史表 **7 列**：时间/算法/后端/输入/状态/**结论**/主指标，列 id 固定 `col_*`，结论列词表与 §6.5.0 同源（`合格/不合格/已出结果`，`status != succeeded` 显示 `—`）；新增 6 个布局 token（`layout.runHistoryPanelHeight / agentPanelHeight / compareDialogWidth / compareDialogHeight / commandPaletteWidth / commandPaletteMaxRows`，最后一个为**计数**不是 px），四处镜像同改；`runHistoryDock`/`agentDock` 子树禁用 `floatTool`/`segmented` 作 objectName | §6.1、§6.5.0、§13 |

| 2026-12-24 | 测量页签「特征自动识别抽取 / 逆向建模」UI（迭代 5） | 测量页签 6 Panel（算法选择/测量输出/参数配置/推理后端/执行/评估），无特征列表；渲染无实例高亮通道 | 新增 §9.2：测量页签保持 6 Panel，新增「特征识别」Panel（特征抽取 / 逆向建模 / 特征列表 / 导出 STEP，复用 `scan-search/box/list-tree/upload`，零新增 SVG），原「测量输出」并入「评估与输出」；右侧新增「特征列表」Dock（上下分栏、4 列 + 详情条 + 空态 + 清除高亮），选中行经 `highlightLabel` 着色器通道高亮对应特征、其余点压暗；长状态栏文案不再撑宽窗口 | §9.2、§6.1、§6.5、§13 |
| 2026-12-27 | 内置 AI 助手面板与写操作审批条（v1.5，参考 MossFlow） | 仅文件页签「智能助手」一行指令框（`nlCommandEdit`，本地 CommandIntent） | 新增 §9.3：`aiAssistantDock` 右栏 320px（与属性面板横向分栏、默认隐藏）、文件页签「智能助手」新增「AI 助手」动作（`wand-sparkles`，`Ctrl+J`），会话/配置/对话/审批/输入五段结构；写操作弹审批条，拒绝回填 `USER_REJECTED` 不落盘；无密钥走离线指令；uitest 新增 6 项（29/30 PASS），docshots 新增 2 张（22/22） | §9.3、§6.1、§13 |
| 2026-12-27 | 工业级工作台细节改造（v1.6，10 轮迭代） | 空态两行字；数据树两列无筛选；无全局上下文条；指标 key/阈值拼串且 22px 带单位溢出；运行历史无结论筛选/无计数/对比挤列表；无快捷键帮助/Toast；参数无重置；AI 无快捷问题；仅 docshots 业务截图 | 新增 §9.4：HUD 空态三步卡；数据树三列（眼睛显隐 + 名称筛选 + 分组计数）；28px `WorkContextBar`；指标两行式读数（判据统计 + 耗时/设备脚注）；运行历史结论筛选/计数/语义色/并排对比；`ShortcutsPanel`（F1/Ctrl+/，22 条）；`ToastHost`（顶部居中 3.2s）；参数 `N 项` + 重置默认；AI 三枚快捷 chips；`--panelshots` 13 张面板巡检 + uitest 新增 6 项（35/36 PASS） | §9.4、§6.1、§13 |
| 2026-12-29 | 智能分割工作台（v1.7，Ribbon 第 6 页签，10 轮迭代） | 仅有 5 个页签（文件+四算法）、2D 图像只能看深度图；无图像交互提示分割与相似物体搜索；无 DL 分割模型 → 新增第 6 页签「智能分割」：5 Panel（图像输入/提示工具/模型与执行/传统辅助/结果导出），画布覆盖层 `segCanvas` + 右栏 `segmentationPanel`（第 3 页）；4 个 ONNX 模型（PromptUNet/PromptASPP/SaliencyNet/DeepRefine）+ 传统图割/区域生长/分水岭 + 5 种辅助自由组合；点/矩形/圆/套索手势与实例高亮/显隐/导出；`--segshots` 14 张 + uitest 8 项（43/44 PASS） | §9.5、§6.1、§13 |
| 2026-12-29 | 开源 SOTA 分割模型接入（v1.8，10 轮迭代） | 主模型下拉只有 4 个自训小模型；无 SAM 家族 / DINOv3 等开源强模型可选 → 新增 4 个开源 SOTA 后端：SlimSAM（13 MB 入库）/ MobileSAM / SAM 2.1 Hiera-Tiny（uint8，原生框提示）/ DINOv3-Proto（ViT-S/16 8bit + 原型匹配，免训练）；下拉按自训/SOTA/传统分组并带来源+许可 tooltip；`filesReady()` 不加载会话判就绪；SAM 嵌入缓存（二次提示 33 ms）；`tools/fetch/fetch_seg_sota.py` 按 sha256 拉取大权重；`out/models` 改目录联接；`--uitest` 新增 SOTA 实跑断言（44/45 PASS）、`--segshots` 17 张、gtest 92/92 | §9.5、§13 |
| 2026-12-29 | 追加 PicoSAM3 超轻框提示模型（v1.8.1） | 上游 `pbonazzi/picosam3` 源码与 `LibrePicoSAM3pico.pt` 后台下载完成后，按原计划补齐第 5 个 SOTA 模型（1.37M CNN，5.5 MB 入库，`kind=pico`，单框 ~4 ms CPU）；下拉新增「PicoSAM3 · 超轻框提示（1.37M）」，提示面板标注「仅框提示（矩形/圆/套索；点提示为近似）」；SOTA 实跑断言追加矩形框用例、`--segshots` 18 张（新增 `18_seg_picosam3`）、gtest 93/93 | §9.5、§13.6 |

**下游同步状态（已闭环）**：后端枚举与 `backend_status()` 接口已由架构在 ARCHITECTURE.md v1.2 §5.2/§5.5 + ADR-020 确认落地；Lucide 扩展图标 QRC 归属已在架构 §2.4 补齐。UIUX 本轮已按架构标识统一口径，Phase 1 一致性检查对齐完成，无遗留待确认项。
