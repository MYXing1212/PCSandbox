#include "MetricsPanel.h"

#include "../common/MetricsContainer.h"
#include "ThemeTokens.h"

#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QLayoutItem>
#include <QProgressBar>
#include <QVBoxLayout>

namespace pcdv::app {
namespace {

QLabel* makeMonoLabel(const QString& text, const QString& objectName, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName(objectName);
    QFont f = label->font();
    f.setFamily(ThemeTokens::instance().value(QStringLiteral("font-mono")));
    label->setFont(f);
    return label;
}

/** 带 accent 左竖线标题的卡片式分组；body 由 card 持有，无需单独释放。 */
QFrame* makeCard(const QString& title, QWidget* parent, QVBoxLayout*& body) {
    auto* card = new QFrame(parent);
    card->setObjectName(QStringLiteral("metricCard"));
    const int pad = static_cast<int>(ThemeTokens::instance().number(QStringLiteral("space-2")));
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(pad, pad, pad, pad);
    layout->setSpacing(pad / 2);
    auto* heading = new QLabel(title, card);
    heading->setObjectName(QStringLiteral("sectionTitle"));
    layout->addWidget(heading);
    body = new QVBoxLayout;
    layout->addLayout(body);
    return card;
}

}  // namespace

MetricsPanel::MetricsPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("metricsPanel"));
    m_root = new QVBoxLayout(this);
    m_root->setContentsMargins(12, 12, 12, 12);
    m_content = new QWidget(this);
    m_contentLayout = new QVBoxLayout(m_content);
    m_contentLayout->setContentsMargins(0, 0, 0, 0);
    m_root->addWidget(m_content);
    showEmpty();
}

void MetricsPanel::clearContent() {
    while (m_contentLayout->count() > 0) {
        QLayoutItem* item = m_contentLayout->takeAt(0);
        delete item->widget();
        delete item;
    }
}

void MetricsPanel::showLoading() {
    clearContent();
    auto* label = new QLabel(QStringLiteral("推理中…正在汇总指标"), m_content);
    label->setObjectName(QStringLiteral("emptyHint"));
    auto* bar = new QProgressBar(m_content);
    bar->setRange(0, 0);
    m_contentLayout->addWidget(label);
    m_contentLayout->addWidget(bar);
}

void MetricsPanel::showEmpty() {
    clearContent();
    auto* label = new QLabel(QStringLiteral("尚无推理结果\n选择算法并点击「执行」开始验证"), m_content);
    label->setObjectName(QStringLiteral("emptyHint"));
    label->setWordWrap(true);
    m_contentLayout->addWidget(label);
}

void MetricsPanel::showError(const QString& reason) {
    clearContent();
    auto* label = new QLabel(QStringLiteral("推理失败：") + reason, m_content);
    label->setObjectName(QStringLiteral("metricFail"));
    label->setWordWrap(true);
    m_contentLayout->addWidget(label);
}

void MetricsPanel::showResult(const QString& metricsJson, const QString& algoId,
                              const QString& backendText, bool hasGt) {
    clearContent();
    pcdv::MetricsContainer metrics;
    std::string err;
    if (!pcdv::MetricsContainer::fromMetricsJson(metricsJson.toStdString(), metrics, err)) {
        showError(QString::fromStdString(err));
        return;
    }

    // L1 结论层：卡片内给一句话结论 + 数据可信度来源。
    bool anyFail = false;
    bool anyPass = false;
    for (const auto& m : metrics.items()) {
        const pcdv::TriState st = metrics.pass(m.key);
        if (st == pcdv::TriState::False) anyFail = true;
        if (st == pcdv::TriState::True) anyPass = true;
    }
    QVBoxLayout* conclusionBody = nullptr;
    m_contentLayout->addWidget(makeCard(QStringLiteral("结论"), m_content, conclusionBody));
    auto* badge = new QLabel(anyFail ? QStringLiteral("不合格") : (anyPass ? QStringLiteral("合格")
                                                                          : QStringLiteral("已出结果")),
                             m_content);
    badge->setObjectName(anyFail ? QStringLiteral("metricBadgeFail")
                                 : QStringLiteral("metricBadgePass"));
    conclusionBody->addWidget(badge);

    auto* conclusion = new QLabel(anyFail ? QStringLiteral("存在指标超出阈值，请查看下方明细")
                                          : QStringLiteral("全部指标在阈值范围内"), m_content);
    conclusion->setWordWrap(true);
    conclusionBody->addWidget(conclusion);

    auto* meta = new QLabel(QStringLiteral("算法 ") + algoId + QStringLiteral("  ·  ") +
                                backendText + QStringLiteral("  ·  ") +
                                (hasGt ? QStringLiteral("与 GT 比对") : QStringLiteral("无 GT，仅自评估")),
                            m_content);
    meta->setObjectName(QStringLiteral("emptyHint"));
    meta->setWordWrap(true);
    conclusionBody->addWidget(meta);

    // L2 指标层：2 列网格，阈值越界只染数值（22px 等宽）。
    QVBoxLayout* metricBody = nullptr;
    m_contentLayout->addWidget(makeCard(QStringLiteral("指标明细"), m_content, metricBody));
    auto* grid = new QGridLayout;
    grid->setSpacing(static_cast<int>(ThemeTokens::instance().number(QStringLiteral("space-2"))));
    int row = 0;
    for (const auto& m : metrics.items()) {
        if (m.key == "elapsed_ms") continue;  // m.key 为 std::string
        const pcdv::TriState st = metrics.pass(m.key);
        const QString labelText = QString::fromStdString(m.key) +
                                  (m.hasThreshold
                                       ? QStringLiteral(" / ") +
                                             QString::number(m.threshold, 'g', 5) +
                                             (m.higherIsBetter ? QStringLiteral(" ≥")
                                                               : QStringLiteral(" ≤"))
                                       : QString());
        auto* label = new QLabel(labelText, m_content);
        label->setObjectName(QStringLiteral("formLabel"));
        const QString valueText = QString::number(m.value, 'g', 6) +
                                  QString::fromStdString(m.unit);
        auto* value = makeMonoLabel(valueText,
                                    st == pcdv::TriState::False ? QStringLiteral("metricFail")
                                    : st == pcdv::TriState::True ? QStringLiteral("metricPass")
                                                                 : QStringLiteral("metricValue"),
                                    m_content);
        value->setToolTip(labelText);
        grid->addWidget(label, row, 0);
        grid->addWidget(value, row, 1, Qt::AlignRight);
        ++row;
    }
    metricBody->addLayout(grid);
    m_contentLayout->addStretch(1);
}

}  // namespace pcdv::app
