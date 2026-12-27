#pragma once

/**
 * ShortcutsPanel.h — 快捷键与操作帮助（F1 / Ctrl+/，非模态内嵌浮层）。
 * 工业软件必须让操作者随时查得到"这个键做什么"：按 文件 / 视图 / 执行与面板 / AI 助手 分组列出。
 * 作为主窗口内浮层（与命令面板同一哲学）：不新建顶层窗口，截图与自检都走同一渲染面。
 */

#include <QFrame>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

class QGridLayout;
class QLabel;
class QPushButton;

namespace pcdv::app {

class ShortcutsPanel : public QFrame {
    Q_OBJECT
public:
    explicit ShortcutsPanel(QWidget* parent = nullptr);

    /** 以 host 为参照居中弹出并置顶。 */
    void popupCentered(QWidget* host);

    int rowCount() const { return m_rows; }
    QString titleText() const;
    QStringList keys() const { return m_keys; }

signals:
    void closed();

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    void addCard(QGridLayout* grid, int col, int row, const QString& title,
                 const QList<QPair<QString, QString>>& rows);

    int m_rows = 0;
    QStringList m_keys;
    QLabel* m_title = nullptr;
    QPushButton* m_close = nullptr;
};

}  // namespace pcdv::app
