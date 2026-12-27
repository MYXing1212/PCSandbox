#pragma once

/**
 * AiAssistantPanel.h — 内置 AI 助手面板（v1.5，参考 MossFlow AI 助手界面）。
 *
 * 结构（右栏 320px 停靠，默认隐藏；文件页签「AI 助手」/ Ctrl+J 打开）：
 *   状态条（模式·模型·密钥掩码） + 会话下拉/新建/删除 + 配置按钮
 *   [配置面板（默认折叠）：Base URL / 模型 / 密钥（掩码）/ 视觉 / 保存 / 测试连接 / 重置密钥]
 *   对话记录（用户 / AI / 工具调用与结果）
 *   [审批条（仅写操作待批准时显示）：影响面 + 批准 / 拒绝]
 *   输入框 + 发送
 *
 * 与 AI 内核（tools/ai/pcdv_ai.py --bridge）走 stdin/stdout JSON lines：
 *   - 无密钥 / 无 Python 时自动退化：内核走离线指令路由；进程不可用时回退到本地 CommandIntent。
 *   - 写操作（run_algorithm / update_skill / restore_snapshot …）必须在此面板点「批准」。
 *   - 界面动作（ui_action / ui_select_entity / ui_capture_view / ui_set_params）由 MainWindow 执行后回填。
 */

#include <QJsonObject>
#include <QProcess>
#include <QWidget>

#include <functional>

class QCheckBox;
class QComboBox;
class QJsonArray;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTextBrowser;

namespace pcdv::app {

class AiAssistantPanel : public QWidget {
    Q_OBJECT
public:
    explicit AiAssistantPanel(QWidget* parent = nullptr);
    ~AiAssistantPanel() override;

    /** 由 MainWindow 注入：读取当前工作区上下文。 */
    void setContextProvider(std::function<QJsonObject()> fn) { m_contextProvider = std::move(fn); }
    /** 由 MainWindow 注入：执行界面类工具（ui_action / ui_select_entity / ui_capture_view / ui_set_params）。 */
    void setUiToolHandler(std::function<QJsonObject(const QString&, const QJsonObject&)> fn) {
        m_uiToolHandler = std::move(fn);
    }

    /** 惰性启动 AI 内核桥（首次打开面板 / 首条消息时调用；可重复调用）。 */
    void ensureBridge();

    // ---- 供主窗口 / 自检 / 截图脚本使用 ----
    bool bridgeReady() const { return m_ready; }
    bool isBusy() const { return m_busy; }
    bool hasPendingApproval() const { return !m_pendingApprovalId.isEmpty(); }
    QString statusText() const;
    QString configStatusText() const;
    QString transcriptText() const;
    void sendMessage(const QString& text);
    void approvePending(bool allow);
    void openConfig(bool show);
    void saveConfigFromUi();

signals:
    /** 内核不可用时的本地回退：把文本交给 MainWindow 的离线指令解析（CommandIntent）。 */
    void fallbackCommand(const QString& text);
    void statusHint(const QString& text);

private slots:
    void onReadyRead();
    void onProcError(QProcess::ProcessError error);
    void onSendClicked();
    void onNewSession();
    void onDeleteSession();
    void onSessionPicked(int index);
    void onSaveConfig();
    void onTestConnection();
    void onResetKey();

private:
    void buildUi();
    void appendBubble(const QString& role, const QString& text);
    void appendToolLine(const QString& text, bool ok);
    void sendBridge(const QJsonObject& obj);
    void handleMessage(const QJsonObject& obj);
    void handleEvent(const QJsonObject& ev);
    void applyConfig(const QJsonObject& cfg);
    void setSessions(const QJsonArray& rows);
    void renderSession(const QJsonObject& session);
    void setBusy(bool busy);
    QString htmlEscape(const QString& text) const;

    QProcess* m_proc = nullptr;
    QByteArray m_buf;
    bool m_ready = false;
    bool m_busy = false;
    QString m_mode;
    QString m_sessionId;
    QString m_statusBase;
    QString m_sendId;
    int m_chatSeq = 0;
    QString m_pendingApprovalId;

    QLabel* m_status = nullptr;
    QComboBox* m_sessionCombo = nullptr;
    QPushButton* m_newBtn = nullptr;
    QPushButton* m_delBtn = nullptr;
    QPushButton* m_configBtn = nullptr;
    QWidget* m_configPanel = nullptr;
    QLineEdit* m_baseUrlEdit = nullptr;
    QLineEdit* m_modelEdit = nullptr;
    QLineEdit* m_keyEdit = nullptr;
    QCheckBox* m_visionCheck = nullptr;
    QPushButton* m_saveBtn = nullptr;
    QPushButton* m_testBtn = nullptr;
    QPushButton* m_resetKeyBtn = nullptr;
    QLabel* m_cfgStatus = nullptr;
    QTextBrowser* m_transcript = nullptr;
    QWidget* m_approvalBar = nullptr;
    QLabel* m_approvalLabel = nullptr;
    QPushButton* m_approveBtn = nullptr;
    QPushButton* m_rejectBtn = nullptr;
    QPlainTextEdit* m_input = nullptr;
    QPushButton* m_sendBtn = nullptr;
    QPushButton* m_quickExplain = nullptr;
    QPushButton* m_quickCompare = nullptr;
    QPushButton* m_quickState = nullptr;

    std::function<QJsonObject()> m_contextProvider;
    std::function<QJsonObject(const QString&, const QJsonObject&)> m_uiToolHandler;
};

}  // namespace pcdv::app
