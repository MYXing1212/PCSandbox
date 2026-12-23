#pragma once

/**
 * CommandPalette.h — 命令面板（借鉴 Rerun / VS Code / CloudCompare 第三入口，Ctrl+K / Ctrl+Shift+P）。
 *
 * 输入即过滤 Ribbon 已注册动作 + 页签切换伪命令；Enter 执行动作（只触发 QAction::trigger()，
 * 不手工翻转 checkable 状态）；Esc 关闭并把焦点还给视口。不新增 SVG 图标（沿用动作自带图标）。
 * 后续迭代 5 的 Agent 编排入口复用本面板（Tab 切换模式）。
 */

#include "RibbonSetup.h"

#include <QDialog>
#include <QList>

class QLabel;
class QLineEdit;
class QListWidget;

namespace pcdv::app {

class CommandPalette : public QDialog {
    Q_OBJECT
public:
    explicit CommandPalette(RibbonSetup* ribbon, QWidget* parent = nullptr);

    /** 打开面板（清空输入、刷新条目、定位到父窗口上方居中）。 */
    void openPalette();
    void closePalette();

    /** 当前过滤后的可见条目数 / 当前选中动作键 / 过滤后键列表（供探针断言）。 */
    int visibleCount() const;
    QString currentKey() const;
    QStringList visibleKeys() const;

    /** 由探针/脚本注入查询串（等价于用户输入）。 */
    void setQuery(const QString& text);
    /** 执行当前选中项（Enter 同路径）。 */
    void executeCurrent();

signals:
    void commandTriggered(const QString& key);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void rebuild();
    void moveSelection(int delta);

    RibbonSetup* m_ribbon = nullptr;
    QLineEdit* m_input = nullptr;
    QListWidget* m_list = nullptr;
    QLabel* m_hint = nullptr;
    QList<RibbonSetup::PaletteEntry> m_visible;
};

}  // namespace pcdv::app
