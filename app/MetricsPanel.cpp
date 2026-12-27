#include "MetricsPanel.h"

#include "../common/MetricsContainer.h"
#include "Icons.h"
#include "ThemeTokens.h"

#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLayoutItem>
#include <QProgressBar>
#include <QSizePolicy>
#include <QStringList>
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
    int passCount = 0;
    int failCount = 0;
    int neutralCount = 0;
    for (const auto& m : metrics.items()) {
        if (m.key == "elapsed_ms") continue;
        const pcdv::TriState st = metrics.pass(m.key);
        if (st == pcdv::TriState::False) {
            anyFail = true;
            ++failCount;
        } else if (st == pcdv::TriState::True) {
            anyPass = true;
            ++passCount;
        } else {
            ++neutralCount;
        }
    }
    // 基线回退：Provider 在 metrics_json 中写入 fallback=true 与原因（AlgoJobRunner 注入），
    // 面板必须显著标出，避免把确定性基线结果误当成深度学习模型输出。
    bool fallback = false;
    QString fallbackReason;
    QJsonObject rootObj;
    const QJsonDocument metricDoc = QJsonDocument::fromJson(metricsJson.toUtf8());
    if (metricDoc.isObject()) {
        rootObj = metricDoc.object();
        fallback = rootObj.value(QStringLiteral("fallback")).toBool();
        fallbackReason = rootObj.value(QStringLiteral("fallback_reason")).toString();
    }
    // UX-02：算法自报 data.has_gt（离群 GT 标签 / 缺陷 GT 标签实体）优先于控制器推断，
    // 避免"绑定了不带标签的 secondary"仍显示「与 GT 比对」的错位。
    const QJsonObject dataObj = rootObj.value(QStringLiteral("data")).toObject();
    if (dataObj.value(QStringLiteral("has_gt")).isBool()) {
        hasGt = dataObj.value(QStringLiteral("has_gt")).toBool();
    }
    QVBoxLayout* conclusionBody = nullptr;
    m_contentLayout->addWidget(makeCard(QStringLiteral("结论"), m_content, conclusionBody));
    auto* badge = new QLabel(anyFail ? QStringLiteral("不合格") : (anyPass ? QStringLiteral("合格")
                                                                          : QStringLiteral("已出结果")),
                             m_content);
    badge->setObjectName(anyFail ? QStringLiteral("metricBadgeFail")
                                 : QStringLiteral("metricBadgePass"));
    conclusionBody->addWidget(badge);
    if (fallback) {
        auto* fbBadge = new QLabel(QStringLiteral("基线回退"), m_content);
        fbBadge->setObjectName(QStringLiteral("metricBadgeWarn"));
        fbBadge->setToolTip(fallbackReason);
        conclusionBody->addWidget(fbBadge);
        auto* fbNote = new QLabel(
            fallbackReason.isEmpty()
                ? QStringLiteral("深度学习模型/后端不可用，当前结果为确定性基线兜底")
                : QStringLiteral("模型/后端不可用，当前为确定性基线兜底：") + fallbackReason,
            m_content);
        fbNote->setObjectName(QStringLiteral("metricWarnNote"));
        fbNote->setWordWrap(true);
        fbNote->setToolTip(fallbackReason);
        conclusionBody->addWidget(fbNote);
    }

    auto* conclusion = new QLabel(anyFail ? QStringLiteral("存在指标超差或超出阈值，请查看下方明细")
                                          : QStringLiteral("全部指标在阈值范围内"), m_content);
    conclusion->setWordWrap(true);
    conclusionBody->addWidget(conclusion);
    // 判据统计行：一眼看到"几项有判据、几项达标/超差、几项仅记录"（工业报告读法）。
    {
        auto* counts = new QLabel(
            QStringLiteral("判据 %1 · 达标 %2 · 超差 %3 · 仅记录 %4")
                .arg(passCount + failCount)
                .arg(passCount)
                .arg(failCount)
                .arg(neutralCount),
            m_content);
        counts->setObjectName(QStringLiteral("metricCounts"));
        counts->setWordWrap(true);
        counts->setStyleSheet(QStringLiteral("color:%1; font-size:%2;")
                                  .arg(ThemeTokens::instance().value(QStringLiteral("fg-2")),
                                       ThemeTokens::instance().value(QStringLiteral("text-xs"))));
        conclusionBody->addWidget(counts);
    }
    if (algoId == QStringLiteral("measure.dimensions")) {
        // UX-08：薄板/折弯件上 OBB 主轴会随点分布偏转，必须在面板说明两套口径，避免误读超差。
        auto* dimHint = new QLabel(
            QStringLiteral("口径说明：AABB 用于外廓尺寸判读，配置名义尺寸 nominal_* 与上下偏差 tol_plus/tol_minus 后"
                           "自动比对（偏差指标 aabb_*_dev，超差项标红、结论显示不合格）；OBB 随点云主轴定向，"
                           "薄板/折弯件易被主轴偏转放大，仅作姿态相关参考。"),
            m_content);
        dimHint->setObjectName(QStringLiteral("metricDimHint"));
        dimHint->setWordWrap(true);
        dimHint->setToolTip(QStringLiteral("AABB = 轴对齐包围盒（与外廓图纸尺寸口径一致）；OBB = PCA 主轴定向包围盒"));
        conclusionBody->addWidget(dimHint);
    }
    if (algoId == QStringLiteral("measure.primitive-seg")) {
        // UX-11：区分圆柱面中的"孔特征"（内孔/螺栓孔），与孔位尺寸测量联动核对。
        const int planes = dataObj.value(QStringLiteral("planes")).toInt();
        const int cyls = dataObj.value(QStringLiteral("cylinders")).toInt();
        const int holes = dataObj.value(QStringLiteral("holes")).toInt();
        const int spheres = dataObj.value(QStringLiteral("spheres")).toInt();
        QStringList radii;
        for (const QJsonValue& v : dataObj.value(QStringLiteral("hole_radii")).toArray())
            radii << QString::number(v.toDouble(), 'f', 2);
        QString text = QStringLiteral("孔特征：识别 %1 个圆柱面，其中 %2 个为孔/内孔特征")
                           .arg(cyls).arg(holes);
        if (!radii.isEmpty())
            text += QStringLiteral("（孔半径 %1 mm）").arg(radii.join(QStringLiteral(" / ")));
        text += QStringLiteral("；平面 %1、球面 %2。圆柱标签为外圆柱/内孔统一编号，孔特征可与孔位尺寸"
                               "测量结果联动核对（孔径/孔位）。")
                    .arg(planes).arg(spheres);
        auto* primHint = new QLabel(text, m_content);
        primHint->setObjectName(QStringLiteral("metricPrimitiveHint"));
        primHint->setWordWrap(true);
        primHint->setToolTip(QStringLiteral("孔特征判定：圆柱轴线 ±(0.6R+2×阈值) 范围内侧有点且轴向外侧缺失"
                                            "（开口）→ 孔/内孔；外圆柱/凸圆角不算孔"));
        conclusionBody->addWidget(primHint);
    }

    auto* meta = new QLabel(QStringLiteral("算法 ") + algoId + QStringLiteral("  ·  ") +
                                backendText + QStringLiteral("  ·  ") +
                                (hasGt ? QStringLiteral("与 GT 比对") : QStringLiteral("无 GT，仅自评估")),
                            m_content);
    meta->setObjectName(QStringLiteral("emptyHint"));
    meta->setWordWrap(true);
    conclusionBody->addWidget(meta);

    // L2 指标层：320px 右栏的工业读数排版 —— 每个指标两行：
    //   主行：指标 key（含单位小字，左）           实测值（22px 等宽，右，只染数值）
    //   次行：判定图标（✓/✗/·）+「判据 ≥ 0.75 · 达标 / 仅记录」（12px 次要色）
    // 避免四列硬挤导致 key 截断成 3 个字母、数值与单位糊在一起。
    const ThemeTokens& tk = ThemeTokens::instance();
    const QString muted = tk.value(QStringLiteral("muted"));
    const QString cSuccess = tk.value(QStringLiteral("success"));
    const QString cDanger = tk.value(QStringLiteral("danger"));
    QVBoxLayout* metricBody = nullptr;
    m_contentLayout->addWidget(makeCard(QStringLiteral("指标明细"), m_content, metricBody));
    auto* rows = new QVBoxLayout;
    rows->setSpacing(8);
    const int iconSmall = Icons::size(QStringLiteral("icon-inline"));
    for (const auto& m : metrics.items()) {
        if (m.key == "elapsed_ms") continue;  // m.key 为 std::string
        const pcdv::TriState st = metrics.pass(m.key);
        const QString keyText = QString::fromStdString(m.key);
        const QString unitText = QString::fromStdString(m.unit);

        auto* grid = new QGridLayout;
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(8);
        grid->setVerticalSpacing(1);
        grid->setColumnStretch(0, 1);

        auto* label = new QLabel(unitText.isEmpty() ? keyText
                                                    : QStringLiteral("%1 (%2)").arg(keyText, unitText),
                                 m_content);
        label->setObjectName(QStringLiteral("formLabel"));
        label->setToolTip(unitText.isEmpty() ? keyText
                                             : QStringLiteral("%1 · 单位 %2").arg(keyText, unitText));
        label->setMinimumWidth(0);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

        const QString valueText = QString::number(m.value, 'g', 6);
        auto* value = makeMonoLabel(valueText,
                                    st == pcdv::TriState::False ? QStringLiteral("metricFail")
                                    : st == pcdv::TriState::True ? QStringLiteral("metricPass")
                                                                 : QStringLiteral("metricValue"),
                                    m_content);
        value->setToolTip(unitText.isEmpty() ? valueText
                                             : QStringLiteral("%1 %2").arg(valueText, unitText));
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

        QString iconName = QStringLiteral("circle-dot");
        QString colorTok = QStringLiteral("muted");
        QString verdictWord = QStringLiteral("仅记录");
        QString verdictHex = muted;
        if (st == pcdv::TriState::False) {
            iconName = QStringLiteral("circle-x");
            colorTok = QStringLiteral("danger");
            verdictWord = QStringLiteral("超差");
            verdictHex = cDanger;
        } else if (st == pcdv::TriState::True) {
            iconName = QStringLiteral("circle-check");
            colorTok = QStringLiteral("success");
            verdictWord = QStringLiteral("达标");
            verdictHex = cSuccess;
        }
        auto* sub = new QWidget(m_content);
        auto* subLay = new QHBoxLayout(sub);
        subLay->setContentsMargins(0, 0, 0, 0);
        subLay->setSpacing(4);
        auto* icon = new QLabel(sub);
        icon->setObjectName(QStringLiteral("metricVerdictIcon"));
        icon->setPixmap(Icons::get(iconName, iconSmall, colorTok).pixmap(iconSmall));
        icon->setFixedSize(iconSmall, iconSmall);
        auto* thr = new QLabel(sub);
        thr->setObjectName(QStringLiteral("metricThreshold"));
        const QString thrText = m.hasThreshold
                                    ? (m.higherIsBetter ? QStringLiteral("≥ ") : QStringLiteral("≤ ")) +
                                          QString::number(m.threshold, 'g', 5)
                                    : QStringLiteral("—");
        thr->setText(QStringLiteral("判据 %1 · %2").arg(thrText, verdictWord));
        thr->setToolTip(m.hasThreshold
                            ? QStringLiteral("判据：%1 %2（%3）")
                                  .arg(keyText, thrText,
                                       m.higherIsBetter ? QStringLiteral("越大越好，实测 ≥ 阈值判达标")
                                                        : QStringLiteral("越小越好，实测 ≤ 阈值判达标"))
                            : QStringLiteral("未声明阈值：仅记录，不参与判定"));
        thr->setStyleSheet(QStringLiteral("color:%1; font-size:11px;").arg(verdictHex));
        subLay->addWidget(icon);
        subLay->addWidget(thr, 1);

        grid->addWidget(label, 0, 0);
        grid->addWidget(value, 0, 1, Qt::AlignRight | Qt::AlignBottom);
        grid->addWidget(sub, 1, 0, 1, 2);
        rows->addLayout(grid);
    }
    metricBody->addLayout(rows);

    // 读数脚注：耗时 / 设备 / 来源（不进指标表，但仍要可见，便于写实验记录时照抄）。
    {
        QStringList foot;
        double elapsed = 0.0;
        bool hasElapsed = false;
        for (const QJsonValue& v : rootObj.value(QStringLiteral("metrics")).toArray()) {
            const QJsonObject mo = v.toObject();
            if (mo.value(QStringLiteral("key")).toString() == QStringLiteral("elapsed_ms")) {
                elapsed = mo.value(QStringLiteral("value")).toDouble();
                hasElapsed = true;
            }
        }
        if (hasElapsed) foot << QStringLiteral("耗时 %1 ms").arg(elapsed, 0, 'f', 0);
        const QJsonObject dev = rootObj.value(QStringLiteral("device")).toObject();
        if (!dev.isEmpty()) {
            QStringList d;
            const QString backend = dev.value(QStringLiteral("backend")).toString();
            const QString device = dev.value(QStringLiteral("device")).toString();
            if (!backend.isEmpty()) d << backend;
            if (!device.isEmpty()) d << device;
            if (!d.isEmpty()) foot << QStringLiteral("设备 ") + d.join(QLatin1Char('/'));
            const QString src = dev.value(QStringLiteral("source")).toString();
            if (!src.isEmpty()) foot << QStringLiteral("来源 ") + src;
        }
        if (!foot.isEmpty()) {
            auto* footer = new QLabel(foot.join(QStringLiteral(" · ")), m_content);
            footer->setObjectName(QStringLiteral("metricFoot"));
            footer->setWordWrap(true);
            footer->setToolTip(foot.join(QStringLiteral(" · ")));
            footer->setStyleSheet(QStringLiteral("color:%1; font-size:11px; padding-top:2px;").arg(muted));
            metricBody->addWidget(footer);
        }
    }
    m_contentLayout->addStretch(1);
}

}  // namespace pcdv::app
