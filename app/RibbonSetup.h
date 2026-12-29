#pragma once

/**
 * RibbonSetup.h — 四页签 Ribbon 构建（UIUX §6 + 四页签页面提示词）。
 * 面板/按钮数收敛：每页签 ≤6 Panel，每组 ≤7 按钮；每页签仅 1 个 accent 主按钮。
 * 算法下拉数据源为 ProviderRegistry（pcdv_list_algorithms()），UI 不预设 algo_id。
 */

#include "BackendSelector.h"

#include <QHash>
#include <QIcon>
#include <QList>
#include <QObject>
#include <QStringList>

class QAbstractButton;
class QAction;
class QButtonGroup;
class QComboBox;
class QLabel;
class QLineEdit;
class QSlider;
class QSpinBox;
class QWidget;
class SARibbonBar;
class SARibbonCategory;
class SARibbonPanel;

namespace pcdv::app {

class RibbonSetup : public QObject {
    Q_OBJECT
public:
    RibbonSetup(SARibbonBar* bar, QObject* parent = nullptr);

    QAction* action(const QString& key) const;
    /** 反查 QAction 对应的逻辑键（供控制器识别触发源）。 */
    QString keyForAction(const QAction* action) const;
    QComboBox* algorithmCombo(const QString& kind) const;
    // 以下三个访问器是 MainWindow 的既有契约，签名与返回类型保持不变。
    QComboBox* shadingCombo() const { return m_shadingCombo; }
    QComboBox* colorMapCombo() const { return m_colorMapCombo; }
    QSlider* pointSizeSlider() const { return m_pointSizeSlider; }
    /** 新增分段/数字控件访问器，供后续 MainWindow 接线。 */
    QButtonGroup* normalsGroup() const { return m_normalsGroup; }
    QButtonGroup* viewportLayoutGroup() const { return m_viewportLayoutGroup; }
    QSlider* lodBudgetSlider() const { return m_lodSlider; }
    QSpinBox* lodBudgetSpin() const { return m_lodSpin; }
    QSlider* rgbGainSlider() const { return m_rgbGainSlider; }
    /** 智能分割页签：主模型 / 传统辅助 下拉（由 SegmentationPageController 填充）。 */
    QComboBox* segModelCombo() const { return m_segModelCombo; }
    QComboBox* segAssistCombo() const { return m_segAssistCombo; }
    QList<BackendSelector*> backendSelectors() const { return m_backendSelectors; }
    /** 文件页签「智能助手」自然语言指令输入框（MainWindow 接线到 CommandIntent）。 */
    QLineEdit* commandEdit() const { return m_commandEdit; }
    /** 命令面板条目：Ribbon 已注册的全部动作（键 / 标题 / 归属 / 图标），输入即过滤。 */
    struct PaletteEntry {
        QString key;
        QString title;
        QString category;
        QIcon icon;
    };
    QList<PaletteEntry> paletteEntries() const;

    /** Provider 加载后刷新算法下拉；保留当前选择。 */
    void refreshAlgorithms();
    /**
     * 在给定容器内创建渲染设置控件（着色/色带/点大小/法线/LOD），
     * 供视口悬浮面板 ViewportControlsWidget 复用；控件指针存回成员，既有访问器不变。
     */
    void createRenderControls(QWidget* container);

signals:
    void tabChanged(int index);
    void backendChanged(const QString& id);
    void normalsChanged(bool enabled);
    void lodBudgetChanged(int millions);

private:
    QAction* addAction(const QString& key, const QString& text, const QString& icon,
                       int iconSize, const QString& tooltip = QString(),
                       bool checkable = false, bool enabled = true, bool primary = false);
    SARibbonCategory* addCategory(const QString& title);
    void buildFileTab();
    void buildAlgorithmTab(const QString& kind);
    /** 智能分割页签（第 6 页签）：图像输入 / 提示工具 / 主模型与执行 / 传统辅助 / 结果导出。 */
    void buildSegTab();
    /** 注册视图/布局/主题相关的 QAction（不再挂到 Ribbon 面板，供视口悬浮层与快捷键触发）。 */
    void registerViewportActions();
    /** 小控件加一行 token 化标签，避免看起来像不可点的纯文本。 */
    QWidget* wrapWithLabel(QWidget* control, const QString& label, QWidget* parent);
    /** 禁用态 action 对应的 Ribbon 按钮设禁止光标；主按钮设 objectName 供 QSS 上色。 */
    void syncActionWidgets(QAction* action);

    SARibbonBar* m_bar = nullptr;
    QHash<QString, QAction*> m_actions;
    QHash<QString, QComboBox*> m_algoCombos;
    QList<BackendSelector*> m_backendSelectors;
    QComboBox* m_shadingCombo = nullptr;
    QComboBox* m_colorMapCombo = nullptr;
    QSlider* m_pointSizeSlider = nullptr;
    QButtonGroup* m_normalsGroup = nullptr;
    QButtonGroup* m_viewportLayoutGroup = nullptr;
    QSlider* m_lodSlider = nullptr;
    QSpinBox* m_lodSpin = nullptr;
    QSlider* m_rgbGainSlider = nullptr;
    QLineEdit* m_commandEdit = nullptr;
    QComboBox* m_segModelCombo = nullptr;
    QComboBox* m_segAssistCombo = nullptr;
};

}  // namespace pcdv::app
