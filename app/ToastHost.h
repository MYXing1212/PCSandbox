#pragma once

/**
 * ToastHost.h — 轻提示宿主（工作区右上角，最多 3 条，自动消失 3.2s）。
 * 工业软件里动作反馈不能只靠会被下一条覆盖的状态栏文字：
 * 导入完成 / 导出落地 / 推理结束 / 绑定 GT 等关键结果在视口上方短暂停留并语义着色。
 * 宿主不拦截鼠标（WA_TransparentForMouseEvents），不影响视口交互；重复文本 1s 内去重。
 */

#include <QString>
#include <QVector>
#include <QWidget>

class QFrame;
class QVBoxLayout;

namespace pcdv::app {

class ToastHost : public QWidget {
    Q_OBJECT
public:
    explicit ToastHost(QWidget* parent = nullptr);

    /** level = "auto"（按文案归类）| "info" | "success" | "error"。返回是否实际显示。 */
    bool showMessage(const QString& text, const QString& level = QStringLiteral("auto"));
    int visibleCount() const { return m_cards.size(); }
    QString lastText() const { return m_lastText; }
    /** 最近一条提示的语义级别：info / success / error。 */
    QString lastLevel() const { return m_lastLevel; }
    void dismissAll();

private:
    QString classify(const QString& text) const;
    void addCard(const QString& text, const QString& level);
    void removeCard(QFrame* card);

    QVBoxLayout* m_layout = nullptr;
    QVector<QFrame*> m_cards;
    QString m_lastText;
    QString m_lastLevel;
    qint64 m_lastMs = 0;
};

}  // namespace pcdv::app
