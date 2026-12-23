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
    auto* wrapper = new QWidget(parent);
    auto* layout = new QVBoxLayout(wrapper);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* caption = new QLabel(label, wrapper);
    caption->setObjectName(QStringLiteral("formLabel"));
    layout->addWidget(caption);
    layout->addWidget(control);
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
        {QStringLiteral("file."), QStringLiteral("文件")},
        {QStringLiteral("record."), QStringLiteral("记录")},
        {QStringLiteral("view."), QStringLiteral("视图")},
        {QStringLiteral("layout."), QStringLiteral("视图")},
        {QStringLiteral("theme."), QStringLiteral("视图")},
        {QStringLiteral("denoise."), QStringLiteral("点云去噪")},
        {QStringLiteral("register."), QStringLiteral("点云配准")},
        {QStringLiteral("defect."), QStringLiteral("缺陷检测")},
        {QStringLiteral("measure."), QStringLiteral("点云测量")},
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

    // 自然语言指令：输入一句话映射到动作键（P2 智能交互，离线规则解析见 common/CommandIntent）。
    auto* assistantPanel = file->addPanel(QStringLiteral("智能助手"));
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
        auto* outPanel = category->addPanel(QStringLiteral("测量输出"));
        outPanel->addMediumAction(addAction(QStringLiteral("measure.report"),
            QStringLiteral("导出测量报告"), QStringLiteral("upload"), btn,
            QStringLiteral("将最近一次测量结果与指标导出为 JSON 报告")));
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

    auto* eval = category->addPanel(QStringLiteral("评估"));
    eval->addSmallAction(addAction(QStringLiteral("eval.") + kind,
        QStringLiteral("评估指标"), QStringLiteral("chart-no-axes-combined"), btn));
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
