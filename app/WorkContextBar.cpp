#include "WorkContextBar.h"

#include "Icons.h"
#include "ThemeTokens.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>

namespace pcdv::app {
namespace {

QFrame* makeSep(QWidget* parent) {
    auto* sep = new QFrame(parent);
    sep->setObjectName(QStringLiteral("ctxSep"));
    sep->setFixedSize(1, 14);
    return sep;
}

}  // namespace

WorkContextBar::WorkContextBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("workContextBar"));
    setFixedHeight(28);
    // 横向 Ignored：空间紧张时允许压缩（值带 tooltip），不把右侧 AI 停靠区顶得主窗口变宽。
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    setMinimumWidth(0);
    const ThemeTokens& t = ThemeTokens::instance();

    setStyleSheet(QStringLiteral(
        "QWidget#workContextBar { background: %1; border-bottom: 1px solid %2; }"
        "QFrame#ctxSep { background: %3; }")
                      .arg(t.value(QStringLiteral("surface")),
                           t.value(QStringLiteral("border-soft")),
                           t.value(QStringLiteral("border-soft"))));

    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(12, 0, 12, 0);
    lay->setSpacing(8);

    const auto addField = [&](const QString& caption, const QString& objName,
                              const QString& initial, int stretch) -> QLabel* {
        auto* cap = new QLabel(caption, this);
        cap->setObjectName(QStringLiteral("ctxCaption"));
        cap->setStyleSheet(QStringLiteral("color:%1; font-size:11px;")
                               .arg(t.value(QStringLiteral("muted"))));
        cap->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
        auto* val = new QLabel(initial, this);
        val->setObjectName(objName);
        val->setStyleSheet(QStringLiteral("color:%1; font-size:12px;")
                               .arg(t.value(QStringLiteral("fg-2"))));
        val->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        val->setMinimumWidth(0);
        val->setTextInteractionFlags(Qt::TextSelectableByMouse);
        lay->addWidget(cap);
        lay->addWidget(val, stretch);
        return val;
    };

    m_dataset = addField(QStringLiteral("数据集"), QStringLiteral("ctxDataset"),
                         QStringLiteral("未导入数据集 · 拖入点云文件"), 2);
    lay->addWidget(makeSep(this));
    m_algorithm = addField(QStringLiteral("当前"), QStringLiteral("ctxAlgorithm"),
                           QStringLiteral("文件 · 未选择算法"), 2);
    lay->addWidget(makeSep(this));
    m_backend = addField(QStringLiteral("后端"), QStringLiteral("ctxBackend"), QStringLiteral("—"), 1);
    lay->addWidget(makeSep(this));
    m_lastRun = addField(QStringLiteral("最近运行"), QStringLiteral("ctxLastRun"),
                         QStringLiteral("尚无运行记录"), 2);
    lay->addStretch(1);
    m_units = new QLabel(QStringLiteral("单位 mm · 视口坐标 X/Y/Z"), this);
    m_units->setObjectName(QStringLiteral("ctxUnits"));
    m_units->setStyleSheet(QStringLiteral("color:%1; font-size:11px;")
                               .arg(t.value(QStringLiteral("muted"))));
    m_units->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    lay->addWidget(m_units);
}

void WorkContextBar::setDataset(const QString& text) {
    if (!m_dataset) return;
    m_dataset->setText(text);
    m_dataset->setToolTip(text);
}

void WorkContextBar::setAlgorithm(const QString& text) {
    if (!m_algorithm) return;
    m_algorithm->setText(text);
    m_algorithm->setToolTip(text);
}

void WorkContextBar::setBackend(const QString& text, bool ready) {
    if (!m_backend) return;
    m_backend->setText(text);
    m_backend->setToolTip(text);
    const ThemeTokens& t = ThemeTokens::instance();
    m_backend->setStyleSheet(QStringLiteral("color:%1; font-size:12px;")
                                 .arg(t.value(ready ? QStringLiteral("fg-2") : QStringLiteral("warn"))));
}

void WorkContextBar::setLastRun(const QString& text, const QString& verdict) {
    if (!m_lastRun) return;
    m_lastRun->setText(text);
    m_lastRun->setToolTip(text);
    const ThemeTokens& t = ThemeTokens::instance();
    QString color = t.value(QStringLiteral("muted"));
    if (verdict == QStringLiteral("pass")) color = t.value(QStringLiteral("success"));
    else if (verdict == QStringLiteral("fail")) color = t.value(QStringLiteral("danger"));
    else if (verdict == QStringLiteral("unknown")) color = t.value(QStringLiteral("fg-2"));
    m_lastRun->setStyleSheet(QStringLiteral("color:%1; font-size:12px;").arg(color));
}

QString WorkContextBar::datasetText() const { return m_dataset ? m_dataset->text() : QString(); }
QString WorkContextBar::algorithmText() const { return m_algorithm ? m_algorithm->text() : QString(); }
QString WorkContextBar::backendText() const { return m_backend ? m_backend->text() : QString(); }
QString WorkContextBar::lastRunText() const { return m_lastRun ? m_lastRun->text() : QString(); }
QString WorkContextBar::unitsText() const { return m_units ? m_units->text() : QString(); }

}  // namespace pcdv::app
