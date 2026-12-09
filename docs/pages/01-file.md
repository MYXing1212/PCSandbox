# 页面提示词：文件页签（File Ribbon Tab）

> 权威依据：`docs/SPEC.md` v1.0 §7 页面清单 / §8 设计 Token / §9 AC-01/02/08/09/12/13/15；`docs/UIUX.md` v1.2 §5/§6.1/§6.6/§7.1/§9.1。
> 主题：Dark-only。实现栈：Qt 6.5.3 + SARibbon + QOpenGLWidget + 自研 GLSL。
> **Token 前置**：本页所有颜色/字体/间距/尺寸/动效一律引用 `design-system/design-tokens.json` 与 `design-tokens.css` 变量，页面代码与 QSS 中禁止出现任何裸色值（唯一例外 `--accent-on`）。下方表格里的 `var(--x)` 即引用方式。

---

## 1. 四区布局中的位置

文件页签是**默认打开页签**，承载全局数据与视图控制，不切换中央区域职责。

```
┌─────────────────────────────────────────────────────────────────────┐
│ Ribbon 页签栏 [文件*][点云去噪][点云配准][缺陷检测]   ← 本页选中态      │  --ribbon-tab-height
├─────────────────────────────────────────────────────────────────────┤
│ Ribbon 面板区 [导入][导出][视图控制][渲染控制][视口布局][主题]        │  --ribbon-panel-height
├──────────┬──────────────────────────────────────┬───────────────────┤
│ DB Tree  │ 中央视口区（本页主角：单/双/四视口） │ 属性面板           │
│ 280px    │ 视口内 HUD 由 Qt 覆盖层绘制          │ 320px（实体属性） │
├──────────┴──────────────────────────────────────┴───────────────────┤
│ Console 日志面板（120px，可折叠）+ 状态栏（24px）                    │
└─────────────────────────────────────────────────────────────────────┘
```

- 左 DB Tree 宽 `var(--db-tree-width)`，可折叠为 32px 图标条；右属性面板宽 `var(--property-panel-width)`，可折叠。
- 视口右缘色卡宽 `var(--colorbar-width)`，随活动标量场显隐。
- 分隔条 `var(--splitter-width)`，色 `var(--border)`，可拖拽。
- 四个 DockWidget 均可停靠/浮动/折叠，但**默认布局锁定**上式结构。

---

## 2. 控件清单（Ribbon Panel 组）

| Panel 组 | 控件 | 图标语义（Lucide 名 / 尺寸） | Token 引用 |
|---|---|---|---|
| 导入 | 导入点云（PLY/PCD/LAS/LAZ/OBJ/STL）、导入 16bit 深度图（PNG/TIFF）、最近文件 | `folder-open`/32、`history`/20 | 按钮 `var(--surface-warm)` + 1px `var(--border)`；文字 `var(--fg)` |
| 导出 | 导出点云（PLY/PCD）、导出结果（CSV/PNG 截图）、导出报告（P1） | `upload`/20、`file-text`/20 | 同上 |
| 视图控制 | 俯/仰/前/后/左/右、等轴测、贴合包围盒（F）、网格与坐标轴开关（G） | `scan`/20、`box`/20、`maximize-2`/20、`grid-3x3`/20、`axis-3d`(扩展)/20 | 选中态底 `var(--selection-bg)` + 边框 `var(--accent)` |
| 渲染控制 | 着色模式（法线/高度/强度/分类/标量场）、ColorMap 选择（viridis/turbo/coolwarm/灰度）、点大小滑条、LOD 开关与级别、法线线段开关 | `palette`/20、`circle-dot`/20、`layers-3`/20、`move-3d`/20 | 滑条 chunk `var(--accent)`；轨道 `var(--surface)` |
| 视口布局 | 单视口 / 双视口对比 / 四视口、相机链接开关 | `square`/20、`columns-2`/20、`layout-grid`/20、`link`/`unlink`/20 | 选中态同视图控制 |
| 主题 | 视口背景档位（默认 `var(--viewport-bg-1)` / 中性 `var(--viewport-bg-2)`） | `contrast`/20 | 仅切视口渲染背景，**不切 UI 主题** |

**本页不涉及 algo_id**——算法下拉只在三个算法页签出现（见 02/03/04）。

---

## 3. 状态与交互

### 3.1 导入流程（AC-01 / AC-02）

| 阶段 | UI 表现 | Token |
|---|---|---|
| 触发 | 点「导入点云」→ 系统文件对话框（过滤 PLY/PCD/LAS/LAZ/OBJ/STL） | — |
| Loading | 状态栏任务段显示「加载 pointcloud_0042.ply  42%」+ 进度条；DB Tree 临时节点 spinner（`loader`/16 旋转） | 进度 `var(--accent)`；文字 `var(--fg-2)` |
| Success | ≤30s 内视口可见；Console 追加 `INFO 加载 pointcloud_0042.ply（48.2M 点）`；DB Tree 新增实体 | Console INFO 用 `var(--fg-2)` 非 info 色（避免色彩噪音） |
| Error | Console `danger` 色记录失败原因 + 文件名；DB Tree 不残留空节点；保留重试入口 | `var(--danger)` |
| Edge | 超长文件名在 DB Tree 与 Console 省略号截断，tooltip 显示全名 | `var(--muted)` tooltip |

- 导入后 LOD 构建走工作线程，进度回状态栏；视口初始用包围盒代理绘制，叶节点 VBO 惰性上传。
- 导入完成即断言 ≥30fps（AC-02），不达标在 Console 以 `warn` 色提示。

### 3.2 视口交互（对标 CloudCompare）

| 交互 | 操作 | 反馈 |
|---|---|---|
| 旋转 / 平移 / 缩放 | 左键拖拽 / 中键拖拽（或 Space+左键）/ 滚轮 | 实时重绘；指针 grab/grabbing |
| 框选 | Alt+左键拖矩形 | 半透明填充 `var(--box-select-fill)` + 1px `var(--accent)` 边框 |
| 点选 | Ctrl+左键单击 | 6px `var(--accent)` 圆环脉冲一次（`var(--motion-fast)`）；坐标写属性面板 |
| 测量 | 激活工具后两点点击 | 两点连线 + mono 距离标签，Qt 覆盖层绘制 |
| 快捷键 | 1/2/3/4 切页签；F 贴合；G 网格/坐标轴；Esc 中止当前工具 | 状态栏左端显示当前模式 |

### 3.3 视口视觉元素（§7.1；HUD 归属 Qt 覆盖层，不进 GL 管线）

| 元素 | Token | 默认态 |
|---|---|---|
| 视口背景 | `var(--viewport-bg-1)` / `var(--viewport-bg-2)` | 默认档 |
| 地面网格 | `var(--grid-line)` | 开（G 切换） |
| 坐标轴 | `var(--axis-x)` / `var(--axis-y)` / `var(--axis-z)` | 右下角常驻，可关 |
| 包围盒 | `var(--selection-border)`，1px 虚线 + 8 角点 | 选中时显示 |
| 法线 | `var(--normal-line)`，线段，密度过高抽稀 | 关 |
| HUD | `var(--fg-2)`、`var(--text-xs)` mono：左上点数/LOD/FPS，左下 Scale 标尺，右上活动标量场名 | 常驻可折叠 |

### 3.4 NaN 标量点（AC-13）

- 标量场渲染时，NaN / 越界值一律显示中灰 `var(--nan-point)`，**不得显示异常色**。
- 色卡（ColorBar）贴视口右缘，与 3D 点共用同一 LUT 数组（单一数据源）：显示数值范围 + 单位；越界区间在色卡上以 `var(--meta)` 标注。
- 验收：注入含 NaN 的 PLY → 切标量场着色 → 目视 NaN 点为中灰、无彩色斑点。

### 3.5 后端就绪灯（AC-08 / AC-09，全局组件，本页状态栏呈现）

- 状态栏常驻段顺序：运行状态灯 → 任务进度 → 后端 + 设备 → GPU 显存 → FPS。
- 后端段文案取 `InferenceManager::backend_status()` 返回的 `BackendStatus{id, ready, reason, device, ...}`，**UI 不硬编码探测 CUDA / 文件存在**：
  - ready=true → 状态点 `var(--success)`，显示显示名（`ort`/`torch`/`trt`/`open3d` ↔ UI 名映射见 §6.6）。
  - ready=false → 状态点 `var(--warn)` 灰化不可选，tooltip 显示 `reason`（精简表述，不暴露技术堆栈）。
- 后端 4 选 1 全局生效；切换/启动/训练完成后刷新（`var(--motion-fast)`）。
- 若所选后端不可用，Console 以 `var(--warn)` 记录回退链（如 ORT TRT EP fallback 用 `ORT_LOG_SEVERITY_LEVEL=0` 记录，AC-08）。

### 3.6 Console 与报告

- Console 分级着色：INFO `var(--fg-2)` / WARN `var(--warn)` / ERROR `var(--danger)`；时间戳 `var(--meta)` mono。
- 导出报告为 P1；本页仅保留入口（disable 态 `var(--meta)` + tooltip「P1 待启用」），**不要写死上线文案**。

---

## 4. Token 引用方式（开发实现要点）

```qss
/* 值全部来自 design-tokens.css 变量，ThemeManager 注入 */
QWidget#centralWidget   { background: var(--bg); color: var(--fg); }
SARibbonBar             { background: var(--surface); }
SARibbonTabBar::tab:selected { border-bottom: var(--ribbon-tab-active-underline); color: var(--accent); }
QTreeWidget             { background: var(--surface); border: 1px solid var(--border); color: var(--fg-2); }
QTreeWidget::item:selected { background: var(--selection-bg); }
QPushButton#primary     { background: var(--accent); color: var(--accent-on); border-radius: var(--radius-md); }
QPushButton#primary:hover   { background: var(--accent-hover); }
QPushButton#primary:pressed { background: var(--accent-active); }
QLineEdit:focus         { border: 1px solid var(--accent); }   /* focus-visible */
QScrollBar              { background: var(--surface); }         /* 必须自定义 */
QToolTip, QMenu         { background: var(--surface-warm); color: var(--fg); border: 1px solid var(--border); }
```

- C++ 侧：`QIcon(":/icons/lucide/folder-open.svg")` / `QIcon(":/icons/lucide-extended/axis-3d.svg")`（QRC 前缀见 Token `icon.qrcOfficial` / `icon.qrcExtended`）。
- 图标尺寸只取 `--icon-inline/--icon-button/--icon-standalone/--icon-ribbon-lg`（16/20/24/32）。
- 动效只取 `var(--motion-fast)` / `var(--motion-base)`；系统 reduced-motion 时 ThemeManager 置 0ms。
- **禁止**：裸 hex 色值、emoji 图标、紫粉渐变、彩色左边框、装饰性毛玻璃、空洞占位文案。
