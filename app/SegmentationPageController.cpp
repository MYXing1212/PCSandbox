#include "SegmentationPageController.h"

#include "../common/Log.h"
#include "../inference/SegOnnxRunner.h"
#include "../io/ImageIO.h"
#include "../io/SegmentationIO.h"
#include "RibbonSetup.h"
#include "StatusBarWidget.h"

#include <QAction>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QStringList>

namespace pcdv::app {

namespace {

pcdv::seg::SegMainModel modelFromIdStr(const QString& id) {
    if (id == QLatin1String("prompt_unet")) return pcdv::seg::SegMainModel::PromptUnet;
    if (id == QLatin1String("prompt_aspp")) return pcdv::seg::SegMainModel::PromptAspp;
    if (id == QLatin1String("saliency_net")) return pcdv::seg::SegMainModel::SaliencyNet;
    if (id == QLatin1String("classic_regiongrow")) return pcdv::seg::SegMainModel::ClassicRegionGrow;
    if (id == QLatin1String("classic_watershed")) return pcdv::seg::SegMainModel::ClassicWatershed;
    if (id == QLatin1String("classic_graphcut")) return pcdv::seg::SegMainModel::ClassicGraphCut;
    if (id == QLatin1String("slimsam")) return pcdv::seg::SegMainModel::SlimSam;
    if (id == QLatin1String("mobilesam")) return pcdv::seg::SegMainModel::MobileSam;
    if (id == QLatin1String("sam2_tiny")) return pcdv::seg::SegMainModel::Sam2Tiny;
    if (id == QLatin1String("dinov3_proto")) return pcdv::seg::SegMainModel::DinoV3Proto;
    if (id == QLatin1String("picosam3")) return pcdv::seg::SegMainModel::PicoSam3;
    return pcdv::seg::SegMainModel::ClassicGraphCut;
}

pcdv::seg::SegAssist assistFromIdStr(const QString& id) {
    if (id == QLatin1String("none")) return pcdv::seg::SegAssist::None;
    if (id == QLatin1String("regiongrow")) return pcdv::seg::SegAssist::RegionGrow;
    if (id == QLatin1String("watershed")) return pcdv::seg::SegAssist::Watershed;
    if (id == QLatin1String("graphcut")) return pcdv::seg::SegAssist::GraphCut;
    if (id == QLatin1String("deeprefine")) return pcdv::seg::SegAssist::DeepRefine;
    return pcdv::seg::SegAssist::GuidedFilter;
}

QString toolName(SegTool t) {
    switch (t) {
        case SegTool::Point: return QStringLiteral("点提示");
        case SegTool::Rect: return QStringLiteral("矩形提示");
        case SegTool::Circle: return QStringLiteral("圆形提示");
        case SegTool::Lasso: return QStringLiteral("套索提示");
    }
    return QStringLiteral("点提示");
}

QString fmtCount(int v) { return QLocale(QLocale::C).toString(v); }

}  // namespace

SegmentationPageController::SegmentationPageController(RibbonSetup* ribbon, SegCanvasWidget* canvas,
                                                       SegmentationPanel* panel, StatusBarWidget* status,
                                                       QObject* parent)
    : QObject(parent), m_ribbon(ribbon), m_canvas(canvas), m_panel(panel), m_status(status) {
    populateCombos();

    // 动作 → 槽
    const auto act = [this](const char* key) -> QAction* {
        return m_ribbon ? m_ribbon->action(QString::fromLatin1(key)) : nullptr;
    };
    if (QAction* a = act("seg.importImage")) connect(a, &QAction::triggered, this, &SegmentationPageController::chooseAndImportImage);
    if (QAction* a = act("seg.importDepth")) connect(a, &QAction::triggered, this, &SegmentationPageController::chooseAndImportDepthRgb);
    if (QAction* a = act("seg.sample")) connect(a, &QAction::triggered, this, [this]() { importNextSample(); });
    if (QAction* a = act("seg.run")) connect(a, &QAction::triggered, this, [this]() {
        runSegmentation();
        if (m_result.ok) {
            emit toastMessage(QStringLiteral("分割完成：%1 个实例（相似 %2）· %3 ms")
                                  .arg(m_result.instances.size())
                                  .arg(m_result.similarCount())
                                  .arg(m_result.elapsedMs));
        }
    });
    if (QAction* a = act("seg.clearPrompt")) connect(a, &QAction::triggered, this, [this]() {
        clearPrompts();
        emit statusMessage(QStringLiteral("已清除提示与分割结果"));
    });
    if (QAction* a = act("seg.clearResult")) connect(a, &QAction::triggered, this, [this]() {
        if (!m_result.ok) {
            emit statusMessage(QStringLiteral("当前没有可清除的分割结果"));
            return;
        }
        clearResult();
        const QString msg = QStringLiteral("已清除分割结果（提示保留，可重新执行分割）");
        emit statusMessage(msg);
        emit toastMessage(msg);
    });
    if (QAction* a = act("seg.export")) connect(a, &QAction::triggered, this, [this]() { exportPackage(); });
    if (QAction* a = act("seg.exportMask")) connect(a, &QAction::triggered, this, [this]() { exportMask(); });
    if (QAction* a = act("seg.exportOverlay")) connect(a, &QAction::triggered, this, [this]() { exportOverlay(); });
    if (QAction* a = act("seg.showOverlay")) {
        a->setChecked(true);
        connect(a, &QAction::toggled, this, [this](bool on) { setShowOverlay(on); });
    }
    if (QAction* a = act("seg.findSimilar")) {
        a->setChecked(m_findSimilar);
        connect(a, &QAction::toggled, this, [this](bool on) {
            if (m_populating) return;
            setFindSimilar(on);
        });
    }
    if (QAction* a = act("seg.tool.point")) connect(a, &QAction::triggered, this, [this]() { setTool(SegTool::Point); });
    if (QAction* a = act("seg.tool.rect")) connect(a, &QAction::triggered, this, [this]() { setTool(SegTool::Rect); });
    if (QAction* a = act("seg.tool.circle")) connect(a, &QAction::triggered, this, [this]() { setTool(SegTool::Circle); });
    if (QAction* a = act("seg.tool.lasso")) connect(a, &QAction::triggered, this, [this]() { setTool(SegTool::Lasso); });

    // 面板 ↔ 控制器
    if (m_panel) {
        m_panel->setOptions({m_findSimilar, 0.78, 0.65, 0.12});
        connect(m_panel, &SegmentationPanel::optionsChanged, this, &SegmentationPageController::onPanelOptionsChanged);
        connect(m_panel, &SegmentationPanel::findSimilarChanged, this, [this](bool on) {
            if (m_populating) return;
            setFindSimilar(on);
        });
        connect(m_panel, &SegmentationPanel::instanceSelected, this, &SegmentationPageController::onPanelInstanceSelected);
        connect(m_panel, &SegmentationPanel::instanceVisibilityChanged, this,
                &SegmentationPageController::onPanelVisibilityChanged);
        connect(m_panel, &SegmentationPanel::displayModeChanged, this,
                &SegmentationPageController::onPanelDisplayModeChanged);
    }
    // 画布手势
    if (m_canvas) {
        m_canvas->setTool(m_tool);
        connect(m_canvas, &SegCanvasWidget::pointRequested, this, &SegmentationPageController::addPointPrompt);
        connect(m_canvas, &SegCanvasWidget::regionRequested, this, &SegmentationPageController::addRegionPrompt);
    }
    syncToolActions();
    updatePromptPanel();
}

// ---------------------------------------------------------------- 下拉项

void SegmentationPageController::populateCombos() {
    if (!m_ribbon) return;
    m_populating = true;
    if (QComboBox* modelCombo = m_ribbon->segModelCombo()) {
        modelCombo->clear();
        auto* model = qobject_cast<QStandardItemModel*>(modelCombo->model());
        auto& runner = pcdv::seg::SegOnnxRunner::instance();
        const auto entries = runner.models();
        const auto addItem = [&](const QString& text, const QString& id, const QString& tip, bool enabled) {
            modelCombo->addItem(text, id);
            const int row = modelCombo->count() - 1;
            modelCombo->setItemData(row, tip, Qt::ToolTipRole);
            if (!enabled) {
                if (model && model->item(row)) model->item(row)->setEnabled(false);
            }
        };
        // 按注册表顺序列出：自训 DL（prompt/saliency）→ 开源 SOTA（SAM 家族 / DINOv3 / PicoSAM3）→ 传统
        const auto addDlGroup = [&](bool sota) {
            for (const auto& e : entries) {
                if (e.kind == "refiner") continue;
                const bool isSota =
                    e.kind == "sam1" || e.kind == "sam2" || e.kind == "dino_proto" || e.kind == "pico";
                if (isSota != sota) continue;
                QString label = QString::fromStdString(e.displayName);
                QString tip = QString::fromStdString(e.description);
                if (!e.origin.empty()) tip += QStringLiteral("\n来源：") + QString::fromStdString(e.origin);
                if (!e.license.empty()) tip += QStringLiteral("\n许可：") + QString::fromStdString(e.license);
                std::string why;
                const bool ok = runner.filesReady(e.id, &why);
                if (!ok) {
                    label += QStringLiteral("（未就绪）");
                    tip = QStringLiteral("模型不可用：") + QString::fromStdString(why) + QStringLiteral("\n") + tip;
                }
                addItem(label, QString::fromStdString(e.id), tip, ok);
            }
        };
        addDlGroup(false);
        modelCombo->insertSeparator(modelCombo->count());
        addDlGroup(true);
        modelCombo->insertSeparator(modelCombo->count());
        addItem(QStringLiteral("图割 GraphCut（传统）"), QStringLiteral("classic_graphcut"),
                QStringLiteral("Lab+深度直方图数据项 + 对比度敏感平滑项的图割（GrabCut 式），种子来自点/区域提示"), true);
        addItem(QStringLiteral("区域生长 RegionGrow（传统）"), QStringLiteral("classic_regiongrow"),
                QStringLiteral("种子优先队列区域生长：前景/背景似然比 + 种子颜色邻近奖励，邻域连通扩张"), true);
        addItem(QStringLiteral("分水岭 Watershed（传统）"), QStringLiteral("classic_watershed"),
                QStringLiteral("梯度图上的标记控制分水岭（Meyer）：前景/背景标记竞争，沿强梯度脊线分界"), true);
        // 默认主模型：PromptASPP（区域提示/点提示都较稳）；不可用则回退 PromptUNet → 图割
        int defaultIdx = -1;
        for (const char* pref : {"prompt_aspp", "prompt_unet"}) {
            const int idx = modelCombo->findData(QString::fromLatin1(pref));
            if (idx >= 0 && (!model || !model->item(idx) || model->item(idx)->isEnabled())) {
                defaultIdx = idx;
                break;
            }
        }
        if (defaultIdx < 0) defaultIdx = modelCombo->findData(QStringLiteral("classic_graphcut"));
        if (defaultIdx >= 0) modelCombo->setCurrentIndex(defaultIdx);
    }
    if (QComboBox* assistCombo = m_ribbon->segAssistCombo()) {
        assistCombo->clear();
        const QStringList ids{QStringLiteral("none"), QStringLiteral("guided"), QStringLiteral("regiongrow"),
                              QStringLiteral("watershed"), QStringLiteral("graphcut"), QStringLiteral("deeprefine")};
        const QStringList labels{QStringLiteral("无后处理"), QStringLiteral("引导滤波细化"),
                                 QStringLiteral("区域生长精修"), QStringLiteral("分水岭修边"),
                                 QStringLiteral("图割融合"), QStringLiteral("DeepRefine 细化")};
        const QStringList tips{
            QStringLiteral("不做后处理：主模型工作分辨率掩膜直接最近邻放大到全分辨率"),
            QStringLiteral("全分辨率引导滤波（灰度引导）细化边界，保留边缘；经典默认后处理"),
            QStringLiteral("在粗掩膜边界带内用前景/背景似然比重新区域生长，修补缺口/毛刺"),
            QStringLiteral("在边界带内按颜色/深度梯度做分水岭修边（DL 概率作为标记时更稳）"),
            QStringLiteral("把主模型结果（DL 概率图或经典掩膜）作为一元先验并入图割，与颜色模型/平滑项联合优化"),
            QStringLiteral("用 DeepRefine ONNX 网络对全分辨率掩膜做边缘贴合细化（IRGB+粗掩膜+深度 → 细化概率）"),
        };
        auto& runner = pcdv::seg::SegOnnxRunner::instance();
        auto* model = qobject_cast<QStandardItemModel*>(assistCombo->model());
        std::string why;
        const bool deepOk = runner.available("boundary_refiner", &why);
        for (int i = 0; i < ids.size(); ++i) {
            bool enabled = true;
            QString label = labels.at(i);
            QString tip = tips.at(i);
            if (ids.at(i) == QLatin1String("deeprefine") && !deepOk) {
                enabled = false;
                label += QStringLiteral("（未就绪）");
                tip = QStringLiteral("模型不可用：") + QString::fromStdString(why);
            }
            assistCombo->addItem(label, ids.at(i));
            const int row = assistCombo->count() - 1;
            assistCombo->setItemData(row, tip, Qt::ToolTipRole);
            if (!enabled && model && model->item(row)) model->item(row)->setEnabled(false);
        }
        const int def = assistCombo->findData(QStringLiteral("graphcut"));
        assistCombo->setCurrentIndex(def >= 0 ? def : 0);
        assistCombo->setToolTip(QStringLiteral("传统方法辅助/后处理（可与任一深度学习或传统主模型组合）"));
    }
    m_populating = false;
    if (QComboBox* modelCombo = m_ribbon->segModelCombo())
        connect(modelCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                &SegmentationPageController::onModelComboChanged, Qt::UniqueConnection);
    if (QComboBox* assistCombo = m_ribbon->segAssistCombo())
        connect(assistCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                &SegmentationPageController::onAssistComboChanged, Qt::UniqueConnection);
}

pcdv::seg::SegMainModel SegmentationPageController::selectedModel() const {
    QComboBox* combo = m_ribbon ? m_ribbon->segModelCombo() : nullptr;
    if (!combo) return pcdv::seg::SegMainModel::ClassicGraphCut;
    return modelFromIdStr(combo->currentData(Qt::UserRole).toString());
}

pcdv::seg::SegAssist SegmentationPageController::selectedAssist() const {
    QComboBox* combo = m_ribbon ? m_ribbon->segAssistCombo() : nullptr;
    if (!combo) return pcdv::seg::SegAssist::GuidedFilter;
    return assistFromIdStr(combo->currentData(Qt::UserRole).toString());
}

bool SegmentationPageController::selectModel(const QString& id) {
    QComboBox* combo = m_ribbon ? m_ribbon->segModelCombo() : nullptr;
    if (!combo) return false;
    const int idx = combo->findData(id);
    if (idx < 0) return false;
    {
        const QSignalBlocker block(combo);
        combo->setCurrentIndex(idx);
    }
    onModelComboChanged(idx);
    return true;
}

bool SegmentationPageController::selectAssist(const QString& id) {
    QComboBox* combo = m_ribbon ? m_ribbon->segAssistCombo() : nullptr;
    if (!combo) return false;
    const int idx = combo->findData(id);
    if (idx < 0) return false;
    {
        const QSignalBlocker block(combo);
        combo->setCurrentIndex(idx);
    }
    onAssistComboChanged(idx);
    return true;
}

void SegmentationPageController::onModelComboChanged(int idx) {
    if (m_populating || idx < 0) return;
    QComboBox* combo = m_ribbon ? m_ribbon->segModelCombo() : nullptr;
    if (!combo) return;
    const QString id = combo->currentData(Qt::UserRole).toString();
    const auto model = modelFromIdStr(id);
    emit statusMessage(QStringLiteral("主模型：%1（辅助：%2）")
                           .arg(QString::fromStdString(pcdv::seg::mainModelName(model)),
                                QString::fromStdString(pcdv::seg::assistName(selectedAssist()))));
    updatePromptPanel();
    if (model == pcdv::seg::SegMainModel::SaliencyNet && m_frame && m_prompts.empty()) {
        // SaliencyNet 支持无提示自动分割：切换即出结果
        runSegmentation();
        return;
    }
    autoRerun();
    emitState();
}

void SegmentationPageController::onAssistComboChanged(int idx) {
    if (m_populating || idx < 0) return;
    emit statusMessage(QStringLiteral("辅助方法：%1")
                           .arg(QString::fromStdString(pcdv::seg::assistName(selectedAssist()))));
    autoRerun();
    emitState();
}

// ---------------------------------------------------------------- 导入

QString SegmentationPageController::outRoot() const {
    return QDir::cleanPath(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("..")));
}

QString SegmentationPageController::samplesDir() const {
    const QStringList candidates{
        QStringLiteral("samples/seg"),
        QDir::cleanPath(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("../../samples/seg"))),
        QDir::cleanPath(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("../samples/seg"))),
    };
    for (const QString& c : candidates)
        if (QDir(c).exists()) return c;
    return QStringLiteral("samples/seg");
}

bool SegmentationPageController::importImageFile(const QString& path) {
    std::string err;
    pcdv::ImageFrame frame;
    if (!pcdv::readSegImage(path.toStdString(), frame, err)) {
        const QString msg = QStringLiteral("导入失败：") + QString::fromStdString(err);
        emit statusMessage(msg);
        emit toastMessage(msg);
        return false;
    }
    applyFrame(std::make_shared<pcdv::ImageFrame>(std::move(frame)));
    return true;
}

bool SegmentationPageController::importDepthRgbFiles(const QString& rgbPath, const QString& depthPath) {
    std::string err;
    pcdv::ImageFrame frame;
    if (!pcdv::readSegImageWithDepth(rgbPath.toStdString(), depthPath.toStdString(), frame, err)) {
        const QString msg = QStringLiteral("导入失败：") + QString::fromStdString(err);
        emit statusMessage(msg);
        emit toastMessage(msg);
        return false;
    }
    applyFrame(std::make_shared<pcdv::ImageFrame>(std::move(frame)));
    return true;
}

bool SegmentationPageController::loadSampleImage() {
    static const QStringList kSamples{QStringLiteral("panel_rgb.png"), QStringLiteral("panel_gray.png"),
                                      QStringLiteral("parts_rgb.png")};
    const QString dir = samplesDir();
    QString lastErr;
    for (int k = 0; k < static_cast<int>(kSamples.size()); ++k) {
        const int sampleCount = static_cast<int>(kSamples.size());
        const int idx = (m_sampleCursor + k) % sampleCount;
        const QString path = dir + QLatin1Char('/') + kSamples.at(idx);
        if (!QFileInfo::exists(path)) {
            lastErr = path;
            continue;
        }
        if (importImageFile(path)) {
            m_sampleCursor = (idx + 1) % sampleCount;
            return true;
        }
        return false;
    }
    emit statusMessage(QStringLiteral("示例图像不存在：") + lastErr +
                       QStringLiteral("（请运行 tools/synth/gen_seg_samples.py 生成）"));
    return false;
}

bool SegmentationPageController::importNextSample() { return loadSampleImage(); }

void SegmentationPageController::applyFrame(std::shared_ptr<pcdv::ImageFrame> frame) {
    m_frame = std::move(frame);
    m_prompts.clear();
    m_result = pcdv::seg::SegResult();
    m_selectedLabel = 0;
    if (m_canvas) {
        m_canvas->setFrame(m_frame);
        m_canvas->setPrompts(m_prompts);
        m_canvas->setDisplayMode(SegCanvasWidget::DisplayMode::Source);
        m_canvas->setShowOverlay(m_showOverlay);
        m_canvas->setTool(m_tool);
    }
    if (m_panel) {
        m_panel->setDisplayMode(0);
        m_panel->setResult(m_result, false, QString());
    }
    if (m_frame) {
        const QString name = QFileInfo(QString::fromStdString(m_frame->sourcePath)).fileName();
        const QLocale loc(QLocale::C);
        QString info = QStringLiteral("%1 · %2×%3 · %4 · %5bit")
                           .arg(name)
                           .arg(m_frame->width)
                           .arg(m_frame->height)
                           .arg(QString::fromStdString(m_frame->kindText()))
                           .arg(m_frame->sourceBitDepth);
        if (m_frame->hasDepth()) {
            const QString dname = QFileInfo(QString::fromStdString(m_frame->depthPath)).fileName();
            info += QStringLiteral("\n深度：%1 · %2bit · 有效 %3 / %4 px")
                        .arg(dname)
                        .arg(m_frame->depthBitDepth)
                        .arg(loc.toString(m_frame->validDepthCount))
                        .arg(loc.toString(m_frame->width * m_frame->height));
            if (m_frame->depthCalibrated) {
                const float lo = m_frame->depthValue(m_frame->depthMin);
                const float hi = m_frame->depthValue(m_frame->depthMax);
                info += QStringLiteral("\n标定：%1 ~ %2 mm（scale %3 / offset %4）")
                            .arg(lo, 0, 'f', 1)
                            .arg(hi, 0, 'f', 1)
                            .arg(m_frame->depthScale, 0, 'f', 4)
                            .arg(m_frame->depthOffset, 0, 'f', 1);
            } else {
                info += QStringLiteral("\n未标定（无 scale/offset sidecar .json）");
            }
        }
        if (m_panel) {
            m_panel->setImageInfo(info, m_frame->hasDepth());
            m_panel->setSettingsEnabled(true);
        }
        const QString okMsg = QStringLiteral("已导入图像：%1（%2×%3 · %4）")
                                  .arg(name)
                                  .arg(m_frame->width)
                                  .arg(m_frame->height)
                                  .arg(QString::fromStdString(m_frame->kindText()));
        emit statusMessage(okMsg);
        emit toastMessage(okMsg);
    }
    updatePromptPanel();
    emitState();
}

// ---------------------------------------------------------------- 提示与执行

void SegmentationPageController::updatePromptPanel() {
    if (!m_panel) return;
    const QString toolTxt = toolName(m_tool);
    const auto model = selectedModel();
    QString info = QStringLiteral("工具：%1").arg(toolTxt);
    if (model == pcdv::seg::SegMainModel::SaliencyNet)
        info += QStringLiteral(" · SaliencyNet 可无提示自动分割（点击目标可指定主目标）");
    else if (model == pcdv::seg::SegMainModel::DinoV3Proto)
        info += QStringLiteral(" · DINOv3-Proto 需点/区域提示（建议配「图割融合」）");
    else if (model == pcdv::seg::SegMainModel::PicoSam3)
        info += QStringLiteral(" · PicoSAM3 仅框提示（请用矩形/圆/套索框选目标；点提示为近似）");
    const int pos = m_prompts.positiveCount(), neg = m_prompts.negativeCount();
    if (m_prompts.region.kind != pcdv::seg::RegionKind::None) {
        info += QStringLiteral("\n提示：");
        QStringList parts;
        if (pos > 0) parts << QStringLiteral("前景点 %1").arg(pos);
        if (neg > 0) parts << QStringLiteral("背景点 %1").arg(neg);
        parts << QString::fromStdString(m_prompts.region.kindText());
        info += parts.join(QStringLiteral(" · "));
    } else if (pos > 0 || neg > 0) {
        info += QStringLiteral("\n提示：前景点 %1 · 背景点 %2").arg(pos).arg(neg);
    } else {
        info += m_prompts.empty() ? QStringLiteral("\n提示：尚未设置 — 点击目标或拖出矩形/圆形/套索")
                                  : QStringLiteral("\n提示：尚未设置");
    }
    m_panel->setPromptInfo(info);
}

void SegmentationPageController::addPointPrompt(const QPointF& imgPt, bool positive) {
    if (!m_frame) return;
    if (!positive && m_prompts.positiveCount() == 0 &&
        m_prompts.region.kind == pcdv::seg::RegionKind::None) {
        emit statusMessage(QStringLiteral("请先点击前景目标，再用 Shift+左键添加背景点（排除区域）"));
        return;
    }
    pcdv::seg::PromptPoint p;
    p.x = static_cast<float>(imgPt.x());
    p.y = static_cast<float>(imgPt.y());
    p.positive = positive;
    m_prompts.points.push_back(p);
    if (m_canvas) m_canvas->setPrompts(m_prompts);
    updatePromptPanel();
    autoRerun();
    emitState();
}

void SegmentationPageController::addRegionPrompt(const pcdv::seg::PromptRegion& region) {
    if (!m_frame || !region.valid()) return;
    m_prompts.clear();
    m_prompts.region = region;
    if (m_canvas) m_canvas->setPrompts(m_prompts);
    updatePromptPanel();
    autoRerun();
    emitState();
}

void SegmentationPageController::clearPrompts() {
    m_prompts.clear();
    if (m_canvas) {
        m_canvas->setPrompts(m_prompts);
    }
    m_result = pcdv::seg::SegResult();
    m_selectedLabel = 0;
    if (m_canvas) m_canvas->clearResult();
    if (m_panel) m_panel->setResult(m_result, false, QString());
    updatePromptPanel();
    emitState();
}

void SegmentationPageController::clearResult() {
    m_result = pcdv::seg::SegResult();
    m_selectedLabel = 0;
    if (m_canvas) m_canvas->clearResult();
    if (m_panel) m_panel->setResult(m_result, false, QString());
    emitState();
}

void SegmentationPageController::autoRerun() {
    if (!m_autoRun || !m_frame) return;
    if (m_prompts.empty() && selectedModel() != pcdv::seg::SegMainModel::SaliencyNet) return;
    runSegmentation();
}

pcdv::seg::SegOptions SegmentationPageController::currentOptions() const {
    pcdv::seg::SegOptions o;
    o.model = selectedModel();
    o.assist = selectedAssist();
    if (m_panel) {
        const SegPanelOptions po = m_panel->options();
        o.findSimilar = po.findSimilar;
        o.similarityThreshold = po.similarityThreshold;
        o.depthWeight = po.depthWeight;
        o.minAreaRatio = po.minAreaRatio;
    } else {
        o.findSimilar = m_findSimilar;
    }
    o.refineBoundary = true;
    return o;
}

QString SegmentationPageController::summaryTextFor(const pcdv::seg::SegResult& r) const {
    if (!r.ok) return QStringLiteral("分割失败：") + QString::fromStdString(r.error);
    const auto* p = r.primary();
    QString s = QStringLiteral("%1 + %2 · 实例 %3（主目标 1 · 相似 %4）· 主目标占比 %5% · 耗时 %6 ms")
                    .arg(QString::fromStdString(pcdv::seg::mainModelName(r.options.model)),
                         QString::fromStdString(pcdv::seg::assistName(r.options.assist)))
                    .arg(r.instances.size())
                    .arg(r.similarCount())
                    .arg(p ? p->areaRatio * 100.0 : 0.0, 0, 'f', 2)
                    .arg(r.elapsedMs);
    if (r.usedDepth) s += QStringLiteral(" · 深度加权");
    if (r.autoSegmented) s += QStringLiteral(" · 自动分割");
    if (r.dlUsed) s += QStringLiteral(" · DL");
    if (!r.note.empty()) s += QStringLiteral("\n提示：") + QString::fromStdString(r.note);
    return s;
}

void SegmentationPageController::runSegmentation() {
    if (!m_frame || !m_frame->valid()) {
        emit statusMessage(QStringLiteral("请先导入图像（RGB / 灰度，或 深度+RGB 多通道图像）"));
        return;
    }
    const pcdv::seg::SegOptions opt = currentOptions();
    if (m_prompts.empty() && opt.model != pcdv::seg::SegMainModel::SaliencyNet) {
        emit statusMessage(QStringLiteral("尚无提示：请在图像上点击目标，或拖出矩形/圆形/套索区域"));
        return;
    }
    pcdv::seg::SegResult r = pcdv::seg::segmentImage(*m_frame, m_prompts, opt, &pcdv::seg::SegOnnxRunner::instance());
    m_result = r;
    m_selectedLabel = 0;
    if (!r.ok) {
        if (m_canvas) m_canvas->clearResult();
        if (m_panel) m_panel->setResult(r, false, summaryTextFor(r));
        const QString failMsg = QStringLiteral("分割失败：") + QString::fromStdString(r.error);
        emit statusMessage(failMsg);
        emit toastMessage(failMsg);
        emitState();
        return;
    }
    if (m_canvas) {
        m_canvas->setResult(r, true);
        m_canvas->setSelectedLabel(0);
        m_canvas->setHiddenLabels({});
    }
    if (m_panel) {
        m_panel->setResult(r, true, summaryTextFor(r));
        m_panel->setSelectedLabel(0);
    }
    QString msg = QStringLiteral("分割完成：%1 个实例（主目标 + %2 相似）· %3 + %4 · %5 ms")
                      .arg(r.instances.size())
                      .arg(r.similarCount())
                      .arg(QString::fromStdString(pcdv::seg::mainModelName(opt.model)),
                           QString::fromStdString(pcdv::seg::assistName(opt.assist)))
                      .arg(r.elapsedMs);
    if (!r.note.empty()) msg += QStringLiteral(" · ") + QString::fromStdString(r.note);
    emit statusMessage(msg);
    emitState();
}

void SegmentationPageController::setTool(SegTool tool) {
    m_tool = tool;
    if (m_canvas) m_canvas->setTool(tool);
    syncToolActions();
    updatePromptPanel();
    emit statusMessage(QStringLiteral("提示工具：%1").arg(toolName(tool)));
    emitState();
}

void SegmentationPageController::syncToolActions() {
    if (!m_ribbon) return;
    const QPair<SegTool, const char*> map[] = {
        {SegTool::Point, "seg.tool.point"}, {SegTool::Rect, "seg.tool.rect"},
        {SegTool::Circle, "seg.tool.circle"}, {SegTool::Lasso, "seg.tool.lasso"}};
    for (const auto& pr : map) {
        if (QAction* a = m_ribbon->action(QString::fromLatin1(pr.second))) {
            const QSignalBlocker block(a);
            a->setChecked(pr.first == m_tool);
        }
    }
}

void SegmentationPageController::setFindSimilar(bool on) {
    m_findSimilar = on;
    m_populating = true;
    if (m_panel) m_panel->setFindSimilar(on);
    if (QAction* a = m_ribbon ? m_ribbon->action(QStringLiteral("seg.findSimilar")) : nullptr) {
        const QSignalBlocker block(a);
        a->setChecked(on);
    }
    m_populating = false;
    emit statusMessage(QStringLiteral("相似物体搜索：%1").arg(on ? QStringLiteral("开") : QStringLiteral("关")));
    autoRerun();
    emitState();
}

void SegmentationPageController::setShowOverlay(bool on) {
    m_showOverlay = on;
    if (m_canvas) m_canvas->setShowOverlay(on);
    if (QAction* a = m_ribbon ? m_ribbon->action(QStringLiteral("seg.showOverlay")) : nullptr) {
        const QSignalBlocker block(a);
        a->setChecked(on);
    }
    emit statusMessage(QStringLiteral("分割叠加显示：%1").arg(on ? QStringLiteral("开") : QStringLiteral("关")));
    emitState();
}

void SegmentationPageController::setSelectedLabel(int label) {
    m_selectedLabel = label;
    if (m_canvas) m_canvas->setSelectedLabel(label);
    if (m_panel) m_panel->setSelectedLabel(label);
    if (label > 0) {
        const auto* inst = m_result.find(label);
        if (inst) {
            emit statusMessage(QStringLiteral("已选中实例 #%1（%2 · 面积 %3 px）— 其余实例压暗")
                                   .arg(label)
                                   .arg(inst->primary ? QStringLiteral("主目标") : QStringLiteral("相似目标"))
                                   .arg(inst->area));
        }
    }
    emitState();
}

void SegmentationPageController::onPanelOptionsChanged() {
    if (m_populating) return;
    autoRerun();
    emitState();
}

void SegmentationPageController::onPanelInstanceSelected(int label) {
    setSelectedLabel(label);
}

void SegmentationPageController::onPanelVisibilityChanged(int, bool) {
    if (m_canvas && m_panel) m_canvas->setHiddenLabels(m_panel->hiddenLabels());
    emitState();
}

void SegmentationPageController::onPanelDisplayModeChanged(int mode) {
    if (m_canvas) {
        auto dm = SegCanvasWidget::DisplayMode::Source;
        if (mode == 1) dm = SegCanvasWidget::DisplayMode::DepthPseudo;
        else if (mode == 2) dm = SegCanvasWidget::DisplayMode::DepthGray;
        m_canvas->setDisplayMode(dm);
    }
    emit statusMessage(mode == 0 ? QStringLiteral("显示通道：原图")
                                 : (mode == 1 ? QStringLiteral("显示通道：深度伪彩（Viridis）")
                                              : QStringLiteral("显示通道：深度灰度")));
    emitState();
}

void SegmentationPageController::setActive(bool active) {
    m_active = active;
    if (!active) {
        if (m_canvas) m_canvas->clearFocus();
    }
}

// ---------------------------------------------------------------- 导出

QString SegmentationPageController::timestamp() const {
    return QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
}

bool SegmentationPageController::exportToDir(const QString& dir, QString* err) {
    if (!m_result.ok || !m_frame) {
        if (err) *err = QStringLiteral("尚无有效分割结果，请先执行分割");
        emit statusMessage(QStringLiteral("导出失败：尚无有效分割结果"));
        return false;
    }
    std::string serr;
    if (!pcdv::seg::exportSegmentationPackage(m_result, *m_frame, dir.toStdString(), serr)) {
        const QString msg = QString::fromStdString(serr);
        if (err) *err = msg;
        emit statusMessage(QStringLiteral("导出失败：") + msg);
        return false;
    }
    m_lastExport = dir;
    const QString rel = QStringLiteral("out/exports/") + QFileInfo(dir).fileName();
    const QString msg = QStringLiteral("已导出分割结果包：%1（mask_primary.png · mask_labels.png · overlay.png · result.json）")
                            .arg(rel);
    emit statusMessage(msg);
    emit toastMessage(msg);
    emitState();
    return true;
}

QString SegmentationPageController::exportPackage() {
    if (!m_result.ok || !m_frame) {
        emit statusMessage(QStringLiteral("导出失败：尚无有效分割结果，请先执行分割"));
        return QString();
    }
    const QString base = outRoot() + QStringLiteral("/exports/seg_") + timestamp();
    QString dir = base;
    int n = 2;
    while (QDir(dir).exists()) dir = base + QStringLiteral("_%1").arg(n++);
    QString err;
    if (!exportToDir(dir, &err)) return QString();
    return dir;
}

bool SegmentationPageController::exportMaskTo(const QString& path, QString* err) {
    if (!m_result.ok) {
        if (err) *err = QStringLiteral("尚无有效分割结果");
        emit statusMessage(QStringLiteral("导出失败：尚无有效分割结果"));
        return false;
    }
    std::string serr;
    if (!pcdv::seg::writeMaskPng(m_result, 0, path.toStdString(), serr)) {
        if (err) *err = QString::fromStdString(serr);
        emit statusMessage(QStringLiteral("导出失败：") + QString::fromStdString(serr));
        return false;
    }
    m_lastExport = path;
    emit statusMessage(QStringLiteral("已导出主目标掩膜：%1").arg(QDir::toNativeSeparators(path)));
    emitState();
    return true;
}

QString SegmentationPageController::exportMask() {
    if (!m_result.ok) {
        emit statusMessage(QStringLiteral("导出失败：尚无有效分割结果，请先执行分割"));
        return QString();
    }
    const QString dir = outRoot() + QStringLiteral("/exports");
    QDir().mkpath(dir);
    const QString ts = timestamp();
    QString maskPath = dir + QStringLiteral("/seg_mask_%1.png").arg(ts);
    int n = 2;
    while (QFileInfo::exists(maskPath)) maskPath = dir + QStringLiteral("/seg_mask_%1_%2.png").arg(ts).arg(n++);
    std::string serr;
    if (!pcdv::seg::writeMaskPng(m_result, 0, maskPath.toStdString(), serr)) {
        emit statusMessage(QStringLiteral("导出失败：") + QString::fromStdString(serr));
        return QString();
    }
    QString extra;
    if (m_result.instances.size() > 1) {
        QString labelsPath = dir + QStringLiteral("/seg_labels_%1.png").arg(ts);
        if (QFileInfo::exists(labelsPath)) labelsPath = dir + QStringLiteral("/seg_labels_%1_%2.png").arg(ts).arg(n);
        if (pcdv::seg::writeMaskPng(m_result, -1, labelsPath.toStdString(), serr))
            extra = QStringLiteral("，标签图：%1").arg(QDir::toNativeSeparators(labelsPath));
    }
    m_lastExport = maskPath;
    emit statusMessage(QStringLiteral("已导出主目标掩膜：%1%2").arg(QDir::toNativeSeparators(maskPath), extra));
    emitState();
    return maskPath;
}

bool SegmentationPageController::exportOverlayTo(const QString& path, QString* err) {
    if (!m_result.ok || !m_frame) {
        if (err) *err = QStringLiteral("尚无有效分割结果");
        emit statusMessage(QStringLiteral("导出失败：尚无有效分割结果"));
        return false;
    }
    std::string serr;
    if (!pcdv::seg::writeOverlayPng(m_result, *m_frame, path.toStdString(), serr)) {
        if (err) *err = QString::fromStdString(serr);
        emit statusMessage(QStringLiteral("导出失败：") + QString::fromStdString(serr));
        return false;
    }
    m_lastExport = path;
    emit statusMessage(QStringLiteral("已导出叠加图：%1").arg(QDir::toNativeSeparators(path)));
    emitState();
    return true;
}

QString SegmentationPageController::exportOverlay() {
    if (!m_result.ok || !m_frame) {
        emit statusMessage(QStringLiteral("导出失败：尚无有效分割结果，请先执行分割"));
        return QString();
    }
    const QString dir = outRoot() + QStringLiteral("/exports");
    QDir().mkpath(dir);
    const QString ts = timestamp();
    QString path = dir + QStringLiteral("/seg_overlay_%1.png").arg(ts);
    int n = 2;
    while (QFileInfo::exists(path)) path = dir + QStringLiteral("/seg_overlay_%1_%2.png").arg(ts).arg(n++);
    if (!exportOverlayTo(path, nullptr)) return QString();
    return path;
}

// ---------------------------------------------------------------- 对话框

void SegmentationPageController::chooseAndImportImage() {
    QWidget* parent = m_canvas ? m_canvas->window() : nullptr;
    const QString path = QFileDialog::getOpenFileName(
        parent, QStringLiteral("导入图像（RGB / 灰度 / 深度+RGB）"), QString(),
        QStringLiteral("图像 (*.png *.jpg *.jpeg *.bmp *.tif *.tiff);;所有文件 (*)"));
    if (!path.isEmpty()) importImageFile(path);
}

void SegmentationPageController::chooseAndImportDepthRgb() {
    QWidget* parent = m_canvas ? m_canvas->window() : nullptr;
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("导入深度 + RGB 多通道图像"));
    auto* form = new QFormLayout(&dlg);
    auto* rgbEdit = new QLineEdit(&dlg);
    rgbEdit->setObjectName(QStringLiteral("segImportRgbEdit"));
    rgbEdit->setPlaceholderText(QStringLiteral("RGB / 灰度图像（PNG/JPG/BMP/TIFF）"));
    rgbEdit->setMinimumWidth(320);
    auto* depthEdit = new QLineEdit(&dlg);
    depthEdit->setObjectName(QStringLiteral("segImportDepthEdit"));
    depthEdit->setPlaceholderText(QStringLiteral("深度图（单通道 8/16bit PNG 或 32F TIFF，尺寸需一致）"));
    const auto row = [&](QLineEdit* edit, const QString& filter) {
        auto* w = new QWidget(&dlg);
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(6);
        h->addWidget(edit, 1);
        auto* btn = new QPushButton(QStringLiteral("浏览…"), w);
        h->addWidget(btn);
        QObject::connect(btn, &QPushButton::clicked, &dlg, [&dlg, edit, filter]() {
            const QString p = QFileDialog::getOpenFileName(&dlg, QStringLiteral("选择文件"), QString(), filter);
            if (!p.isEmpty()) edit->setText(p);
        });
        return w;
    };
    form->addRow(QStringLiteral("RGB / 灰度"), row(rgbEdit, QStringLiteral("图像 (*.png *.jpg *.jpeg *.bmp *.tif *.tiff)")));
    form->addRow(QStringLiteral("深度图"), row(depthEdit, QStringLiteral("深度图 (*.png *.tif *.tiff)")));
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(box, &QDialogButtonBox::accepted, &dlg, [&dlg, rgbEdit, depthEdit]() {
        if (rgbEdit->text().trimmed().isEmpty() || depthEdit->text().trimmed().isEmpty()) {
            QMessageBox::warning(&dlg, QStringLiteral("缺少文件"),
                                 QStringLiteral("请同时选择 RGB/灰度 图像与对应深度图（两者尺寸必须一致）。"));
            return;
        }
        dlg.accept();
    });
    QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(box);
    if (dlg.exec() == QDialog::Accepted)
        importDepthRgbFiles(rgbEdit->text().trimmed(), depthEdit->text().trimmed());
}

// ---------------------------------------------------------------- 上下文

QString SegmentationPageController::statusLine() const {
    if (!m_frame || !m_frame->valid()) return QStringLiteral("未载入图像");
    QString s = QFileInfo(QString::fromStdString(m_frame->sourcePath)).fileName() + QStringLiteral(" · ") +
                QString::fromStdString(m_frame->kindText());
    if (m_result.ok) {
        s += QStringLiteral(" · %1 实例").arg(m_result.instances.size());
    } else if (!m_prompts.empty()) {
        s += QStringLiteral(" · 待分割");
    } else {
        s += QStringLiteral(" · 尚无结果");
    }
    return s;
}

QJsonObject SegmentationPageController::contextObject() const {
    QJsonObject o;
    o.insert(QStringLiteral("active"), m_active);
    o.insert(QStringLiteral("auto_run"), m_autoRun);
    o.insert(QStringLiteral("tool"), toolName(m_tool));
    if (m_frame && m_frame->valid()) {
        o.insert(QStringLiteral("image"),
                 QJsonObject{{QStringLiteral("name"), QFileInfo(QString::fromStdString(m_frame->sourcePath)).fileName()},
                             {QStringLiteral("width"), m_frame->width},
                             {QStringLiteral("height"), m_frame->height},
                             {QStringLiteral("kind"), QString::fromStdString(m_frame->kindText())},
                             {QStringLiteral("has_depth"), m_frame->hasDepth()},
                             {QStringLiteral("depth_calibrated"), m_frame->depthCalibrated},
                             {QStringLiteral("bit_depth"), m_frame->sourceBitDepth}});
    }
    o.insert(QStringLiteral("prompts"),
             QJsonObject{{QStringLiteral("positive"), m_prompts.positiveCount()},
                         {QStringLiteral("negative"), m_prompts.negativeCount()},
                         {QStringLiteral("region"), QString::fromStdString(m_prompts.region.kindText())}});
    const pcdv::seg::SegOptions opt = currentOptions();
    o.insert(QStringLiteral("options"),
             QJsonObject{{QStringLiteral("model"), QString::fromStdString(pcdv::seg::mainModelId(opt.model))},
                         {QStringLiteral("assist"), QString::fromStdString(pcdv::seg::assistId(opt.assist))},
                         {QStringLiteral("find_similar"), opt.findSimilar},
                         {QStringLiteral("similarity_threshold"), opt.similarityThreshold},
                         {QStringLiteral("depth_weight"), opt.depthWeight},
                         {QStringLiteral("min_area_ratio"), opt.minAreaRatio}});
    if (m_result.ok) {
        QJsonArray arr;
        for (const auto& inst : m_result.instances) {
            arr.append(QJsonObject{{QStringLiteral("label"), inst.label},
                                   {QStringLiteral("primary"), inst.primary},
                                   {QStringLiteral("area"), inst.area},
                                   {QStringLiteral("area_ratio"), inst.areaRatio},
                                   {QStringLiteral("similarity"), inst.similarity}});
        }
        o.insert(QStringLiteral("result"),
                 QJsonObject{{QStringLiteral("ok"), true},
                             {QStringLiteral("engine"), QString::fromStdString(m_result.engine)},
                             {QStringLiteral("assist"), QString::fromStdString(m_result.assist)},
                             {QStringLiteral("dl_used"), m_result.dlUsed},
                             {QStringLiteral("auto"), m_result.autoSegmented},
                             {QStringLiteral("instances"), static_cast<int>(m_result.instances.size())},
                             {QStringLiteral("similar"), m_result.similarCount()},
                             {QStringLiteral("elapsed_ms"), m_result.elapsedMs},
                             {QStringLiteral("note"), QString::fromStdString(m_result.note)},
                             {QStringLiteral("list"), arr}});
    }
    if (!m_lastExport.isEmpty())
        o.insert(QStringLiteral("last_export"), m_lastExport);
    return o;
}

}  // namespace pcdv::app
