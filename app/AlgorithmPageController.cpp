#include "AlgorithmPageController.h"

#include "../algo_sdk/ProviderRegistry.h"
#include "../common/Log.h"
#include "ThemeManager.h"

#include <QAction>
#include <QComboBox>
#include <QMessageBox>
#include <utility>

namespace pcdv::app {

AlgorithmPageController::AlgorithmPageController(
    AlgorithmKind kind, RibbonSetup* ribbon, SceneDocument* document,
    pcdv::render::ViewportLayoutWidget* views, AlgoJobRunner* runner,
    MetricsPanel* metrics, AlgorithmParamForm* form, StatusBarWidget* status,
    QHash<QString, pcdv::render::RenderObject*>* renderObjects, QObject* parent)
    : QObject(parent), m_kind(kind), m_ribbon(ribbon), m_document(document), m_views(views),
      m_runner(runner), m_metrics(metrics), m_form(form), m_status(status),
      m_renderObjects(renderObjects) {
    QComboBox* combo = m_ribbon->algorithmCombo(kindKey());
    if (combo) connect(combo, &QComboBox::currentIndexChanged, this,
                       &AlgorithmPageController::onAlgoChanged);
    QAction* exec = m_ribbon->action(QStringLiteral("exec.") + kindKey());
    if (exec) connect(exec, &QAction::triggered, this, &AlgorithmPageController::execute);
    QAction* stop = m_ribbon->action(QStringLiteral("abort.") + kindKey());
    if (stop) connect(stop, &QAction::triggered, this, &AlgorithmPageController::abort);
    // 补齐三个"看得见点不动"的信息类按钮。
    if (QAction* info = m_ribbon->action(QStringLiteral("algo.info.") + kindKey()))
        connect(info, &QAction::triggered, this, &AlgorithmPageController::showAlgorithmInfo);
    if (QAction* params = m_ribbon->action(QStringLiteral("params.") + kindKey()))
        connect(params, &QAction::triggered, this, &AlgorithmPageController::showParamsHint);
    if (QAction* eval = m_ribbon->action(QStringLiteral("eval.") + kindKey()))
        connect(eval, &QAction::triggered, this, &AlgorithmPageController::showMetricsHint);
    if (QAction* gt = m_ribbon->action(QStringLiteral("gt.") + kindKey()))
        connect(gt, &QAction::triggered, this, &AlgorithmPageController::bindGt);
    connect(m_runner, &AlgoJobRunner::progress, this, &AlgorithmPageController::onProgress);
    connect(m_runner, &AlgoJobRunner::finished, this, &AlgorithmPageController::onFinished);
}

QString AlgorithmPageController::kindKey() const {
    switch (m_kind) {
        case AlgorithmKind::Denoise:  return QStringLiteral("denoise");
        case AlgorithmKind::Register: return QStringLiteral("register");
        case AlgorithmKind::Defect:   return QStringLiteral("defect");
        case AlgorithmKind::Measure:  return QStringLiteral("measure");
    }
    return QString();
}

void AlgorithmPageController::activate() {
    // 去噪/配准默认双视口；缺陷/测量默认单视口（UIUX §6.2/§6.3/§6.4）
    m_views->setLayoutMode(m_kind == AlgorithmKind::Defect || m_kind == AlgorithmKind::Measure
                               ? pcdv::render::ViewportLayout::Single
                               : pcdv::render::ViewportLayout::Split);
    m_views->applyHudStyle(ThemeManager::instance().hudStyle());
    onAlgoChanged();
}

QString AlgorithmPageController::currentAlgoId() const {
    QComboBox* combo = m_ribbon->algorithmCombo(kindKey());
    return combo ? combo->currentData(Qt::UserRole).toString() : QString();
}

QJsonObject AlgorithmPageController::currentParams() const {
    return m_form ? m_form->values() : QJsonObject();
}

int AlgorithmPageController::applyParams(const QJsonObject& values) {
    return m_form ? m_form->applyValues(values) : 0;
}

void AlgorithmPageController::onAlgoChanged() {
    const QString algoId = currentAlgoId();
    if (algoId.isEmpty()) {
        m_form->clear();
        return;
    }
    const QString schema = pcdv::ProviderRegistry::instance().paramSchema(algoId);
    if (!m_form->setSchema(schema)) {
        m_form->clear();
        pcdv::Log::warn(QStringLiteral("UI").toStdString(),
                        "算法 " + algoId.toStdString() + " 无参数 schema（可能缺模型或 Provider）");
    }
    const auto* meta = pcdv::ProviderRegistry::instance().findAlgorithm(algoId);
    if (meta) {
        pcdv::Log::info(QStringLiteral("UI").toStdString(),
                        "选择算法 " + algoId.toStdString() + " / " + meta->description.toStdString());
    }
}

void AlgorithmPageController::setInputEntity(const QString& id) {
    // 取副本：调用方可能以 m_lastInputId 作为实参（bindGt 回滚），直接写 m_lastInputId
    // 会让 const 引用 id 跟着变成新值，导致回滚失效。
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization) —— 上面的别名保护必需拷贝
    const QString newId = id;
    const SceneEntity* e = m_document->find(newId);
    // 深度图等非点云实体不能作为算法输入：忽略选择而不是把 m_inputId 置成无效 id。
    if (!e || !e->cloud) return;
    if (!m_inputId.isEmpty() && m_inputId != newId) m_lastInputId = m_inputId;
    m_inputId = newId;
    if (!m_renderObjects->contains(newId)) {
        auto* obj = new pcdv::render::RenderObject(*e->cloud);
        obj->buildLod([](double) {});
        m_renderObjects->insert(newId, obj);
    }
    m_views->setObject(m_renderObjects->value(newId));
    m_views->fitAll();
}

void AlgorithmPageController::setSecondaryEntity(const QString& id) {
    const SceneEntity* e = m_document->find(id);
    if (!e || !e->cloud) return;
    m_secondaryId = id;
    if (!m_renderObjects->contains(id)) {
        auto* obj = new pcdv::render::RenderObject(*e->cloud);
        obj->buildLod([](double) {});
        m_renderObjects->insert(id, obj);
    }
    // 双视口右侧显示目标/GT；单视口布局下忽略。
    if (auto* second = m_views->viewports().value(1)) second->setObject(m_renderObjects->value(id));
}

void AlgorithmPageController::execute() {
    const QString algoId = currentAlgoId();
    if (algoId.isEmpty() || m_inputId.isEmpty()) {
        emit statusMessage(QStringLiteral("请先指定算法与输入点云"));
        return;
    }
    const SceneEntity* inEntity = m_document->find(m_inputId);
    if (!inEntity || !inEntity->cloud) {
        emit statusMessage(QStringLiteral("输入实体不是点云，请先选择有效输入点云"));
        return;
    }
    // 配准类算法（needs_secondary）必须指定目标/参考点云，否则 DLL 只会返回 INVALID_ARG。
    const auto* meta = pcdv::ProviderRegistry::instance().findAlgorithm(algoId);
    if (meta && meta->needsSecondary && m_secondaryId.isEmpty()) {
        emit statusMessage(QStringLiteral("该算法需要目标点云：请在配准页签先指定「目标」"));
        return;
    }
    // 三页签共享一个任务槽：已有任务（含本页签上一任务尚未收尾）时不重复提交。
    if (m_jobActive || m_runner->isRunning()) {
        emit statusMessage(QStringLiteral("已有推理任务在运行，请等待完成或先中止"));
        return;
    }
    BackendSelector* selector = m_ribbon->backendSelectors().value(static_cast<int>(m_kind), nullptr);
    if (!selector) return;
    const QString backend = selector->currentBackend();
    const BackendView view = selector->viewFor(backend);
    if (!view.ready) {
        emit statusMessage(QStringLiteral("所选后端未就绪：") + view.reason);
        return;
    }
    m_metrics->showLoading();
    m_status->setRunning(true, QStringLiteral("推理中"));
    // 多模态算法（点云+深度图）：自动附带场景中首个深度图实体（如已导入），由工作线程填入 req.depth。
    QString depthId;
    for (const QString& id : m_document->ids()) {
        const SceneEntity* e = m_document->find(id);
        if (e && e->depth) { depthId = id; break; }
    }
    if (m_runner->start(algoId, m_inputId, m_secondaryId, m_form->values(), backend, depthId)) {
        m_jobActive = true;  // 只有真正提交成功才认领任务
    } else {
        // 未真正提交（已有任务/输入失效）：撤销刚才进入的加载态，避免转圈卡死。
        m_status->setRunning(false);
        m_metrics->showEmpty();
        emit statusMessage(QStringLiteral("无法启动推理任务（已有任务运行或输入无效）"));
    }
}

void AlgorithmPageController::abort() {
    if (!m_jobActive) {
        // 不是本页签发起的任务（或本来就没有任务）：不得误清指标面板/误记中止日志。
        emit statusMessage(QStringLiteral("当前页签没有运行中的推理任务"));
        return;
    }
    m_jobActive = false;   // 放弃归属：稍后到达的 finished(false, 已中止) 不再更新本页签 UI
    m_runner->cancel();
    m_status->setRunning(false);
    m_metrics->showEmpty();
    pcdv::Log::warn(QStringLiteral("UI").toStdString(), "已中止推理");
}

void AlgorithmPageController::onProgress(int percent, const QString& stage) {
    if (!m_jobActive) return;  // 共享 runner 广播：非 owner 静默忽略
    m_status->setProgress(percent);
    m_status->setModeText(stage.isEmpty() ? QStringLiteral("推理中")
                                          : QStringLiteral("推理中 · ") + stage);
}

void AlgorithmPageController::onFinished(bool ok, const QString& message) {
    if (!m_jobActive) return;  // 共享 runner 广播：非 owner 静默忽略
    m_jobActive = false;
    m_status->setRunning(false);
    if (!ok) {
        m_metrics->showError(message);
        emit statusMessage(message);
        return;
    }
    const auto& result = m_runner->lastResult();
    // AC-08：Provider 回退基线（DMR→SOR / GeoTransformer→ICP / PointNet++→法向异常）
    // 是降级事件，log_text 必须以 WARN 级投到 Console 明示。仅在成功分支投：
    // 失败路径 AlgoJobRunner 未写 m_result，lastResult() 可能是上次残留，投了会误报。
    const std::string logText = result.logText();
    if (!logText.empty()) {
        pcdv::Log::warn(QStringLiteral("算法").toStdString(), logText);
    }
    auto cloud = std::make_shared<pcdv::PointCloud>(result.outCloud());
    const QString entityId = m_document->addResult(m_inputId, QString::fromStdString(result.algorithmId()),
                                                   cloud, QString::fromStdString(result.metricsJson()));
    pcdv::render::RenderObject* resultObj = nullptr;
    if (!m_renderObjects->contains(entityId)) {
        auto* obj = new pcdv::render::RenderObject(*cloud);
        obj->buildLod([](double) {});
        m_renderObjects->insert(entityId, obj);
        resultObj = obj;
    } else {
        resultObj = m_renderObjects->value(entityId);
    }
    // 新结果对象沿用当前 Ribbon 渲染设置；缺陷分割结果按类别着色（标签驱动），
    // 不能停留在默认"顶点 RGB"——结果云没有 RGB，会被渲染成近黑色。
    if (resultObj) {
        const auto shading = static_cast<pcdv::ShadingMode>(m_ribbon->shadingCombo()->currentIndex());
        const auto map = static_cast<pcdv::ColorMap>(m_ribbon->colorMapCombo()->currentIndex());
        // 特征抽取/逆向建模结果按特征实例着色（Qualitative8），但**不**开缺陷脉冲：
        // 其标签覆盖绝大多数点（归属 ~80%），脉冲会把整片点云糊成 NG 色、丢掉逐特征配色；
        // 实例选中由特征列表的 highlightLabel 通道负责。
        const QString aid = QString::fromStdString(result.algorithmId());
        const bool featureAlgo = aid == QStringLiteral("measure.feature-extract") ||
                                 aid == QStringLiteral("measure.reverse-model");
        if ((m_kind == AlgorithmKind::Defect || m_kind == AlgorithmKind::Measure) &&
            cloud->hasLabels()) {
            resultObj->shading = pcdv::ShadingMode::Classify;
            resultObj->colorMap = pcdv::ColorMap::Qualitative8;
            resultObj->defectHighlight = !featureAlgo;
        } else {
            const bool hasScalar = !cloud->fields().empty();
            pcdv::ShadingMode s = shading;
            if (s == pcdv::ShadingMode::Rgb && !cloud->hasRgb() && hasScalar) {
                s = pcdv::ShadingMode::ScalarLut;
            }
            // 去噪/配准等结果云只有坐标（没有标量场/法线/RGB），若 Ribbon 当前是
            // 标量场 LUT，会按 u_vmin..u_vmax=0..1 取 LUT 的 0 端 → 整片暗紫，
            // 像"结果没出来"。没有标量场时退回无属性中性色（Rgb + nanColor）。
            if ((s == pcdv::ShadingMode::ScalarLut || s == pcdv::ShadingMode::Intensity) &&
                !hasScalar) {
                s = cloud->hasRgb() ? pcdv::ShadingMode::Rgb
                    : (cloud->hasLabels() ? pcdv::ShadingMode::Classify : pcdv::ShadingMode::Rgb);
            }
            resultObj->shading = s;
            resultObj->colorMap = map;
        }
        resultObj->pointSize = static_cast<float>(m_ribbon->pointSizeSlider()->value());
    }
    // 单视口（缺陷默认）时结果必须替换主视口对象，否则推理完画面还是输入点云；
    // 双/四视口时左视口保留输入，右视口显示结果，便于前后对比。
    if (m_views->layoutMode() == pcdv::render::ViewportLayout::Single) {
        if (auto* primary = m_views->primary()) {
            primary->setObject(resultObj);
            primary->update();
        }
    } else if (auto* second = m_views->viewports().value(1)) {
        second->setObject(resultObj);
        second->update();
    }
    const BackendSelector* selector = m_ribbon->backendSelectors().value(static_cast<int>(m_kind), nullptr);
    m_metrics->showResult(QString::fromStdString(result.metricsJson()),
                          QString::fromStdString(result.algorithmId()),
                          selector ? selector->currentBackend() : QStringLiteral("—"),
                          !m_secondaryId.isEmpty());
    pcdv::Log::info(QStringLiteral("UI").toStdString(), "结果已入 DB Tree: " + entityId.toStdString());
    emit resultReady(entityId);
}

void AlgorithmPageController::showAlgorithmInfo() {
    const QString id = currentAlgoId();
    const auto* meta = id.isEmpty() ? nullptr : pcdv::ProviderRegistry::instance().findAlgorithm(id);
    if (!meta) {
        emit statusMessage(QStringLiteral("当前无可用的算法信息（Provider 未加载）"));
        return;
    }
    QString text = QStringLiteral("<b>%1</b><br/><br/>%2<br/><br/><span style='color:#9A9A9A;'>ID: %3</span>")
                       .arg(meta->name, meta->description, id);
    QMessageBox::information(nullptr, QStringLiteral("算法说明"), text);
}

void AlgorithmPageController::bindGt() {
    const QString sel = m_document->selectedId();
    const SceneEntity* e = m_document->find(sel);
    if (!e || !e->cloud || !e->cloud->hasLabels()) {
        emit statusMessage(QStringLiteral("绑定 GT 失败：请先在数据树选中带逐点标签（GT）的点云实体"));
        return;
    }
    // 选中的 GT 可能恰好是页面当前的输入（例如带标签副本）：把输入回滚为上一个实体，
    // 避免 secondary 与 input 指向同一份点云。
    if (sel == m_inputId && !m_lastInputId.isEmpty() && m_lastInputId != sel &&
        m_document->find(m_lastInputId)) {
        setInputEntity(m_lastInputId);
    }
    setSecondaryEntity(sel);
    emit statusMessage(QStringLiteral("已绑定 GT 标签实体：") + e->name);
    pcdv::Log::info(QStringLiteral("UI").toStdString(),
                    "已绑定 GT 实体 " + sel.toStdString() + " → " + kindKey().toStdString());
}

void AlgorithmPageController::showParamsHint() {
    emit statusMessage(QStringLiteral("算法参数已在右侧「属性 / 算法参数」面板展开，可直接编辑"));
}

void AlgorithmPageController::showMetricsHint() {
    emit statusMessage(QStringLiteral("评估指标位于右侧面板下半区；执行推理后自动填充"));
}

}  // namespace pcdv::app
