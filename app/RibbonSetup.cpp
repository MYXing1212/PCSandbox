#include "RibbonSetup.h"

#include "../algo_sdk/ProviderRegistry.h"
#include "Icons.h"
#include "ThemeTokens.h"

#include <QAbstractButton>
#include <QAction>
#include <QButtonGroup>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <SARibbonBar.h>
#include <SARibbonCategory.h>
#include <SARibbonPanel.h>
#include <SARibbonPanelItem.h>

namespace pcdv::app {

RibbonSetup::RibbonSetup(SARibbonBar* bar, QObject* parent)
    : QObject(parent), m_bar(bar) {
    // 图标几何必须在建页签之前设定，否则 SARibbon 已按默认动态尺寸建好按钮。
    // 它默认按面板剩余高度压缩图标矩形，再让 QIcon 拉伸填充，正方形图标会被
    // 压成宽扁形（实测 45x26 而非 45x45）——这就是"图标显示不全"的根因。
    const int largeIcon = Icons::size(QStringLiteral("icon-ribbon-lg"));
    const int smallIcon = Icons::size(QStringLiteral("icon-button"));
    m_bar->setPanelToolButtonIconSize(QSize(smallIcon, smallIcon),
                                      QSize(largeIcon, largeIcon));
    // 大按钮文字不换行：两行文字会被 SARibbon 判定为"空间不足"而再次压缩图标。
    m_bar->setEnableWordWrap(false);
    m_bar->setCategoryHeight(static_cast<int>(
        ThemeTokens::instance().number(QStringLiteral("ribbon-panel-height"))));
    m_bar->setPanelSpacing(4);

    buildFileTab();
    buildAlgorithmTab(QStringLiteral("denoise"));
    buildAlgorithmTab(QStringLiteral("register"));
    buildAlgorithmTab(QStringLiteral("defect"));
    buildAlgorithmTab(QStringLiteral("measure"));
    buildSegTab();
    // 视图/布局/主题 action 不再平铺在 Ribbon，注册后由视口悬浮层与快捷键触发。
    registerViewportActions();
    connect(bar, &SARibbonBar::currentRibbonTabChanged, this, &RibbonSetup::tabChanged);
    // Ribbon 按钮在面板 addAction 之后才挂到 QToolButton 上，构建完成后统一同步禁用态/主按钮样式。
    for (QAction* a : m_actions) {
        syncActionWidgets(a);
        connect(a, &QAction::enabledChanged, this,
                [this, a](bool) { syncActionWidgets(a); });
    }
}

void RibbonSetup::syncActionWidgets(QAction* action) {
    if (!action) return;
    const bool enabled = action->isEnabled();
    const bool primary = action->objectName() == QStringLiteral("primary");
    const QList<QToolButton*> buttons = m_bar->findChildren<QToolButton*>();
    for (QToolButton* btn : buttons) {
        if (btn->defaultAction() != action) continue;
        if (primary) btn->setObjectName(QStringLiteral("primary"));
        btn->setCursor(enabled ? Qt::ArrowCursor : Qt::ForbiddenCursor);
    }
}

QWidget* RibbonSetup::wrapWithLabel(QWidget* control, const QString& label, QWidget* parent) {
    // 侧栏里用横行（标签在左 / 控件在右）：竖排两行会让"显示"分组高出一倍，
    // 在左侧停靠列里必须上下滚动才能看到 LOD 行。
    auto* wrapper = new QWidget(parent);
    auto* layout = new QHBoxLayout(wrapper);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    auto* caption = new QLabel(label, wrapper);
    caption->setObjectName(QStringLiteral("formLabel"));
    caption->setFixedWidth(56);
    caption->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    layout->addWidget(caption);
    layout->addWidget(control, 1);
    return wrapper;
}

QAction* RibbonSetup::addAction(const QString& key, const QString& text, const QString& icon,
                                int iconSize, const QString& tooltip, bool checkable,
                                bool enabled, bool primary) {
    auto* action = new QAction(Icons::get(icon, iconSize), text, this);
    action->setObjectName(primary ? QStringLiteral("primary") : QString());
    // 稳定契约：自检/控制器按 key 找回动作，不靠中文标题匹配（标题会变，key 不会）。
    action->setProperty("ribbonKey", key);
    action->setToolTip(tooltip.isEmpty() ? text : tooltip);
    action->setCheckable(checkable);
    action->setEnabled(enabled);
    m_actions.insert(key, action);
    return action;
}

QAction* RibbonSetup::action(const QString& key) const {
    return m_actions.value(key, nullptr);
}

QList<RibbonSetup::PaletteEntry> RibbonSetup::paletteEntries() const {
    static const QList<QPair<QString, QString>> kPrefixes{
        {QStringLiteral("ai."), QStringLiteral("智能助手")},
        {QStringLiteral("help."), QStringLiteral("帮助")},
        {QStringLiteral("file."), QStringLiteral("文件")},
        {QStringLiteral("record."), QStringLiteral("记录")},
        {QStringLiteral("view."), QStringLiteral("视图")},
        {QStringLiteral("layout."), QStringLiteral("视图")},
        {QStringLiteral("theme."), QStringLiteral("视图")},
        {QStringLiteral("denoise."), QStringLiteral("点云去噪")},
        {QStringLiteral("register."), QStringLiteral("点云配准")},
        {QStringLiteral("defect."), QStringLiteral("缺陷检测")},
        {QStringLiteral("measure."), QStringLiteral("点云测量")},
        {QStringLiteral("seg."), QStringLiteral("智能分割")},
        {QStringLiteral("params."), QStringLiteral("算法")},
        {QStringLiteral("eval."), QStringLiteral("算法")},
        {QStringLiteral("compare."), QStringLiteral("算法")},
        {QStringLiteral("gt."), QStringLiteral("算法")},
        {QStringLiteral("exec."), QStringLiteral("算法")},
        {QStringLiteral("abort."), QStringLiteral("算法")},
        {QStringLiteral("data."), QStringLiteral("算法")},
        {QStringLiteral("overlay."), QStringLiteral("算法")},
        {QStringLiteral("transform."), QStringLiteral("算法")},
        {QStringLiteral("eval."), QStringLiteral("算法")},
    };
    QList<PaletteEntry> out;
    for (auto it = m_actions.constBegin(); it != m_actions.constEnd(); ++it) {
        QAction* a = it.value();
        if (!a) continue;
        QString title = a->text();
        title.remove(QLatin1Char('&'));
        if (title.trimmed().isEmpty()) continue;
        PaletteEntry e;
        e.key = it.key();
        e.title = title;
        e.icon = a->icon();
        e.category = QStringLiteral("其他");
        for (const auto& p : kPrefixes) {
            if (e.key.startsWith(p.first)) {
                e.category = p.second;
                break;
            }
        }
        out.append(e);
    }
    return out;
}

QString RibbonSetup::keyForAction(const QAction* action) const {
    for (auto it = m_actions.constBegin(); it != m_actions.constEnd(); ++it) {
        if (it.value() == action) return it.key();
    }
    return QString();
}

SARibbonCategory* RibbonSetup::addCategory(const QString& title) {
    return m_bar->addCategoryPage(title);
}

void RibbonSetup::buildFileTab() {
    SARibbonCategory* file = addCategory(QStringLiteral("文件"));
    // 图标统一为 24px（icon-ribbon-lg），避免大小不一导致视觉焦点散乱。
    const int big = Icons::size(QStringLiteral("icon-ribbon-lg"));

    auto* importPanel = file->addPanel(QStringLiteral("导入"));
    importPanel->addLargeAction(addAction(QStringLiteral("file.importCloud"),
        QStringLiteral("导入点云"), QStringLiteral("folder-open"), big,
        QStringLiteral("PLY / PCD / LAS / LAZ / OBJ / TXT / ASC / XYZ")));
    importPanel->addLargeAction(addAction(QStringLiteral("file.importDepth"),
        QStringLiteral("深度图"), QStringLiteral("file-text"), big,
        QStringLiteral("16bit PNG / TIFF")));
    importPanel->addLargeAction(addAction(QStringLiteral("file.recent"),
        QStringLiteral("最近文件"), QStringLiteral("history"), big));

    // 导出只留在“文件”页签，不再塞进任何算法页签。
    auto* exportPanel = file->addPanel(QStringLiteral("导出"));
    exportPanel->addLargeAction(addAction(QStringLiteral("file.exportCloud"),
        QStringLiteral("导出点云"), QStringLiteral("upload"), big));
    exportPanel->addLargeAction(addAction(QStringLiteral("file.exportResult"),
        QStringLiteral("导出指标"), QStringLiteral("file-text"), big));
    // 已移除 P1「导出报告」占位按钮：MVP 不放点不动的死控件。

    // 深度图显示（P0-F-04）：选中深度图实体时覆盖主视口，伪彩/灰度可切换。
    auto* depthPanel = file->addPanel(QStringLiteral("深度图显示"));
    QAction* pseudoAct = addAction(QStringLiteral("depth.pseudoColor"),
        QStringLiteral("伪彩显示"), QStringLiteral("contrast"), big,
        QStringLiteral("在 Viridis 伪彩与灰度之间切换深度图显示方式"), true);
    pseudoAct->setChecked(true);
    depthPanel->addLargeAction(pseudoAct);

    // 自然语言指令 + AI 助手面板（v1.5）：指令框走本地 CommandIntent；「AI 助手」打开工具调用面板。
    auto* assistantPanel = file->addPanel(QStringLiteral("智能助手"));
    assistantPanel->addLargeAction(addAction(QStringLiteral("ai.assistant"),
        QStringLiteral("AI 助手"), QStringLiteral("wand-sparkles"), big,
        QStringLiteral("打开/收起 AI 助手面板（Ctrl+J）：模型配置、多会话、工具调用、写操作审批；无密钥时走离线指令"),
        true));
    m_commandEdit = new QLineEdit;
    m_commandEdit->setObjectName(QStringLiteral("nlCommandEdit"));
    m_commandEdit->setMinimumWidth(Icons::size(QStringLiteral("icon-ribbon-lg")) * 9);
    m_commandEdit->setPlaceholderText(QStringLiteral("输入指令，如：俯视 / 去噪推理 / 测量推理 / 缺陷高亮 / 导出指标"));
    m_commandEdit->setToolTip(QStringLiteral("自然语言/短指令交互：回车执行，如 俯视、等轴测、单视口、回流训练样本、中止"));
    assistantPanel->addWidget(m_commandEdit, SARibbonPanelItem::Large);

    // 记录（v1.3 迭代 2）：运行历史 Dock 与运行对比入口；不新增 Ribbon 页签，只用既有图标。
    auto* recordPanel = file->addPanel(QStringLiteral("记录"));
    recordPanel->addLargeAction(addAction(QStringLiteral("record.history"),
        QStringLiteral("运行历史"), QStringLiteral("history"), big,
        QStringLiteral("打开运行历史（Ctrl+H）：一行一条 run，可筛选、排序、选两条对比")));
    recordPanel->addLargeAction(addAction(QStringLiteral("record.compare"),
        QStringLiteral("运行对比"), QStringLiteral("chart-no-axes-combined"), big,
        QStringLiteral("在运行历史中选中两条记录后查看差异（结果一致（严格/抽样）/不同）")));
    // 视图与显示侧栏开关：停靠在数据树下方（不叠在 3D 视口上），可隐藏换全宽视口。
    QAction* viewDock = addAction(QStringLiteral("view.dock"),
        QStringLiteral("视图面板"), QStringLiteral("columns-2"),
        Icons::size(QStringLiteral("icon-button")),
        QStringLiteral("显示/隐藏左侧「视图与显示」面板（视图预设、着色、色带、点大小、法线、LOD）"),
        true, true);
    viewDock->setChecked(true);
    recordPanel->addMediumAction(viewDock);
}

/** 视图/布局/主题 action 集中注册，供视口悬浮层、快捷键、FilePageController 触发。 */
void RibbonSetup::registerViewportActions() {
    const int btn = Icons::size(QStringLiteral("icon-ribbon-lg"));
    const QStringList viewKeys{QStringLiteral("view.top"), QStringLiteral("view.bottom"),
                               QStringLiteral("view.front"), QStringLiteral("view.back"),
                               QStringLiteral("view.left"), QStringLiteral("view.right")};
    const QStringList viewNames{QStringLiteral("俯视"), QStringLiteral("仰视"),
                                QStringLiteral("前视"), QStringLiteral("后视"),
                                QStringLiteral("左视"), QStringLiteral("右视")};
    for (int i = 0; i < viewKeys.size(); ++i)
        addAction(viewKeys[i], viewNames[i], QStringLiteral("scan"), btn);
    addAction(QStringLiteral("view.iso"), QStringLiteral("等轴测"), QStringLiteral("box"), btn);
    addAction(QStringLiteral("view.fit"), QStringLiteral("贴合 F"), QStringLiteral("maximize-2"), btn);
    QAction* gridAct = addAction(QStringLiteral("view.grid"), QStringLiteral("网格 G"),
                                 QStringLiteral("grid-3x3"), btn, QString(), true, true);
    QAction* axesAct = addAction(QStringLiteral("view.axes"), QStringLiteral("坐标轴"),
                                 QStringLiteral("axis-3d"), btn, QString(), true, true);
    // 渲染器默认就画网格/坐标轴，动作不勾上会出现"开关显示关、画面却有网格"的状态错位。
    if (gridAct) gridAct->setChecked(true);
    if (axesAct) axesAct->setChecked(true);
    const QStringList layoutKeys{QStringLiteral("layout.single"), QStringLiteral("layout.split"),
                                 QStringLiteral("layout.quad"), QStringLiteral("layout.link")};
    const QStringList layoutNames{QStringLiteral("单视口"), QStringLiteral("双视口"),
                                  QStringLiteral("四视口"), QStringLiteral("相机链接")};
    // 四个布局动作都必须可用：之前最后一个参数误写成 i==3（真实的 enabled 参数），
    // 单视口/双视口/四视口三个 QAction 被建成 disabled，视口悬浮层的"单/双/四"
    // 按钮也跟着 setEnabled(false)，布局切换完全点不动。
    for (int i = 0; i < layoutKeys.size(); ++i)
        addAction(layoutKeys[i], layoutNames[i], QStringLiteral("square"), btn, QString(), true,
                  true);
    addAction(QStringLiteral("theme.default"), QStringLiteral("视口默认背景"),
              QStringLiteral("contrast"), btn, QString(), true);
    addAction(QStringLiteral("theme.neutral"), QStringLiteral("视口中性背景"),
              QStringLiteral("contrast"), btn, QString(), true);
    // 帮助浮层（F1 / Ctrl+/）：只注册动作供快捷键、命令面板与主窗口触发，不占 Ribbon 面板。
    addAction(QStringLiteral("help.shortcuts"), QStringLiteral("快捷键与操作帮助"),
              QStringLiteral("file-text"), btn,
              QStringLiteral("查看快捷键与操作指南（F1 / Ctrl+/）"));
}

/** 在视口悬浮面板容器内创建渲染控件（原 buildRenderPanels 的控件部分）。 */
void RibbonSetup::createRenderControls(QWidget* panel) {
    if (!panel || m_shadingCombo) return;  // 幂等：已创建
    auto* root = panel->layout();
    if (!root) {
        root = new QVBoxLayout(panel);
        root->setContentsMargins(0, 0, 0, 0);
        root->setSpacing(4);
    }

    m_shadingCombo = new QComboBox;
    m_shadingCombo->setObjectName(QStringLiteral("shadingCombo"));
    m_shadingCombo->setToolTip(QStringLiteral("着色方式（可下拉选择）"));
    m_shadingCombo->addItems({QStringLiteral("顶点 RGB"), QStringLiteral("法线"),
                              QStringLiteral("标量场 LUT"), QStringLiteral("强度"),
                              QStringLiteral("分类着色")});
    m_colorMapCombo = new QComboBox;
    m_colorMapCombo->setObjectName(QStringLiteral("colorMapCombo"));
    m_colorMapCombo->setToolTip(QStringLiteral("标量场色带（可下拉选择）"));
    m_colorMapCombo->addItems({QStringLiteral("viridis"), QStringLiteral("turbo"),
                               QStringLiteral("coolwarm"), QStringLiteral("灰度"),
                               QStringLiteral("定性 8 色")});
    m_pointSizeSlider = new QSlider(Qt::Horizontal);
    m_pointSizeSlider->setObjectName(QStringLiteral("pointSizeSlider"));
    m_pointSizeSlider->setToolTip(QStringLiteral("点大小 1–8 px"));
    m_pointSizeSlider->setRange(1, 8);
    m_pointSizeSlider->setValue(2);

    root->addWidget(wrapWithLabel(m_shadingCombo, QStringLiteral("着色"), panel));
    root->addWidget(wrapWithLabel(m_colorMapCombo, QStringLiteral("色带"), panel));
    root->addWidget(wrapWithLabel(m_pointSizeSlider, QStringLiteral("点大小"), panel));

    // RGB 增益：顶点 RGB 着色下调节亮度（0.25–4.00×），暗光扫描提亮、过曝压暗。
    auto* gainRow = new QWidget(panel);
    auto* gainLayout = new QHBoxLayout(gainRow);
    gainLayout->setContentsMargins(0, 0, 0, 0);
    gainLayout->setSpacing(4);
    m_rgbGainSlider = new QSlider(Qt::Horizontal, gainRow);
    m_rgbGainSlider->setObjectName(QStringLiteral("rgbGainSlider"));
    m_rgbGainSlider->setRange(25, 400);
    m_rgbGainSlider->setSingleStep(5);
    m_rgbGainSlider->setPageStep(25);
    m_rgbGainSlider->setValue(100);
    m_rgbGainSlider->setToolTip(QStringLiteral("顶点 RGB 亮度增益 0.25–4.00×（仅顶点 RGB 着色生效）"));
    auto* gainValue = new QLabel(QStringLiteral("1.00×"), gainRow);
    gainValue->setObjectName(QStringLiteral("rgbGainValue"));
    gainValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    gainValue->setFixedWidth(Icons::size(QStringLiteral("icon-button")) * 3);
    gainLayout->addWidget(m_rgbGainSlider, 1);
    gainLayout->addWidget(gainValue);
    connect(m_rgbGainSlider, &QSlider::valueChanged, this, [this, gainValue](int v) {
        gainValue->setText(QStringLiteral("%1×").arg(static_cast<double>(v) / 100.0, 0, 'f', 2));
        if (m_rgbGainSlider)
            m_rgbGainSlider->setToolTip(
                QStringLiteral("顶点 RGB 亮度增益 %1×（0.25–4.00×，仅顶点 RGB 着色生效）")
                    .arg(static_cast<double>(v) / 100.0, 0, 'f', 2));
    });
    root->addWidget(wrapWithLabel(gainRow, QStringLiteral("RGB 增益"), panel));

    // 法线线段：互斥分段按钮（开/关），选中态 accent 实底。
    m_normalsGroup = new QButtonGroup(panel);
    m_normalsGroup->setExclusive(true);
    auto* normalsRow = new QWidget(panel);
    auto* normalsLayout = new QHBoxLayout(normalsRow);
    normalsLayout->setContentsMargins(0, 0, 0, 0);
    normalsLayout->setSpacing(2);
    for (int i = 0; i < 2; ++i) {
        auto* segment = new QPushButton(i == 0 ? QStringLiteral("关") : QStringLiteral("开"),
                                        normalsRow);
        segment->setObjectName(QStringLiteral("segmented"));
        segment->setCheckable(true);
        segment->setChecked(i == 0);
        m_normalsGroup->addButton(segment, i);
        normalsLayout->addWidget(segment);
        connect(segment, &QPushButton::clicked, this,
                [this, i]() { emit normalsChanged(i == 1); });
    }
    root->addWidget(wrapWithLabel(normalsRow, QStringLiteral("法线线段"), panel));

    // LOD 点预算：加粗滑轨 + 数字框，支持精准输入（单位 M）。
    auto* lodRow = new QWidget(panel);
    auto* lodLayout = new QHBoxLayout(lodRow);
    lodLayout->setContentsMargins(0, 0, 0, 0);
    lodLayout->setSpacing(4);
    m_lodSlider = new QSlider(Qt::Horizontal, lodRow);
    m_lodSlider->setObjectName(QStringLiteral("lodBudgetSlider"));
    // 上限 8M = PointBufferPool::kCapacity：池子按这个尺寸分配 VBO，
    // 再大也只会被截断，滑块给 1–64 等于后 7/8 的行程是死区。
    m_lodSlider->setRange(1, 8);
    m_lodSlider->setValue(8);
    m_lodSlider->setToolTip(QStringLiteral("LOD 全局点预算（百万点），1–8M（缓冲区上限）"));
    m_lodSpin = new QSpinBox(lodRow);
    m_lodSpin->setObjectName(QStringLiteral("lodBudgetSpin"));
    m_lodSpin->setRange(1, 8);
    m_lodSpin->setValue(8);
    m_lodSpin->setSuffix(QStringLiteral("M"));
    m_lodSpin->setFixedWidth(Icons::size(QStringLiteral("icon-button")) * 3);
    m_lodSpin->setToolTip(QStringLiteral("精确输入 LOD 点预算（百万点，上限 8M）"));
    lodLayout->addWidget(m_lodSlider, 1);
    lodLayout->addWidget(m_lodSpin);
    connect(m_lodSlider, QOverload<int>::of(&QSlider::valueChanged),
            m_lodSpin, &QSpinBox::setValue);
    connect(m_lodSpin, QOverload<int>::of(&QSpinBox::valueChanged),
            m_lodSlider, &QSlider::setValue);
    connect(m_lodSlider, QOverload<int>::of(&QSlider::valueChanged),
            this, [this](int millions) { emit lodBudgetChanged(millions); });
    root->addWidget(wrapWithLabel(lodRow, QStringLiteral("LOD 点预算"), panel));
}

void RibbonSetup::buildAlgorithmTab(const QString& kind) {
    const QString title = kind == QStringLiteral("denoise") ? QStringLiteral("点云去噪")
                          : kind == QStringLiteral("register") ? QStringLiteral("点云配准")
                          : kind == QStringLiteral("defect")   ? QStringLiteral("缺陷检测")
                                                               : QStringLiteral("点云测量");
    SARibbonCategory* category = addCategory(title);
    const int big = Icons::size(QStringLiteral("icon-ribbon-lg"));
    const int btn = Icons::size(QStringLiteral("icon-button"));

    auto* algoPanel = category->addPanel(QStringLiteral("算法选择"));
    auto* combo = new QComboBox;
    combo->setObjectName(QStringLiteral("algorithmCombo_") + kind);
    algoPanel->addWidget(combo, SARibbonPanelItem::Large);
    algoPanel->addSmallAction(addAction(QStringLiteral("algo.info.") + kind,
        QStringLiteral("算法说明"), QStringLiteral("wand-sparkles"), big));
    m_algoCombos.insert(kind, combo);

    if (kind == QStringLiteral("denoise")) {
        auto* data = category->addPanel(QStringLiteral("数据准备"));
        data->addMediumAction(addAction(QStringLiteral("data.train.denoise"),
            QStringLiteral("训练集"), QStringLiteral("folder-open"), btn));
        data->addMediumAction(addAction(QStringLiteral("data.noise.denoise"),
            QStringLiteral("合成噪声"), QStringLiteral("sliders-horizontal"), btn));
    } else if (kind == QStringLiteral("register")) {
        auto* slotPanel = category->addPanel(QStringLiteral("源/目标"));
        slotPanel->addMediumAction(addAction(QStringLiteral("register.source"),
            QStringLiteral("指定源"), QStringLiteral("import"), btn));
        slotPanel->addMediumAction(addAction(QStringLiteral("register.target"),
            QStringLiteral("指定目标"), QStringLiteral("crosshair"), btn));
    } else if (kind == QStringLiteral("defect")) {
        auto* highlight = category->addPanel(QStringLiteral("缺陷高亮"));
        highlight->addMediumAction(addAction(QStringLiteral("defect.highlight"),
            QStringLiteral("缺陷高亮显示"), QStringLiteral("scan-search"), btn,
            QString(), true, true));
        highlight->addMediumAction(addAction(QStringLiteral("defect.classes"),
            QStringLiteral("类别列表"), QStringLiteral("tags"), btn));
        highlight->addMediumAction(addAction(QStringLiteral("defect.count"),
            QStringLiteral("缺陷计数"), QStringLiteral("hash"), btn));
        highlight->addMediumAction(addAction(QStringLiteral("defect.reflow"),
            QStringLiteral("回流训练样本"), QStringLiteral("layers-3"), btn,
            QStringLiteral("将选中结果存入 out/active_learning 作为主动学习训练样本")));
    } else if (kind == QStringLiteral("measure")) {
        // 迭代 5：特征自动识别抽取 / 逆向建模 / 特征列表 / STEP 导出。
        // 面板按钮契约：≤7 按钮、仅 1 个 accent 主按钮（执行区 exec.measure），均用既有 Lucide 图标。
        auto* featPanel = category->addPanel(QStringLiteral("特征识别"));
        featPanel->addMediumAction(addAction(QStringLiteral("measure.features"),
            QStringLiteral("特征抽取"), QStringLiteral("scan-search"), btn,
            QStringLiteral("自动识别平面/圆柱/圆孔/球面并抽取特征列表（measure.feature-extract：经典 RANSAC 拟合 + DL 局部形状先验）")));
        featPanel->addMediumAction(addAction(QStringLiteral("measure.reverse"),
            QStringLiteral("逆向建模"), QStringLiteral("box"), btn,
            QStringLiteral("由识别特征重建 OCCT BRep 面片并导出 STEP（measure.reverse-model，AP214IS/MM）")));
        QAction* listAct = addAction(QStringLiteral("measure.featureList"),
            QStringLiteral("特征列表"), QStringLiteral("list-tree"), btn,
            QStringLiteral("显示/隐藏底部「特征列表」面板（点选行高亮视口对应特征）"), true, true);
        listAct->setChecked(false);  // 主窗口建 Dock 后按默认可见性同步
        featPanel->addMediumAction(listAct);
        featPanel->addMediumAction(addAction(QStringLiteral("measure.stepExport"),
            QStringLiteral("导出 STEP"), QStringLiteral("upload"), btn,
            QStringLiteral("将最近一次逆向建模写出的 STEP 复制到 out/exports/ 并校验 AP214 头")));
    }

    auto* params = category->addPanel(QStringLiteral("参数配置"));
    params->addMediumAction(addAction(QStringLiteral("params.") + kind,
        QStringLiteral("算法参数"), QStringLiteral("sliders-horizontal"), btn));

    auto* backendPanel = category->addPanel(QStringLiteral("推理后端"));
    auto* selector = new BackendSelector;
    backendPanel->addSmallWidget(selector);
    m_backendSelectors.append(selector);
    connect(selector, &BackendSelector::backendChanged, this, &RibbonSetup::backendChanged);

    auto* exec = category->addPanel(QStringLiteral("执行"));
    const QString execKey = QStringLiteral("exec.") + kind;
    const QString execText = kind == QStringLiteral("denoise") ? QStringLiteral("去噪推理")
                             : kind == QStringLiteral("register") ? QStringLiteral("配准推理")
                             : kind == QStringLiteral("defect")   ? QStringLiteral("缺陷推理")
                                                                  : QStringLiteral("测量推理");
    exec->addLargeAction(addAction(execKey, execText, QStringLiteral("play"), big,
                                   QString(), false, true, true));
    // 已移除 P1「训练此算法」占位按钮：MVP 不放点不动的死控件。
    exec->addMediumAction(addAction(QStringLiteral("abort.") + kind,
        QStringLiteral("中止"), QStringLiteral("octagon-x"), btn));

    auto* eval = category->addPanel(QStringLiteral("评估与输出"));
    eval->addSmallAction(addAction(QStringLiteral("eval.") + kind,
        QStringLiteral("评估指标"), QStringLiteral("chart-no-axes-combined"), btn));
    if (kind == QStringLiteral("measure")) {
        // 测量输出并进「评估与输出」：保持每页签 ≤6 Panel（迭代 5 新增「特征识别」后不超限）。
        eval->addSmallAction(addAction(QStringLiteral("measure.report"),
            QStringLiteral("导出测量报告"), QStringLiteral("file-text"), btn,
            QStringLiteral("将最近一次测量结果与指标导出为 JSON 报告（含特征与逆向建模摘要）")));
    }
    if (kind == QStringLiteral("denoise") || kind == QStringLiteral("register")) {
        eval->addSmallAction(addAction(QStringLiteral("compare.") + kind,
            QStringLiteral("生成对比视图"), QStringLiteral("columns-2"), btn));
    }
    if (kind == QStringLiteral("denoise") || kind == QStringLiteral("defect")) {
        // UX-02 通用 GT 通道：把数据树中选中的带标签点云绑定为 secondary GT 实体。
        eval->addSmallAction(addAction(QStringLiteral("gt.") + kind,
            QStringLiteral("绑定 GT 标签"), QStringLiteral("crosshair"), btn,
            QStringLiteral("将数据树中选中的带标签点云绑定为 GT（去噪：离群/清洗标签；缺陷：逐点缺陷类别）")));
    }
    if (kind == QStringLiteral("register")) {
        eval->addSmallAction(addAction(QStringLiteral("overlay.register"),
            QStringLiteral("叠加显示结果"), QStringLiteral("blend"), btn, QString(), true, true));
        eval->addSmallAction(addAction(QStringLiteral("transform.export"),
            QStringLiteral("导出 4×4 变换"), QStringLiteral("upload"), btn));
    }
}


void RibbonSetup::buildSegTab() {
    // 第 6 页签：智能分割（Label Anything 风格交互式实例分割工作台）。
    // 5 个 Panel（≤6），每组 ≤5 项，仅 1 个 accent 主按钮（seg.run）。
    SARibbonCategory* category = addCategory(QStringLiteral("智能分割"));
    const int big = Icons::size(QStringLiteral("icon-ribbon-lg"));
    const int btn = Icons::size(QStringLiteral("icon-button"));

    auto* input = category->addPanel(QStringLiteral("图像输入"));
    input->addLargeAction(addAction(QStringLiteral("seg.importImage"), QStringLiteral("导入图像"),
        QStringLiteral("folder-open"), big,
        QStringLiteral("导入 RGB / 灰度图（PNG/JPG/BMP/TIFF）；同目录下同名 *_depth 深度图会自动配对为深度+RGB")));
    input->addLargeAction(addAction(QStringLiteral("seg.importDepth"), QStringLiteral("深度+RGB"),
        QStringLiteral("import"), big,
        QStringLiteral("同时选择 RGB/灰度 图像与深度图（8/16bit PNG 或 32F TIFF，尺寸一致）组成深度+RGB 多通道输入")));
    input->addLargeAction(addAction(QStringLiteral("seg.sample"), QStringLiteral("示例图像"),
        QStringLiteral("file-text"), big,
        QStringLiteral("依次载入 samples/seg 样例：RGB（panel_rgb.png）→ 灰度（panel_gray.png）→ 深度+RGB（parts_rgb.png）")));

    auto* tools = category->addPanel(QStringLiteral("提示工具"));
    tools->addMediumAction(addAction(QStringLiteral("seg.tool.point"), QStringLiteral("点提示"),
        QStringLiteral("crosshair"), btn,
        QStringLiteral("左键点击目标添加前景点（可多点）；Shift+左键添加背景点（排除）"), true, true));
    tools->addMediumAction(addAction(QStringLiteral("seg.tool.rect"), QStringLiteral("矩形"),
        QStringLiteral("box"), btn, QStringLiteral("按住左键拖出矩形框选目标，松开即分割"), true, true));
    tools->addMediumAction(addAction(QStringLiteral("seg.tool.circle"), QStringLiteral("圆形"),
        QStringLiteral("circle-dot"), btn, QStringLiteral("在目标中心按住左键向外拖出半径，松开即分割"), true, true));
    tools->addMediumAction(addAction(QStringLiteral("seg.tool.lasso"), QStringLiteral("套索"),
        QStringLiteral("lasso"), btn, QStringLiteral("按住左键沿目标外缘滑动，松开自动闭合即分割"), true, true));
    tools->addMediumAction(addAction(QStringLiteral("seg.clearPrompt"), QStringLiteral("清除提示"),
        QStringLiteral("octagon-x"), btn, QStringLiteral("清除全部点/区域提示与分割结果，重新开始标注")));

    auto* modelPanel = category->addPanel(QStringLiteral("模型与执行"));
    m_segModelCombo = new QComboBox;
    m_segModelCombo->setObjectName(QStringLiteral("segModelCombo"));
    m_segModelCombo->setMinimumContentsLength(18);
    m_segModelCombo->setMinimumWidth(190);
    m_segModelCombo->setToolTip(QStringLiteral("主分割模型：深度学习（PromptUNet / PromptASPP / SaliencyNet）或传统方法（图割 / 区域生长 / 分水岭）"));
    modelPanel->addWidget(m_segModelCombo, SARibbonPanelItem::Large);
    modelPanel->addLargeAction(addAction(QStringLiteral("seg.run"), QStringLiteral("执行分割"),
        QStringLiteral("play"), big,
        QStringLiteral("用当前提示与模型执行分割（提示完成/切换模型或参数后也会自动执行）"), false, true, true));

    auto* assistPanel = category->addPanel(QStringLiteral("传统辅助"));
    m_segAssistCombo = new QComboBox;
    m_segAssistCombo->setObjectName(QStringLiteral("segAssistCombo"));
    m_segAssistCombo->setMinimumContentsLength(16);
    m_segAssistCombo->setMinimumWidth(170);
    assistPanel->addWidget(m_segAssistCombo, SARibbonPanelItem::Large);
    QAction* simAct = addAction(QStringLiteral("seg.findSimilar"), QStringLiteral("相似物体"),
        QStringLiteral("layers-3"), btn,
        QStringLiteral("同时查找与主目标颜色/深度/形状相似的其它物体（可被负点排除）"), true, true);
    simAct->setChecked(true);
    assistPanel->addMediumAction(simAct);

    auto* out = category->addPanel(QStringLiteral("结果导出"));
    out->addMediumAction(addAction(QStringLiteral("seg.export"), QStringLiteral("导出结果包"),
        QStringLiteral("upload"), btn,
        QStringLiteral("导出到 out/exports/seg_<时间戳>/：mask_primary.png、mask_labels.png、overlay.png、result.json")));
    out->addMediumAction(addAction(QStringLiteral("seg.exportMask"), QStringLiteral("导出掩膜"),
        QStringLiteral("list-tree"), btn, QStringLiteral("导出主目标掩膜 PNG（多实例时附带标签图 PNG）到 out/exports/")));
    out->addMediumAction(addAction(QStringLiteral("seg.exportOverlay"), QStringLiteral("导出叠加图"),
        QStringLiteral("palette"), btn, QStringLiteral("导出原图 + 实例色 55% 混合的叠加图 PNG 到 out/exports/")));
    QAction* overlayAct = addAction(QStringLiteral("seg.showOverlay"), QStringLiteral("显示叠加"),
        QStringLiteral("eye"), btn, QStringLiteral("显示/隐藏画布上的分割高亮叠加层"), true, true);
    overlayAct->setChecked(true);
    out->addMediumAction(overlayAct);
    out->addMediumAction(addAction(QStringLiteral("seg.clearResult"), QStringLiteral("清除结果"),
        QStringLiteral("x"), btn, QStringLiteral("清除分割结果与叠加（保留提示，可再次执行分割）")));
}

QComboBox* RibbonSetup::algorithmCombo(const QString& kind) const {
    return m_algoCombos.value(kind, nullptr);
}

void RibbonSetup::refreshAlgorithms() {
    for (auto it = m_algoCombos.constBegin(); it != m_algoCombos.constEnd(); ++it) {
        QComboBox* combo = it.value();
        const QString previous = combo->currentData(Qt::UserRole).toString();
        combo->clear();
        const auto metas = pcdv::ProviderRegistry::instance().algorithmsByKind(it.key());
        for (const auto& meta : metas) {
            combo->addItem(meta.name, meta.id);
            combo->setItemData(combo->count() - 1, meta.description, Qt::ToolTipRole);
        }
        if (combo->count() == 0) {
            combo->addItem(QStringLiteral("无可用算法（Provider 未加载）"));
            combo->setItemData(0, QString(), Qt::UserRole);
        }
        const int idx = combo->findData(previous, Qt::UserRole);
        if (idx >= 0) combo->setCurrentIndex(idx);
    }
}

}  // namespace pcdv::app
