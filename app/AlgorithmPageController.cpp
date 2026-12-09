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
    connect(m_runner, &AlgoJobRunner::progress, this, &AlgorithmPageController::onProgress);
    connect(m_runner, &AlgoJobRunner::finished, this, &AlgorithmPageController::onFinished);
}

QString AlgorithmPageController::kindKey() const {
    switch (m_kind) {
        case AlgorithmKind::Denoise:  return QStringLiteral("denoise");
        case AlgorithmKind::Register: return QStringLiteral("register");
        case AlgorithmKind::Defect:   return QStringLiteral("defect");
    }
    return QString();
}

void AlgorithmPageController::activate() {
    // 去噪/配准默认双视口；缺陷默认单视口（UIUX §6.2/§6.3/§6.4）
    m_views->setLayoutMode(m_kind == AlgorithmKind::Defect
                               ? pcdv::render::ViewportLayout::Single
                               : pcdv::render::ViewportLayout::Split);
    m_views->applyHudStyle(ThemeManager::instance().hudStyle());
    onAlgoChanged();
}

QString AlgorithmPageController::currentAlgoId() const {
    QComboBox* combo = m_ribbon->algorithmCombo(kindKey());
    return combo ? combo->currentData(Qt::UserRole).toString() : QString();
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
    m_inputId = id;
    const SceneEntity* e = m_document->find(id);
    if (!e || !e->cloud) return;
    if (!m_renderObjects->contains(id)) {
        auto* obj = new pcdv::render::RenderObject(*e->cloud);
        obj->buildLod([](double) {});
        m_renderObjects->insert(id, obj);
    }
    m_views->setObject(m_renderObjects->value(id));
    m_views->fitAll();
}

void AlgorithmPageController::setSecondaryEntity(const QString& id) {
    m_secondaryId = id;
    const SceneEntity* e = m_document->find(id);
    if (!e || !e->cloud) return;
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
    m_runner->start(algoId, m_inputId, m_secondaryId, m_form->values(), backend);
}

void AlgorithmPageController::abort() {
    m_runner->cancel();
    m_status->setRunning(false);
    m_metrics->showEmpty();
    pcdv::Log::warn(QStringLiteral("UI").toStdString(), "已中止推理");
}

void AlgorithmPageController::onProgress(int percent, const QString& stage) {
    m_status->setProgress(percent);
    m_status->setModeText(stage.isEmpty() ? QStringLiteral("推理中")
                                          : QStringLiteral("推理中 · ") + stage);
}

void AlgorithmPageController::onFinished(bool ok, const QString& message) {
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
    auto cloud = std::make_shared<pcdv::PointCloud>(std::move(result.outCloud()));
    const QString entityId = m_document->addResult(m_inputId, QString::fromStdString(result.algorithmId()),
                                                   cloud, QString::fromStdString(result.metricsJson()));
    if (!m_renderObjects->contains(entityId)) {
        auto* obj = new pcdv::render::RenderObject(*cloud);
        obj->buildLod([](double) {});
        m_renderObjects->insert(entityId, obj);
    }
    if (auto* second = m_views->viewports().value(1)) second->setObject(m_renderObjects->value(entityId));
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

void AlgorithmPageController::showParamsHint() {
    emit statusMessage(QStringLiteral("算法参数已在右侧「属性 / 算法参数」面板展开，可直接编辑"));
}

void AlgorithmPageController::showMetricsHint() {
    emit statusMessage(QStringLiteral("评估指标位于右侧面板下半区；执行推理后自动填充"));
}

}  // namespace pcdv::app
