#include "DenoisePageController.h"

#include <QAction>
#include <QFileDialog>

#include <cmath>
#include <memory>
#include <random>

namespace pcdv::app {

DenoisePageController::DenoisePageController(
    RibbonSetup* ribbon, SceneDocument* document, pcdv::render::ViewportLayoutWidget* views,
    AlgoJobRunner* runner, MetricsPanel* metrics, AlgorithmParamForm* form,
    StatusBarWidget* status, QHash<QString, pcdv::render::RenderObject*>* renderObjects,
    QObject* parent)
    : AlgorithmPageController(AlgorithmKind::Denoise, ribbon, document, views, runner,
                              metrics, form, status, renderObjects, parent) {
    if (QAction* compare = ribbon->action(QStringLiteral("compare.denoise"))) {
        connect(compare, &QAction::triggered, this,
                &DenoisePageController::toggleCompareView);
    }
    if (QAction* train = ribbon->action(QStringLiteral("data.train.denoise"))) {
        connect(train, &QAction::triggered, this, &DenoisePageController::chooseTrainingSet);
    }
    if (QAction* noise = ribbon->action(QStringLiteral("data.noise.denoise"))) {
        connect(noise, &QAction::triggered, this, &DenoisePageController::addSyntheticNoise);
    }
}

void DenoisePageController::chooseTrainingSet() {
    const QString dir = QFileDialog::getExistingDirectory(
        nullptr, QStringLiteral("选择训练集目录"), QString());
    if (!dir.isEmpty()) emit statusMessage(QStringLiteral("训练集目录：") + dir);
}

void DenoisePageController::addSyntheticNoise() {
    const QString id = m_document->selectedId();
    const SceneEntity* src = m_document->find(id);
    if (!src || !src->cloud || src->cloud->count() == 0) {
        emit statusMessage(QStringLiteral("请先在左侧数据树选中一个点云"));
        return;
    }
    auto noisy = std::make_shared<pcdv::PointCloud>(*src->cloud);
    auto& xyz = noisy->xyz();
    // 合成噪声仅用于界面演示，固定种子保证多次点击产生同分布可复现噪声（非安全用途）。
    // NOLINTNEXTLINE(cert-msc32-c, cert-msc51-cpp)
    std::mt19937 rng(20261206u);
    std::normal_distribution<float> gauss(0.0f, 0.004f);
    for (size_t i = 0; i < xyz.size(); ++i) xyz[i] += gauss(rng);
    const QString newName = src->name + QStringLiteral(" · 合成噪声");
    const QString newId = m_document->addPointCloud(newName, noisy);
    // 选中新实体：经 DBTree 选中联动自动建 RenderObject、进视口并刷新属性面板。
    m_document->setSelected(newId);
    emit statusMessage(QStringLiteral("已生成带噪点云：") + newName);
}

void DenoisePageController::toggleCompareView() {
    m_views->setLayoutMode(pcdv::render::ViewportLayout::Split);
    emit statusMessage(QStringLiteral("已切换去噪前后对比视图"));
}

}  // namespace pcdv::app
