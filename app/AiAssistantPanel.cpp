#include "AiAssistantPanel.h"

#include "Icons.h"
#include "ThemeTokens.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace pcdv::app {

AiAssistantPanel::AiAssistantPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("aiAssistantPanel"));
    setMinimumWidth(0);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    buildUi();
}

AiAssistantPanel::~AiAssistantPanel() {
    if (m_proc) {
        if (m_proc->state() != QProcess::NotRunning) {
            m_proc->write("{\"type\":\"shutdown\"}\n");
            m_proc->waitForBytesWritten(300);
            m_proc->waitForFinished(800);
            if (m_proc->state() != QProcess::NotRunning) m_proc->kill();
        }
    }
}

QString AiAssistantPanel::htmlEscape(const QString& text) const {
    QString out = text.toHtmlEscaped();
    out.replace(QLatin1Char('\n'), QStringLiteral("<br/>"));
    return out;
}

void AiAssistantPanel::buildUi() {
    const ThemeTokens& t = ThemeTokens::instance();
    const QString fg = t.value(QStringLiteral("fg"));
    const QString muted = t.value(QStringLiteral("muted"));
    const QString accent = t.value(QStringLiteral("accent"));
    const QString surface = t.value(QStringLiteral("surface"));
    const QString warm = t.value(QStringLiteral("surface-warm"));
    const int btn = Icons::size(QStringLiteral("icon-inline"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 5, 8, 5);
    root->setSpacing(4);

    // ---- 状态条：模式 · 模型 · 密钥掩码 + 配置入口 ----
    auto* head = new QHBoxLayout;
    head->setSpacing(6);
    m_status = new QLabel(QStringLiteral("AI 助手未启动"), this);
    m_status->setObjectName(QStringLiteral("aiStatusLabel"));
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_status->setMinimumWidth(0);
    m_status->setStyleSheet(QStringLiteral("color:%1;").arg(muted));
    head->addWidget(m_status, 1);
    m_configBtn = new QPushButton(QStringLiteral("配置"), this);
    m_configBtn->setObjectName(QStringLiteral("aiConfigBtn"));
    m_configBtn->setToolTip(QStringLiteral("模型接入：Base URL / 模型名 / 密钥（只显示掩码）/ 视觉开关 / 测试连接"));
    m_configBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    head->addWidget(m_configBtn, 0, Qt::AlignTop);
    root->addLayout(head);

    // ---- 会话条 ----
    auto* sessRow = new QHBoxLayout;
    sessRow->setSpacing(4);
    m_sessionCombo = new QComboBox(this);
    m_sessionCombo->setObjectName(QStringLiteral("aiSessionCombo"));
    m_sessionCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_sessionCombo->setMinimumWidth(0);
    m_sessionCombo->setToolTip(QStringLiteral("历史会话（重启后仍在；切换会话会载入历史）"));
    sessRow->addWidget(m_sessionCombo, 1);
    m_newBtn = new QPushButton(QStringLiteral("新建"), this);
    m_newBtn->setObjectName(QStringLiteral("aiNewSessionBtn"));
    m_delBtn = new QPushButton(QStringLiteral("删除"), this);
    m_delBtn->setObjectName(QStringLiteral("aiDeleteSessionBtn"));
    sessRow->addWidget(m_newBtn, 0);
    sessRow->addWidget(m_delBtn, 0);
    root->addLayout(sessRow);

    // ---- 配置面板（默认折叠） ----
    m_configPanel = new QFrame(this);
    m_configPanel->setObjectName(QStringLiteral("aiConfigPanel"));
    m_configPanel->setStyleSheet(QStringLiteral("QFrame#aiConfigPanel{background:%1;border:1px solid %2;}")
                                     .arg(warm, t.value(QStringLiteral("line"))));
    auto* cfgLay = new QVBoxLayout(m_configPanel);
    cfgLay->setContentsMargins(8, 6, 8, 6);
    cfgLay->setSpacing(4);
    auto addRow = [&](const QString& label, QWidget* w) {
        auto* r = new QHBoxLayout;
        r->setSpacing(6);
        auto* l = new QLabel(label, m_configPanel);
        l->setObjectName(QStringLiteral("formLabel"));
        l->setFixedWidth(58);
        r->addWidget(l, 0);
        r->addWidget(w, 1);
        cfgLay->addLayout(r);
    };
    m_baseUrlEdit = new QLineEdit(m_configPanel);
    m_baseUrlEdit->setObjectName(QStringLiteral("aiBaseUrlEdit"));
    m_baseUrlEdit->setPlaceholderText(QStringLiteral("OpenAI 兼容端点，如 https://api.deepseek.com/v1"));
    addRow(QStringLiteral("Base URL"), m_baseUrlEdit);
    m_modelEdit = new QLineEdit(m_configPanel);
    m_modelEdit->setObjectName(QStringLiteral("aiModelEdit"));
    m_modelEdit->setPlaceholderText(QStringLiteral("模型名，如 deepseek-flash"));
    addRow(QStringLiteral("模型"), m_modelEdit);
    m_keyEdit = new QLineEdit(m_configPanel);
    m_keyEdit->setObjectName(QStringLiteral("aiKeyEdit"));
    m_keyEdit->setEchoMode(QLineEdit::Password);
    m_keyEdit->setPlaceholderText(QStringLiteral("密钥（留空不改；环境变量 PCDV_AI_API_KEY 优先）"));
    addRow(QStringLiteral("密钥"), m_keyEdit);
    m_visionCheck = new QCheckBox(QStringLiteral("启用视觉理解（截图随消息发送）"), m_configPanel);
    m_visionCheck->setObjectName(QStringLiteral("aiVisionCheck"));
    cfgLay->addWidget(m_visionCheck);
    auto* cfgBtns = new QHBoxLayout;
    cfgBtns->setSpacing(4);
    m_saveBtn = new QPushButton(QStringLiteral("保存"), m_configPanel);
    m_saveBtn->setObjectName(QStringLiteral("aiSaveBtn"));
    m_testBtn = new QPushButton(QStringLiteral("测试连接"), m_configPanel);
    m_testBtn->setObjectName(QStringLiteral("aiTestBtn"));
    m_testBtn->setToolTip(QStringLiteral("真实发送一条最短请求验证配置（消耗少量 Token）"));
    m_resetKeyBtn = new QPushButton(QStringLiteral("重置密钥"), m_configPanel);
    m_resetKeyBtn->setObjectName(QStringLiteral("aiResetKeyBtn"));
    cfgBtns->addWidget(m_saveBtn);
    cfgBtns->addWidget(m_testBtn);
    cfgBtns->addWidget(m_resetKeyBtn);
    cfgBtns->addStretch(1);
    cfgLay->addLayout(cfgBtns);
    m_cfgStatus = new QLabel(QStringLiteral("尚未配置密钥：未配置时走离线指令模式"), m_configPanel);
    m_cfgStatus->setObjectName(QStringLiteral("aiConfigStatus"));
    m_cfgStatus->setWordWrap(true);
    m_cfgStatus->setStyleSheet(QStringLiteral("color:%1;").arg(muted));
    cfgLay->addWidget(m_cfgStatus);
    m_configPanel->setVisible(false);
    root->addWidget(m_configPanel);

    // ---- 对话记录 ----
    m_transcript = new QTextBrowser(this);
    m_transcript->setObjectName(QStringLiteral("aiTranscript"));
    m_transcript->setOpenExternalLinks(false);
    m_transcript->setFrameShape(QFrame::NoFrame);
    m_transcript->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    m_transcript->setMinimumWidth(0);
    m_transcript->setStyleSheet(QStringLiteral("QTextBrowser{background:%1;color:%2;border:1px solid %3;}")
                                    .arg(surface, fg, t.value(QStringLiteral("line"))));
    m_transcript->document()->setDefaultStyleSheet(
        QStringLiteral("p{margin:2px 0;}"));
    root->addWidget(m_transcript, 1);

    // 快捷问题 chips：高频只读指令一键发起（在线走工具调用、离线走确定路由，两条路径都支持）。
    auto* chips = new QHBoxLayout;
    chips->setSpacing(4);
    const auto makeChip = [&](const QString& text, const QString& objName, const QString& tip) {
        auto* b = new QPushButton(text, this);
        b->setObjectName(objName);
        b->setToolTip(tip);
        // 三枚 chip 平分面板宽度：忽略 text sizeHint，避免把右侧停靠区最小宽度顶大导致主窗口变宽。
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        b->setMinimumWidth(0);
        b->setStyleSheet(QStringLiteral("QPushButton{font-size:11px; padding:3px 4px;}"));
        chips->addWidget(b, 1);
        connect(b, &QPushButton::clicked, this, [this, text]() {
            if (!m_input) return;
            m_input->setPlainText(text);
            onSendClicked();
        });
        return b;
    };
    m_quickExplain = makeChip(QStringLiteral("解释最近运行"), QStringLiteral("aiQuickExplain"),
                              QStringLiteral("读取最近一条运行：判定 / 关键指标 / digest / 基线对比"));
    m_quickCompare = makeChip(QStringLiteral("对比最近两次"), QStringLiteral("aiQuickCompare"),
                              QStringLiteral("对比最近两条同算法运行的三态与指标差异"));
    m_quickState = makeChip(QStringLiteral("工作区状态"), QStringLiteral("aiQuickState"),
                            QStringLiteral("总结当前页签、实体、算法参数、视图与最近日志"));
    root->addLayout(chips);

    // ---- 写操作审批条（默认隐藏） ----
    m_approvalBar = new QFrame(this);
    m_approvalBar->setObjectName(QStringLiteral("aiApprovalBar"));
    m_approvalBar->setStyleSheet(QStringLiteral("QFrame#aiApprovalBar{background:%1;border:1px solid %2;}")
                                    .arg(warm, t.value(QStringLiteral("warn"))));
    auto* apLay = new QVBoxLayout(m_approvalBar);
    apLay->setContentsMargins(8, 6, 8, 6);
    apLay->setSpacing(4);
    m_approvalLabel = new QLabel(m_approvalBar);
    m_approvalLabel->setObjectName(QStringLiteral("aiApprovalLabel"));
    m_approvalLabel->setWordWrap(true);
    m_approvalLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_approvalLabel->setStyleSheet(QStringLiteral("color:%1;").arg(fg));
    apLay->addWidget(m_approvalLabel);
    auto* apBtns = new QHBoxLayout;
    apBtns->setSpacing(6);
    m_approveBtn = new QPushButton(QStringLiteral("批准"), m_approvalBar);
    m_approveBtn->setObjectName(QStringLiteral("aiApproveBtn"));
    m_approveBtn->setIcon(Icons::get(QStringLiteral("circle-check"), btn, QStringLiteral("accent")));
    m_rejectBtn = new QPushButton(QStringLiteral("拒绝"), m_approvalBar);
    m_rejectBtn->setObjectName(QStringLiteral("aiRejectBtn"));
    m_rejectBtn->setIcon(Icons::get(QStringLiteral("circle-x"), btn));
    apBtns->addWidget(m_approveBtn);
    apBtns->addWidget(m_rejectBtn);
    apBtns->addStretch(1);
    apLay->addLayout(apBtns);
    m_approvalBar->setVisible(false);
    root->addWidget(m_approvalBar);

    // ---- 输入区 ----
    auto* inputRow = new QHBoxLayout;
    inputRow->setSpacing(6);
    m_input = new QPlainTextEdit(this);
    m_input->setObjectName(QStringLiteral("aiInput"));
    m_input->setPlaceholderText(QStringLiteral("问 AI：解释最近一次运行 / 把视图切成四视口 / 存一个参数快照…"));
    m_input->setFixedHeight(58);
    m_input->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_input->setTabChangesFocus(true);
    inputRow->addWidget(m_input, 1);
    m_sendBtn = new QPushButton(QStringLiteral("发送"), this);
    m_sendBtn->setObjectName(QStringLiteral("aiSendBtn"));
    m_sendBtn->setIcon(Icons::get(QStringLiteral("scan-search"), btn, QStringLiteral("accent")));
    m_sendBtn->setToolTip(QStringLiteral("发送给 AI 助手（写操作会在上方弹出审批条，需点「批准」）"));
    inputRow->addWidget(m_sendBtn, 0, Qt::AlignBottom);
    root->addLayout(inputRow);

    connect(m_configBtn, &QPushButton::clicked, this, [this]() { openConfig(!m_configPanel->isVisible()); });
    connect(m_sendBtn, &QPushButton::clicked, this, &AiAssistantPanel::onSendClicked);
    connect(m_newBtn, &QPushButton::clicked, this, &AiAssistantPanel::onNewSession);
    connect(m_delBtn, &QPushButton::clicked, this, &AiAssistantPanel::onDeleteSession);
    connect(m_sessionCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &AiAssistantPanel::onSessionPicked);
    connect(m_saveBtn, &QPushButton::clicked, this, &AiAssistantPanel::onSaveConfig);
    connect(m_testBtn, &QPushButton::clicked, this, &AiAssistantPanel::onTestConnection);
    connect(m_resetKeyBtn, &QPushButton::clicked, this, &AiAssistantPanel::onResetKey);
    connect(m_approveBtn, &QPushButton::clicked, this, [this]() { approvePending(true); });
    connect(m_rejectBtn, &QPushButton::clicked, this, [this]() { approvePending(false); });

    appendToolLine(QStringLiteral("AI 助手：先读工作区再回答；写操作需你批准；无密钥时走离线指令。"), true);
}

void AiAssistantPanel::ensureBridge() {
    if (m_proc) return;
    const QString repoRoot =
        QDir::cleanPath(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("../..")));
    const QString script = repoRoot + QStringLiteral("/tools/ai/pcdv_ai.py");
    if (!QFileInfo::exists(script)) {
        m_status->setText(QStringLiteral("未找到 AI 内核（tools/ai/pcdv_ai.py）：仅本地离线指令可用"));
        emit statusHint(QStringLiteral("AI 内核缺失：回退本地离线指令"));
        return;
    }
    QString py = qEnvironmentVariable("PCDV_PYTHON");
    if (py.isEmpty()) py = QStringLiteral("python");
    m_proc = new QProcess(this);
    m_proc->setWorkingDirectory(repoRoot);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
    env.insert(QStringLiteral("PYTHONUNBUFFERED"), QStringLiteral("1"));
    env.insert(QStringLiteral("PCDV_ROOT"), repoRoot);
    // qputenv 设置的值显式透传：自检/截图脚本靠 PCDV_AI_MOCK_FILE 注入脚本化响应。
    for (const char* k : {"PCDV_AI_MOCK_FILE", "PCDV_AI_MOCK_STATE", "PCDV_AI_API_KEY", "PCDV_AI_BASE_URL",
                          "PCDV_AI_MODEL", "PCDV_AI_VISION"}) {
        const QByteArray v = qgetenv(k);
        if (!v.isEmpty()) env.insert(QString::fromLatin1(k), QString::fromLocal8Bit(v));
    }
    m_proc->setProcessEnvironment(env);
    connect(m_proc, &QProcess::started, this, [this]() {
        // 握手：带首份工作区上下文；桥回 ready 后才允许发送消息。
        QJsonObject hello{{QStringLiteral("type"), QStringLiteral("hello")}};
        if (m_contextProvider) hello.insert(QStringLiteral("context"), m_contextProvider());
        sendBridge(hello);
    });
    connect(m_proc, &QProcess::readyReadStandardOutput, this, &AiAssistantPanel::onReadyRead);
    connect(m_proc, &QProcess::errorOccurred, this, &AiAssistantPanel::onProcError);
    m_proc->start(py, {QStringLiteral("-u"), script, QStringLiteral("--bridge"),
                       QStringLiteral("--root"), repoRoot});
    m_status->setText(QStringLiteral("AI 内核启动中…"));
}

void AiAssistantPanel::onProcError(QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) {
        m_ready = false;
        m_status->setText(QStringLiteral("AI 内核启动失败（未找到 Python）：回退本地离线指令"));
        emit statusHint(QStringLiteral("AI 内核未启动：使用本地离线指令（可设 PCDV_PYTHON 指定解释器）"));
    }
}

void AiAssistantPanel::onReadyRead() {
    if (!m_proc) return;
    m_buf.append(m_proc->readAllStandardOutput());
    int nl = m_buf.indexOf('\n');
    while (nl >= 0) {
        const QByteArray line = m_buf.left(nl).trimmed();
        m_buf.remove(0, nl + 1);
        if (!line.isEmpty()) {
            QJsonParseError err{};
            const QJsonDocument doc = QJsonDocument::fromJson(line, &err);
            if (err.error == QJsonParseError::NoError && doc.isObject()) handleMessage(doc.object());
        }
        nl = m_buf.indexOf('\n');
    }
}

void AiAssistantPanel::sendBridge(const QJsonObject& obj) {
    if (!m_proc || m_proc->state() != QProcess::Running) return;
    m_proc->write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    m_proc->write("\n");
    m_proc->waitForBytesWritten(500);
}

QString AiAssistantPanel::statusText() const { return m_status ? m_status->text() : QString(); }
QString AiAssistantPanel::configStatusText() const { return m_cfgStatus ? m_cfgStatus->text() : QString(); }

QString AiAssistantPanel::transcriptText() const {
    return m_transcript ? m_transcript->toPlainText() : QString();
}

void AiAssistantPanel::appendToolLine(const QString& text, bool ok) {
    if (!m_transcript) return;
    const ThemeTokens& t = ThemeTokens::instance();
    const QString color = ok ? t.value(QStringLiteral("muted")) : t.value(QStringLiteral("warn"));
    m_transcript->append(QStringLiteral("<div style=\"margin:2px 0;color:%1;font-size:12px;\">&#183; %2</div>")
                             .arg(color, htmlEscape(text)));
    if (QScrollBar* sb = m_transcript->verticalScrollBar()) sb->setValue(sb->maximum());
}

void AiAssistantPanel::appendBubble(const QString& role, const QString& text) {
    if (!m_transcript) return;
    const ThemeTokens& t = ThemeTokens::instance();
    QString who, color, bg;
    if (role == QStringLiteral("user")) {
        who = QStringLiteral("你");
        color = t.value(QStringLiteral("fg"));
        bg = t.value(QStringLiteral("surface-warm"));
    } else if (role == QStringLiteral("error")) {
        who = QStringLiteral("错误");
        color = t.value(QStringLiteral("warn"));
        bg = t.value(QStringLiteral("surface-warm"));
    } else {
        who = QStringLiteral("AI");
        color = t.value(QStringLiteral("accent"));
        bg = t.value(QStringLiteral("surface-warm"));
    }
    m_transcript->append(
        QStringLiteral("<div style=\"margin:6px 0;padding:4px 6px;background:%1;\">"
                       "<span style=\"color:%2;font-weight:600;\">%3</span><br/>%4</div>")
            .arg(bg, color, who, htmlEscape(text)));
    if (QScrollBar* sb = m_transcript->verticalScrollBar()) sb->setValue(sb->maximum());
}

void AiAssistantPanel::setBusy(bool busy) {
    m_busy = busy;
    if (m_sendBtn) m_sendBtn->setEnabled(!busy);
    for (QPushButton* b : {m_quickExplain, m_quickCompare, m_quickState})
        if (b) b->setEnabled(!busy);
    if (m_status) m_status->setText(m_statusBase + (busy ? QStringLiteral(" · 思考中…") : QString()));
}

void AiAssistantPanel::applyConfig(const QJsonObject& cfg) {
    m_mode = cfg.value(QStringLiteral("mode")).toString(m_mode);
    if (m_baseUrlEdit && m_baseUrlEdit->text().isEmpty())
        m_baseUrlEdit->setText(cfg.value(QStringLiteral("base_url")).toString());
    if (m_modelEdit && m_modelEdit->text().isEmpty())
        m_modelEdit->setText(cfg.value(QStringLiteral("model")).toString());
    if (m_visionCheck) m_visionCheck->setChecked(cfg.value(QStringLiteral("vision")).toBool(false));
    const QString masked = cfg.value(QStringLiteral("key_masked")).toString(QStringLiteral("未配置"));
    const QString keySource = cfg.value(QStringLiteral("key_source")).toString(QStringLiteral("none"));
    if (m_keyEdit) {
        m_keyEdit->clear();
        m_keyEdit->setPlaceholderText(QStringLiteral("当前：%1（%2）· 留空不改").arg(masked, keySource));
    }
    const QString modeZh = m_mode == QStringLiteral("llm") ? QStringLiteral("在线模型")
                           : m_mode == QStringLiteral("mock") ? QStringLiteral("脚本化测试")
                                                              : QStringLiteral("离线指令");
    m_statusBase = QStringLiteral("%1 · %2 · 密钥 %3（%4）")
                       .arg(modeZh, cfg.value(QStringLiteral("model")).toString(), masked, keySource);
    if (m_status) m_status->setText(m_statusBase + (m_busy ? QStringLiteral(" · 思考中…") : QString()));
    if (m_cfgStatus) {
        const QString modeTip = m_mode == QStringLiteral("offline")
                                    ? QStringLiteral("未配置密钥：离线指令可用（俯视/四视口/解释最近运行/对比/快照/技能…）")
                                    : QStringLiteral("已接入 OpenAI 兼容端点；测试连接会真实发送一条最短请求");
        m_cfgStatus->setText(QStringLiteral("当前密钥：%1（来源 %2）· %3").arg(masked, keySource, modeTip));
    }
}

void AiAssistantPanel::setSessions(const QJsonArray& rows) {
    if (!m_sessionCombo) return;
    const QSignalBlocker block(m_sessionCombo);
    m_sessionCombo->clear();
    int pick = -1;
    for (const QJsonValue& v : rows) {
        const QJsonObject s = v.toObject();
        const QString sid = s.value(QStringLiteral("session_id")).toString();
        const QString title = s.value(QStringLiteral("title")).toString(QStringLiteral("新会话"));
        const int turns = s.value(QStringLiteral("turns")).toInt();
        m_sessionCombo->addItem(QStringLiteral("%1 · %2 轮").arg(title).arg(turns), sid);
        if (sid == m_sessionId) pick = m_sessionCombo->count() - 1;
    }
    if (pick >= 0) m_sessionCombo->setCurrentIndex(pick);
}

void AiAssistantPanel::renderSession(const QJsonObject& session) {
    m_sessionId = session.value(QStringLiteral("session_id")).toString();
    if (m_sessionCombo) {
        const QSignalBlocker block(m_sessionCombo);
        const int idx = m_sessionCombo->findData(m_sessionId);
        if (idx >= 0) m_sessionCombo->setCurrentIndex(idx);
    }
    if (!m_transcript) return;
    m_transcript->clear();
    const QJsonArray ts = session.value(QStringLiteral("transcript")).toArray();
    for (const QJsonValue& v : ts) {
        const QJsonObject t = v.toObject();
        const QString role = t.value(QStringLiteral("role")).toString();
        const QString text = t.value(QStringLiteral("text")).toString();
        if (role == QStringLiteral("user") || role == QStringLiteral("assistant") || role == QStringLiteral("error"))
            appendBubble(role, text);
        else
            appendToolLine(text, t.value(QStringLiteral("ok")).toBool(true));
    }
    if (ts.isEmpty()) {
        appendToolLine(QStringLiteral("新会话：可问「解释最近一次运行」「把视图切成四视口」「存一个参数快照」「列出技能」。"), true);
    }
}

void AiAssistantPanel::handleEvent(const QJsonObject& ev) {
    const QString kind = ev.value(QStringLiteral("kind")).toString();
    if (kind == QStringLiteral("state")) {
        const bool thinking = ev.value(QStringLiteral("state")).toString() == QStringLiteral("thinking");
        if (thinking && m_status) m_status->setText(m_statusBase + QStringLiteral(" · 思考中…"));
        return;
    }
    if (kind == QStringLiteral("tool_call")) {
        appendToolLine(QStringLiteral("调用工具 %1").arg(ev.value(QStringLiteral("tool")).toString()), true);
        return;
    }
    if (kind == QStringLiteral("tool_result")) {
        appendToolLine(QStringLiteral("%1：%2").arg(ev.value(QStringLiteral("tool")).toString(),
                                                 ev.value(QStringLiteral("summary")).toString()),
                       ev.value(QStringLiteral("ok")).toBool(true));
        return;
    }
    if (kind == QStringLiteral("need_approval")) {
        m_pendingApprovalId = ev.value(QStringLiteral("request_id")).toString();
        if (m_approvalLabel) {
            m_approvalLabel->setText(QStringLiteral("写操作需批准：%1\n%2")
                                         .arg(ev.value(QStringLiteral("tool")).toString(),
                                              ev.value(QStringLiteral("impact")).toString()));
        }
        if (m_approvalBar) m_approvalBar->setVisible(true);
        emit statusHint(QStringLiteral("AI 请求执行写操作，等待批准：%1")
                            .arg(ev.value(QStringLiteral("tool")).toString()));
        return;
    }
    if (kind == QStringLiteral("approval_resolved")) {
        m_pendingApprovalId.clear();
        if (m_approvalBar) m_approvalBar->setVisible(false);
        return;
    }
    if (kind == QStringLiteral("assistant_message")) {
        appendBubble(QStringLiteral("assistant"), ev.value(QStringLiteral("text")).toString());
        return;
    }
    if (kind == QStringLiteral("error")) {
        appendBubble(QStringLiteral("error"),
                     QStringLiteral("%1：%2").arg(ev.value(QStringLiteral("error_code")).toString(),
                                                  ev.value(QStringLiteral("message")).toString()));
    }
}

void AiAssistantPanel::handleMessage(const QJsonObject& obj) {
    const QString type = obj.value(QStringLiteral("type")).toString();
    if (type == QStringLiteral("ready")) {
        m_ready = true;
        m_mode = obj.value(QStringLiteral("mode")).toString(m_mode);
        applyConfig(obj.value(QStringLiteral("config")).toObject());
        setSessions(obj.value(QStringLiteral("sessions")).toArray());
        emit statusHint(QStringLiteral("AI 助手就绪：%1 个工具 · %2")
                            .arg(obj.value(QStringLiteral("tools")).toInt())
                            .arg(m_statusBase));
        return;
    }
    if (type == QStringLiteral("config")) {
        applyConfig(obj.value(QStringLiteral("config")).toObject());
        return;
    }
    if (type == QStringLiteral("config_test")) {
        const bool ok = obj.value(QStringLiteral("ok")).toBool(false);
        const QString text = ok
            ? QStringLiteral("连接成功：%1 · %2 ms").arg(obj.value(QStringLiteral("model")).toString())
                                                 .arg(obj.value(QStringLiteral("latency_ms")).toInt())
            : QStringLiteral("连接失败：%1 — %2").arg(obj.value(QStringLiteral("error_code")).toString(),
                                                   obj.value(QStringLiteral("error")).toString());
        if (m_cfgStatus) m_cfgStatus->setText(text);
        emit statusHint(QStringLiteral("AI 配置测试：%1").arg(text));
        return;
    }
    if (type == QStringLiteral("sessions")) {
        setSessions(obj.value(QStringLiteral("sessions")).toArray());
        return;
    }
    if (type == QStringLiteral("session_loaded")) {
        renderSession(obj.value(QStringLiteral("session")).toObject());
        return;
    }
    if (type == QStringLiteral("ui_request")) {
        const QString reqId = obj.value(QStringLiteral("request_id")).toString();
        const QString tool = obj.value(QStringLiteral("tool")).toString();
        const QJsonObject args = obj.value(QStringLiteral("args")).toObject();
        QJsonObject result;
        if (m_uiToolHandler) result = m_uiToolHandler(tool, args);
        if (result.isEmpty())
            result = QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error_code"), QStringLiteral("UI_UNAVAILABLE")},
                                 {QStringLiteral("error"), QStringLiteral("桌面端未接界面工具处理器")}};
        sendBridge(QJsonObject{{QStringLiteral("type"), QStringLiteral("ui_result")},
                               {QStringLiteral("request_id"), reqId},
                               {QStringLiteral("ok"), true},
                               {QStringLiteral("data"), result}});
        return;
    }
    if (type == QStringLiteral("event")) {
        handleEvent(obj);
        return;
    }
    if (type == QStringLiteral("turn_done")) {
        setBusy(false);
        if (!obj.value(QStringLiteral("ok")).toBool(true) && obj.value(QStringLiteral("message")).toString().isEmpty()) {
            appendBubble(QStringLiteral("error"), obj.value(QStringLiteral("error_code")).toString());
        }
        return;
    }
}

void AiAssistantPanel::onSendClicked() {
    if (!m_input) return;
    const QString text = m_input->toPlainText().trimmed();
    if (text.isEmpty()) return;
    ensureBridge();
    if (!m_proc) {
        emit fallbackCommand(text);
        m_input->clear();
        return;
    }
    if (!m_ready) {
        emit statusHint(QStringLiteral("AI 内核启动中：请稍候再发送（离线指令可直接用 Ribbon 指令框）"));
        return;
    }
    if (m_busy) {
        emit statusHint(QStringLiteral("上一条消息仍在处理，请稍候"));
        return;
    }
    appendBubble(QStringLiteral("user"), text);
    m_input->clear();
    m_sendId = QStringLiteral("u") + QString::number(++m_chatSeq);
    setBusy(true);
    QJsonObject obj{{QStringLiteral("type"), QStringLiteral("chat")},
                    {QStringLiteral("id"), m_sendId},
                    {QStringLiteral("text"), text}};
    if (m_contextProvider) obj.insert(QStringLiteral("context"), m_contextProvider());
    sendBridge(obj);
}

void AiAssistantPanel::sendMessage(const QString& text) {
    if (!m_input) return;
    m_input->setPlainText(text);
    onSendClicked();
}

void AiAssistantPanel::approvePending(bool allow) {
    if (m_pendingApprovalId.isEmpty()) return;
    const QString reqId = m_pendingApprovalId;
    m_pendingApprovalId.clear();
    sendBridge(QJsonObject{{QStringLiteral("type"), QStringLiteral("approval")},
                           {QStringLiteral("request_id"), reqId},
                           {QStringLiteral("allow"), allow}});
    if (m_approvalBar) m_approvalBar->setVisible(false);
    appendToolLine(allow ? QStringLiteral("已批准写操作") : QStringLiteral("已拒绝写操作（未产生写入）"), allow);
}

void AiAssistantPanel::openConfig(bool show) {
    if (!m_configPanel) return;
    m_configPanel->setVisible(show);
    if (m_configBtn) m_configBtn->setText(show ? QStringLiteral("收起") : QStringLiteral("配置"));
}

void AiAssistantPanel::onSaveConfig() {
    ensureBridge();
    QJsonObject obj{{QStringLiteral("type"), QStringLiteral("config_set")},
                    {QStringLiteral("base_url"), m_baseUrlEdit->text().trimmed()},
                    {QStringLiteral("model"), m_modelEdit->text().trimmed()},
                    {QStringLiteral("vision"), m_visionCheck->isChecked()}};
    if (!m_keyEdit->text().trimmed().isEmpty()) obj.insert(QStringLiteral("api_key"), m_keyEdit->text().trimmed());
    sendBridge(obj);
    m_keyEdit->clear();
}

void AiAssistantPanel::saveConfigFromUi() { onSaveConfig(); }

void AiAssistantPanel::onTestConnection() {
    ensureBridge();
    QJsonObject obj{{QStringLiteral("type"), QStringLiteral("test_connection")},
                    {QStringLiteral("base_url"), m_baseUrlEdit->text().trimmed()},
                    {QStringLiteral("model"), m_modelEdit->text().trimmed()},
                    {QStringLiteral("vision"), m_visionCheck->isChecked()}};
    if (!m_keyEdit->text().trimmed().isEmpty()) obj.insert(QStringLiteral("api_key"), m_keyEdit->text().trimmed());
    if (m_cfgStatus) m_cfgStatus->setText(QStringLiteral("正在测试连接…"));
    sendBridge(obj);
    m_keyEdit->clear();
}

void AiAssistantPanel::onResetKey() {
    ensureBridge();
    sendBridge(QJsonObject{{QStringLiteral("type"), QStringLiteral("reset_key")}});
    m_keyEdit->clear();
}

void AiAssistantPanel::onNewSession() {
    ensureBridge();
    sendBridge(QJsonObject{{QStringLiteral("type"), QStringLiteral("new_session")}});
}

void AiAssistantPanel::onDeleteSession() {
    if (m_sessionId.isEmpty()) return;
    ensureBridge();
    sendBridge(QJsonObject{{QStringLiteral("type"), QStringLiteral("delete_session")},
                           {QStringLiteral("session_id"), m_sessionId}});
}

void AiAssistantPanel::onSessionPicked(int index) {
    if (index < 0 || !m_sessionCombo) return;
    const QString sid = m_sessionCombo->itemData(index).toString();
    if (sid.isEmpty() || sid == m_sessionId) return;
    if (m_busy) {
        emit statusHint(QStringLiteral("对话进行中，稍后再切换会话"));
        const QSignalBlocker block(m_sessionCombo);
        const int back = m_sessionCombo->findData(m_sessionId);
        if (back >= 0) m_sessionCombo->setCurrentIndex(back);
        return;
    }
    sendBridge(QJsonObject{{QStringLiteral("type"), QStringLiteral("load_session")},
                           {QStringLiteral("session_id"), sid}});
}

}  // namespace pcdv::app
