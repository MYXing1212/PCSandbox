#include "SegmentationPanel.h"

#include "ThemeTokens.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSlider>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>

namespace pcdv::app {

namespace {

QLabel* makeSectionTitle(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setObjectName(QStringLiteral("sectionTitle"));
    return l;
}

QLabel* makeMuted(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    const ThemeTokens& t = ThemeTokens::instance();
    l->setProperty("segMuted", true);
    l->setStyleSheet(QStringLiteral("color:%1; font-size:12px;").arg(t.value(QStringLiteral("muted"))));
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->setMinimumWidth(0);
    l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    return l;
}

QIcon swatchIcon(int label) {
    uint8_t rgb[3] = {0, 0, 0};
    pcdv::seg::instanceColor(label, rgb);
    QPixmap pm(14, 14);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(255, 255, 255, 70), 1.0));
    p.setBrush(QColor(rgb[0], rgb[1], rgb[2]));
    p.drawRoundedRect(QRectF(1, 1, 12, 12), 2.5, 2.5);
    p.end();
    return QIcon(pm);
}

QString vecText(double x, double y) { return QStringLiteral("(%1, %2)").arg(qRound(x)).arg(qRound(y)); }

}  // namespace

SegmentationPanel::SegmentationPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("segmentationPanel"));
    setMinimumWidth(0);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    const ThemeTokens& t = ThemeTokens::instance();

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(8);

    // ---- 图像 ----
    root->addWidget(makeSectionTitle(QStringLiteral("图像"), this));
    m_imageInfo = makeMuted(QStringLiteral("尚未导入图像。点击「导入图像」选择 RGB/灰度图，或「导入深度+RGB」同时载入深度通道。"),
                            this);
    m_imageInfo->setObjectName(QStringLiteral("segImageInfo"));
    root->addWidget(m_imageInfo);

    auto* dispRow = new QHBoxLayout;
    dispRow->setSpacing(6);
    auto* dispLabel = new QLabel(QStringLiteral("显示通道"), this);
    dispLabel->setObjectName(QStringLiteral("formLabel"));
    dispLabel->setFixedWidth(64);
    m_displayCombo = new QComboBox(this);
    m_displayCombo->setObjectName(QStringLiteral("segDisplayCombo"));
    m_displayCombo->addItem(QStringLiteral("原图 RGB / 灰度"), 0);
    m_displayCombo->addItem(QStringLiteral("深度伪彩（Viridis）"), 1);
    m_displayCombo->addItem(QStringLiteral("深度灰度"), 2);
    m_displayCombo->setToolTip(QStringLiteral("显示通道：深度视图仅在导入深度+RGB 时可用；分割与导出始终使用原图"));
    m_displayCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_displayCombo->setEnabled(false);
    dispRow->addWidget(dispLabel);
    dispRow->addWidget(m_displayCombo, 1);
    root->addLayout(dispRow);
    connect(m_displayCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (m_updating) return;
        emit displayModeChanged(idx);
    });

    // ---- 提示与结果 ----
    root->addWidget(makeSectionTitle(QStringLiteral("提示与结果"), this));
    m_promptInfo = makeMuted(QStringLiteral("提示：尚未设置 — 在画布上点击目标或拖出矩形/圆形/套索"),
                             this);
    m_promptInfo->setObjectName(QStringLiteral("segPromptInfo"));
    root->addWidget(m_promptInfo);
    m_summary = makeMuted(QStringLiteral("尚无分割结果"), this);
    m_summary->setObjectName(QStringLiteral("segSummary"));
    root->addWidget(m_summary);

    // ---- 参数 ----
    root->addWidget(makeSectionTitle(QStringLiteral("分割参数"), this));
    m_findSimilar = new QCheckBox(QStringLiteral("同时查找相似物体"), this);
    m_findSimilar->setObjectName(QStringLiteral("segFindSimilarCheck"));
    m_findSimilar->setChecked(true);
    m_findSimilar->setToolTip(QStringLiteral("以主目标的颜色/深度/形状特征在全图搜索相似实例（可在「提示工具」中逐实例勾选显隐）"));
    root->addWidget(m_findSimilar);
    connect(m_findSimilar, &QCheckBox::toggled, this, [this](bool on) {
        if (m_updating) return;
        emit findSimilarChanged(on);
        emitOptionsDebounced();
    });

    const auto addSliderRow = [&](const QString& caption, const QString& objName, const QString& valueObjName,
                                  int lo, int hi, int value, const QString& tip, QLabel** valueOut) -> QSlider* {
        auto* row = new QHBoxLayout;
        row->setSpacing(6);
        auto* lab = new QLabel(caption, this);
        lab->setObjectName(QStringLiteral("formLabel"));
        lab->setFixedWidth(64);
        auto* slider = new QSlider(Qt::Horizontal, this);
        slider->setObjectName(objName);
        slider->setRange(lo, hi);
        slider->setValue(value);
        slider->setToolTip(tip);
        slider->setMinimumWidth(0);
        slider->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        auto* val = new QLabel(this);
        val->setObjectName(valueObjName);
        val->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        val->setFixedWidth(42);
        val->setStyleSheet(QStringLiteral("color:%1; font-size:12px;").arg(t.value(QStringLiteral("fg-2"))));
        row->addWidget(lab);
        row->addWidget(slider, 1);
        row->addWidget(val);
        root->addLayout(row);
        *valueOut = val;
        return slider;
    };

    m_simSlider = addSliderRow(QStringLiteral("相似阈值"), QStringLiteral("segSimilaritySlider"),
                               QStringLiteral("segSimilarityValue"), 50, 98, 78,
                               QStringLiteral("相似目标综合得分阈值（颜色直方图 + 深度 + 形状）；越高越严格"), &m_simValue);
    m_depthSlider = addSliderRow(QStringLiteral("深度权重"), QStringLiteral("segDepthWeightSlider"),
                                 QStringLiteral("segDepthWeightValue"), 0, 100, 65,
                                 QStringLiteral("深度通道权重（仅深度+RGB 生效）：0=仅颜色，越高越依赖深度区分同色物体"),
                                 &m_depthValue);
    m_areaSlider = addSliderRow(QStringLiteral("最小面积"), QStringLiteral("segMinAreaSlider"),
                                QStringLiteral("segMinAreaValue"), 2, 100, 12,
                                QStringLiteral("相似目标最小面积 / 主目标面积（百分比），低于该比例不视为相似目标"),
                                &m_areaValue);
    connect(m_simSlider, &QSlider::valueChanged, this, &SegmentationPanel::onSliderChanged);
    connect(m_depthSlider, &QSlider::valueChanged, this, &SegmentationPanel::onSliderChanged);
    connect(m_areaSlider, &QSlider::valueChanged, this, &SegmentationPanel::onSliderChanged);
    connect(m_simSlider, &QSlider::sliderReleased, this, &SegmentationPanel::optionsChanged);
    connect(m_depthSlider, &QSlider::sliderReleased, this, &SegmentationPanel::optionsChanged);
    connect(m_areaSlider, &QSlider::sliderReleased, this, &SegmentationPanel::optionsChanged);

    // ---- 实例列表 ----
    root->addWidget(makeSectionTitle(QStringLiteral("分割实例"), this));
    m_instanceSummary = makeMuted(QStringLiteral("尚无实例"), this);
    m_instanceSummary->setObjectName(QStringLiteral("segInstanceSummary"));
    root->addWidget(m_instanceSummary);

    m_table = new QTreeWidget(this);
    m_table->setObjectName(QStringLiteral("segInstanceTable"));
    m_table->setColumnCount(4);
    m_table->setHeaderLabels({QStringLiteral("实例"), QStringLiteral("面积"), QStringLiteral("相似"),
                              QStringLiteral("占比")});
    m_table->setRootIsDecorated(false);
    m_table->setUniformRowHeights(true);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setMinimumWidth(0);
    m_table->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_table->setTextElideMode(Qt::ElideRight);
    m_table->header()->setStretchLastSection(false);
    m_table->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_table->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_table->setVisible(false);
    root->addWidget(m_table);

    m_instanceEmpty = makeMuted(
        QStringLiteral("尚无分割结果 — 导入图像后点击目标（或拖出矩形/圆形/套索），选择主模型与辅助方法后执行分割。\n"
                       "实例列表支持：勾选切换视口显隐 · 选中行高亮该实例（其余压暗）。"),
        this);
    m_instanceEmpty->setObjectName(QStringLiteral("segInstanceEmpty"));
    m_instanceEmpty->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    root->addWidget(m_instanceEmpty);

    m_detail = makeMuted(QStringLiteral("选中实例行 → 画布高亮该实例（其余压暗），此处显示面积 / 包围盒 / 均值颜色 / 深度。"),
                         this);
    m_detail->setObjectName(QStringLiteral("segInstanceDetail"));
    root->addWidget(m_detail);

    root->addStretch(1);

    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(180);
    connect(m_debounce, &QTimer::timeout, this, [this]() {
        if (!m_updating) emit optionsChanged();
    });
    connect(m_table, &QTreeWidget::itemSelectionChanged, this, [this]() {
        if (m_updating) return;
        const auto items = m_table->selectedItems();
        const int label = items.isEmpty() ? 0 : items.first()->data(0, Qt::UserRole).toInt();
        m_selectedLabel = label;
        updateDetail(label);
        emit instanceSelected(label);
    });
    connect(m_table, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int col) {
        if (m_updating || col != 0 || !item) return;
        const int label = item->data(0, Qt::UserRole).toInt();
        const bool vis = item->checkState(0) == Qt::Checked;
        if (vis) m_hidden.remove(label);
        else m_hidden.insert(label);
        emit instanceVisibilityChanged(label, vis);
    });

    onSliderChanged();
}

void SegmentationPanel::onSliderChanged() {
    const double sim = m_simSlider->value() / 100.0;
    const double dw = m_depthSlider->value() / 100.0;
    const double minArea = m_areaSlider->value() / 100.0;
    m_simValue->setText(QString::number(sim, 'f', 2));
    m_depthValue->setText(m_hasDepth ? QString::number(dw, 'f', 2) : QStringLiteral("—"));
    m_areaValue->setText(QStringLiteral("%1%").arg(m_areaSlider->value()));
    if (!m_updating) emitOptionsDebounced();
}

void SegmentationPanel::emitOptionsDebounced() {
    if (m_debounce) m_debounce->start();
}

void SegmentationPanel::setImageInfo(const QString& text, bool hasDepth) {
    m_imageInfo->setText(text);
    m_hasDepth = hasDepth;
    if (!hasDepth) {
        const QSignalBlocker b(m_displayCombo);
        m_displayCombo->setCurrentIndex(0);
    }
    m_displayCombo->setEnabled(hasDepth);
    m_displayCombo->setToolTip(hasDepth ? QStringLiteral("显示通道：原图 / 深度伪彩 / 深度灰度（分割始终使用原图与深度通道）")
                                        : QStringLiteral("未载入深度通道 — 仅可显示原图"));
    m_depthSlider->setEnabled(hasDepth);
    m_depthSlider->setToolTip(hasDepth ? QStringLiteral("深度通道权重（0=仅颜色，1=深度主导）")
                                       : QStringLiteral("未载入深度通道（导入深度+RGB 后可用）"));
    // 程序性刷新（导入图像/切换深度可用性）不应触发票据防抖导致的无谓重算
    const bool prevUpdating = m_updating;
    m_updating = true;
    onSliderChanged();
    m_updating = prevUpdating;
    if (m_displayCombo->currentIndex() != 0)
        emit displayModeChanged(m_displayCombo->currentIndex());
}

void SegmentationPanel::setPromptInfo(const QString& text) {
    m_promptInfo->setText(text);
}

void SegmentationPanel::setResult(const pcdv::seg::SegResult& result, bool valid, const QString& summaryText) {
    m_updating = true;
    m_result = result;
    m_hasResult = valid && result.ok && !result.instances.empty();
    m_hidden.clear();
    m_selectedLabel = 0;
    m_summary->setText(summaryText.isEmpty() ? QStringLiteral("尚无分割结果") : summaryText);
    refreshRows();
    m_updating = false;
    m_detail->setText(QStringLiteral("选中实例行 → 画布高亮该实例（其余压暗），此处显示面积 / 包围盒 / 均值颜色 / 深度。"));
}

void SegmentationPanel::refreshRows() {
    const QSignalBlocker block(m_table);
    m_table->clear();
    if (!m_hasResult) {
        m_table->setVisible(false);
        m_instanceEmpty->setVisible(true);
        m_instanceSummary->setText(QStringLiteral("尚无实例"));
        return;
    }
    m_table->setVisible(true);
    m_instanceEmpty->setVisible(false);
    int primary = 0, similar = 0;
    for (const auto& inst : m_result.instances) {
        auto* item = new QTreeWidgetItem;
        item->setData(0, Qt::UserRole, inst.label);
        QString col0 = inst.primary ? QStringLiteral("%1 主目标").arg(inst.label)
                                    : QStringLiteral("%1 相似").arg(inst.label);
        item->setText(0, col0);
        item->setIcon(0, swatchIcon(inst.label));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(0, Qt::Checked);
        item->setText(1, QStringLiteral("%1").arg(inst.area));
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        item->setText(2, inst.primary ? QStringLiteral("—") : QString::number(inst.similarity, 'f', 2));
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setText(3, QStringLiteral("%1%").arg(inst.areaRatio * 100.0, 0, 'f', 1));
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        QColor warn(ThemeTokens::instance().value(QStringLiteral("warn")));
        QColor fg(ThemeTokens::instance().value(QStringLiteral("fg")));
        for (int c = 0; c < 4; ++c) item->setForeground(c, fg);
        if (!inst.primary) {
            const double thr = options().similarityThreshold;
            if (inst.similarity < thr + 0.04) {
                item->setForeground(2, warn);
            }
        }
        // 颜色色块用于画布徽标同色对应
        item->setToolTip(0, QStringLiteral("标签 #%1 · bbox (%2,%3) %4×%5 · 均值 RGB (%6,%7,%8)")
                                .arg(inst.label).arg(inst.bx).arg(inst.by).arg(inst.bw).arg(inst.bh)
                                .arg(qRound(inst.meanRgb[0])).arg(qRound(inst.meanRgb[1])).arg(qRound(inst.meanRgb[2])));
        m_table->addTopLevelItem(item);
        if (inst.primary) ++primary;
        else ++similar;
    }
    m_instanceSummary->setText(QStringLiteral("共 %1 个实例（主目标 %2 · 相似 %3）— 勾选显隐 · 选中行高亮")
                                   .arg(m_result.instances.size()).arg(primary).arg(similar));
    // 表格高度随行数（最多 8 行，其余滚动）
    const int rows = std::min<int>(m_result.instances.size(), 8);
    m_table->setFixedHeight(34 + rows * 28 + 8);
}

void SegmentationPanel::updateDetail(int label) {
    const pcdv::seg::SegInstance* inst = (m_hasResult && label > 0) ? m_result.find(label) : nullptr;
    if (!inst) {
        m_detail->setText(QStringLiteral("选中实例行 → 画布高亮该实例（其余压暗），此处显示面积 / 包围盒 / 均值颜色 / 深度。"));
        return;
    }
    QString s = QStringLiteral("实例 #%1 · %2 · 面积 %3 px（%4%）· bbox (%5,%6) %7×%8 · 均值 RGB (%9,%10,%11)")
                    .arg(inst->label)
                    .arg(inst->primary ? QStringLiteral("主目标")
                                       : QStringLiteral("相似 %1").arg(inst->similarity, 0, 'f', 2))
                    .arg(inst->area)
                    .arg(inst->areaRatio * 100.0, 0, 'f', 2)
                    .arg(inst->bx)
                    .arg(inst->by)
                    .arg(inst->bw)
                    .arg(inst->bh)
                    .arg(qRound(inst->meanRgb[0]))
                    .arg(qRound(inst->meanRgb[1]))
                    .arg(qRound(inst->meanRgb[2]));
    if (inst->hasDepth) s += QStringLiteral(" · 深度 %1 mm").arg(inst->meanDepth, 0, 'f', 1);
    m_detail->setText(s);
}

void SegmentationPanel::selectRow(int row) {
    if (row < 0 || row >= m_table->topLevelItemCount()) {
        const QSignalBlocker block(m_table);
        m_table->clearSelection();
        m_selectedLabel = 0;
        updateDetail(0);
        emit instanceSelected(0);
        return;
    }
    QTreeWidgetItem* item = m_table->topLevelItem(row);
    const int label = item->data(0, Qt::UserRole).toInt();
    {
        const QSignalBlocker block(m_table);
        m_table->clearSelection();
        m_table->setCurrentItem(item);
        item->setSelected(true);
    }
    m_selectedLabel = label;
    updateDetail(label);
    emit instanceSelected(label);
}

void SegmentationPanel::setSelectedLabel(int label) {
    const QSignalBlocker block(m_table);
    m_selectedLabel = label;
    m_table->clearSelection();
    for (int r = 0; r < m_table->topLevelItemCount(); ++r) {
        QTreeWidgetItem* it = m_table->topLevelItem(r);
        if (it->data(0, Qt::UserRole).toInt() == label) {
            m_table->setCurrentItem(it);
            it->setSelected(true);
            m_table->scrollToItem(it);
            break;
        }
    }
    updateDetail(label);
}

void SegmentationPanel::setFindSimilar(bool on) {
    const QSignalBlocker block(m_findSimilar);
    m_findSimilar->setChecked(on);
}

void SegmentationPanel::applyOptionsToWidgets(const SegPanelOptions& opt) {
    m_updating = true;
    const QSignalBlocker b1(m_simSlider), b2(m_depthSlider), b3(m_areaSlider), b4(m_findSimilar);
    m_simSlider->setValue(static_cast<int>(std::lround(opt.similarityThreshold * 100.0)));
    m_depthSlider->setValue(static_cast<int>(std::lround(opt.depthWeight * 100.0)));
    m_areaSlider->setValue(static_cast<int>(std::lround(opt.minAreaRatio * 100.0)));
    m_findSimilar->setChecked(opt.findSimilar);
    m_updating = false;
    onSliderChanged();
}

void SegmentationPanel::setOptions(const SegPanelOptions& opt) {
    applyOptionsToWidgets(opt);
}

void SegmentationPanel::setDisplayMode(int mode) {
    const QSignalBlocker b(m_displayCombo);
    if (mode >= 0 && mode < m_displayCombo->count()) m_displayCombo->setCurrentIndex(mode);
}

void SegmentationPanel::setSettingsEnabled(bool enabled) {
    m_findSimilar->setEnabled(enabled);
    m_simSlider->setEnabled(enabled);
    m_areaSlider->setEnabled(enabled);
    m_depthSlider->setEnabled(enabled && m_hasDepth);
}

SegPanelOptions SegmentationPanel::options() const {
    SegPanelOptions o;
    o.findSimilar = m_findSimilar->isChecked();
    o.similarityThreshold = m_simSlider->value() / 100.0;
    o.depthWeight = m_depthSlider->value() / 100.0;
    o.minAreaRatio = m_areaSlider->value() / 100.0;
    return o;
}

int SegmentationPanel::displayMode() const { return m_displayCombo->currentIndex(); }
QString SegmentationPanel::imageInfoText() const { return m_imageInfo->text(); }
QString SegmentationPanel::promptText() const { return m_promptInfo->text(); }
QString SegmentationPanel::summaryText() const { return m_summary->text(); }
QString SegmentationPanel::instanceSummaryText() const { return m_instanceSummary->text(); }
QString SegmentationPanel::detailText() const { return m_detail->text(); }
int SegmentationPanel::rowCount() const { return m_table->topLevelItemCount(); }
int SegmentationPanel::rowLabel(int row) const {
    if (row < 0 || row >= m_table->topLevelItemCount()) return 0;
    return m_table->topLevelItem(row)->data(0, Qt::UserRole).toInt();
}
bool SegmentationPanel::rowVisibleChecked(int row) const {
    if (row < 0 || row >= m_table->topLevelItemCount()) return false;
    return m_table->topLevelItem(row)->checkState(0) == Qt::Checked;
}
QString SegmentationPanel::rowText(int row, int column) const {
    if (row < 0 || row >= m_table->topLevelItemCount() || column < 0 || column > 3) return QString();
    return m_table->topLevelItem(row)->text(column);
}
QString SegmentationPanel::emptyText() const { return m_instanceEmpty->text(); }
int SegmentationPanel::selectedRow() const {
    for (int r = 0; r < m_table->topLevelItemCount(); ++r)
        if (m_table->topLevelItem(r)->isSelected()) return r;
    return -1;
}

}  // namespace pcdv::app
