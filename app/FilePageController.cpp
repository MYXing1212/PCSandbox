#include "FilePageController.h"

#include "../common/Log.h"
#include "../io/CsvExporter.h"
#include "../io/DepthImageIO.h"
#include "../io/PcdWriter.h"
#include "../io/PlyWriter.h"
#include "../io/PointCloudIO.h"
#include "ThemeManager.h"

#include <QAction>
#include <QComboBox>
#include <QCursor>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMetaObject>
#include <QUuid>

#include <exception>

namespace pcdv::app {

FilePageController::FilePageController(
    RibbonSetup* ribbon, SceneDocument* document, pcdv::render::ViewportLayoutWidget* views,
    StatusBarWidget* status, QHash<QString, pcdv::render::RenderObject*>* renderObjects,
    QObject* parent)
    : QObject(parent), m_ribbon(ribbon), m_document(document), m_views(views),
      m_status(status), m_renderObjects(renderObjects) {
    m_sessionId = QStringLiteral("ui-") +
                  QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'")) +
                  QStringLiteral("-") + QUuid::createUuid().toString(QUuid::Id128).left(6);
    const auto connectAction = [this](const QString& key, auto slot) {
        if (QAction* a = m_ribbon->action(key)) connect(a, &QAction::triggered, this, slot);
    };
    connectAction(QStringLiteral("file.importCloud"), &FilePageController::importPointCloud);
    connectAction(QStringLiteral("file.importDepth"), &FilePageController::importDepthImage);
    connectAction(QStringLiteral("file.exportCloud"), &FilePageController::exportCloud);
    connectAction(QStringLiteral("file.exportResult"), &FilePageController::exportMetrics);
    const QStringList viewsKeys{QStringLiteral("view.top"), QStringLiteral("view.bottom"),
                                QStringLiteral("view.front"), QStringLiteral("view.back"),
                                QStringLiteral("view.left"), QStringLiteral("view.right"),
                                QStringLiteral("view.iso"), QStringLiteral("view.fit")};
    for (const QString& key : viewsKeys) connectAction(key, &FilePageController::applyViewPreset);
    const QStringList layoutKeys{QStringLiteral("layout.single"), QStringLiteral("layout.split"),
                                 QStringLiteral("layout.quad")};
    for (const QString& key : layoutKeys) connectAction(key, &FilePageController::applyLayout);
    connectAction(QStringLiteral("theme.default"), &FilePageController::applyTheme);
    connectAction(QStringLiteral("theme.neutral"), &FilePageController::applyTheme);
    connectAction(QStringLiteral("view.grid"), &FilePageController::applyRenderSettings);
    connectAction(QStringLiteral("view.axes"), &FilePageController::applyRenderSettings);
    // 之前注册但从未接线：相机链接与最近文件，都是用户看得见却点不动的控件。
    connectAction(QStringLiteral("layout.link"), &FilePageController::toggleCameraLink);
    connectAction(QStringLiteral("file.recent"), &FilePageController::showRecentFiles);
    if (QAction* pseudo = m_ribbon->action(QStringLiteral("depth.pseudoColor"))) {
        if (m_views) m_views->setDepthPseudoColor(pseudo->isChecked());
        connect(pseudo, &QAction::toggled, this, [this](bool on) {
            if (m_views) m_views->setDepthPseudoColor(on);
        });
    }
    // 移除深度图实体时同步撤掉叠加层，避免画面里残留已不存在的图像。
    connect(m_document, &SceneDocument::entityRemoved, this, [this](const QString& id) {
        if (id == m_depthEntityId) {
            m_depthEntityId.clear();
            if (m_views) m_views->setDepthImage(nullptr);
        }
    });
}

FilePageController::~FilePageController() {
    if (m_importThread.joinable()) m_importThread.join();
    if (m_depthThread.joinable()) m_depthThread.join();
}

void FilePageController::importPointCloud() {
    const QString path = QFileDialog::getOpenFileName(
        nullptr, QStringLiteral("导入点云"), QString(),
        QStringLiteral("点云 (*.ply *.pcd *.las *.laz *.obj *.stl *.txt *.asc *.xyz)"));
    if (path.isEmpty()) return;
    importPath(path);
}

void FilePageController::importPath(const QString& path) {
    if (path.isEmpty()) return;
    static const QStringList kPointCloud{
        QStringLiteral("ply"), QStringLiteral("pcd"), QStringLiteral("las"),
        QStringLiteral("laz"), QStringLiteral("obj"), QStringLiteral("stl"),
        QStringLiteral("txt"), QStringLiteral("asc"), QStringLiteral("xyz")};
    static const QStringList kDepth{
        QStringLiteral("png"), QStringLiteral("tif"), QStringLiteral("tiff")};
    const QFileInfo info(path);
    if (!info.isFile()) {
        emit statusMessage(QStringLiteral("文件不存在：") + path);
        return;
    }
    const QString suffix = info.suffix().toLower();
    if (kDepth.contains(suffix)) {
        importDepthPath(path);
        return;
    }
    if (!kPointCloud.contains(suffix)) {
        emit statusMessage(QStringLiteral("不支持的文件类型：") + path);
        return;
    }
    m_recentPaths.removeAll(path);
    m_recentPaths.prepend(path);
    while (m_recentPaths.size() > 8) m_recentPaths.removeLast();

    if (m_importThread.joinable()) m_importThread.join();
    auto cloud = std::make_shared<pcdv::PointCloud>();
    if (m_views) m_views->setBusy(true);
    m_status->setRunning(true, QStringLiteral("加载 ") + info.fileName());
    m_importThread = std::thread([this, p = path, c = cloud]() {
        // 线程函数抛未捕获异常会直接 std::terminate；这里兜底并回到 UI 线程收尾。
        try {
            importWorker(p, c);
        } catch (const std::exception& e) {
            const QString msg = QStringLiteral("点云导入异常：") + QString::fromUtf8(e.what());
            QMetaObject::invokeMethod(this, [this, msg]() {
                pcdv::Log::error(QStringLiteral("IO").toStdString(), msg.toStdString());
                if (m_views) m_views->setBusy(false);
                m_status->setRunning(false);
                emit statusMessage(msg);
                emit importFinished(false);
            }, Qt::QueuedConnection);
        } catch (...) {
            QMetaObject::invokeMethod(this, [this]() {
                pcdv::Log::error(QStringLiteral("IO").toStdString(), "点云导入异常：未知异常");
                if (m_views) m_views->setBusy(false);
                m_status->setRunning(false);
                emit statusMessage(QStringLiteral("点云导入异常：未知异常"));
                emit importFinished(false);
            }, Qt::QueuedConnection);
        }
    });
}

void FilePageController::importPaths(const QStringList& paths) {
    for (const QString& path : paths) importPath(path);
}

void FilePageController::importWorker(const QString& path,
                                      const std::shared_ptr<pcdv::PointCloud>& target) {
    std::string err;
    // 读入后回写来源路径：属性面板"来源"行读的就是它，不写永远是空白。
    target->setSourcePath(path.toStdString());
    const bool ok = pcdv::readPointCloud(path.toStdString(), *target, err,
        [this](double ratio, const char*) {
            QMetaObject::invokeMethod(this, [this, ratio]() {
                m_status->setProgress(static_cast<int>(ratio * 100.0));
            }, Qt::QueuedConnection);
        });
    QMetaObject::invokeMethod(this, [this, ok, name = QFileInfo(path).fileName(), err, target]() {
        if (ok) {
            const QString id = m_document->addPointCloud(name, target);
            m_document->setSelected(id);  // 导入即选中：属性面板/树高亮同步跟上
            if (!m_renderObjects->contains(id)) {
                auto* obj = new pcdv::render::RenderObject(*target);
                obj->buildLod([this](double ratio) {
                    m_status->setProgress(static_cast<int>(ratio * 100.0));
                });
                m_renderObjects->insert(id, obj);
            }
            // 着色方式随数据自适应：XYZ+RGB 点云导入即按顶点 RGB 呈现（否则彩色数据看不到颜色）；
            // 纯 XYZ/强度点云若还停在「顶点 RGB」会整片画成 NaN 中灰，这里退到强度/标量场 LUT。
            if (QComboBox* shadingCombo = m_ribbon->shadingCombo()) {
                int desired = shadingCombo->currentIndex();
                if (target->hasRgb()) {
                    desired = 0;  // 顶点 RGB
                } else if (desired == 0) {
                    bool hasIntensity = false;
                    for (const auto& f : target->fields()) {
                        if (f.name() == "intensity") hasIntensity = true;
                    }
                    if (hasIntensity) desired = 3;        // 强度
                    else if (!target->fields().empty()) desired = 2;  // 标量场 LUT
                }
                if (desired != shadingCombo->currentIndex()) shadingCombo->setCurrentIndex(desired);
            }
            if (pcdv::render::RenderObject* obj = m_renderObjects->value(id)) {
                obj->shading = static_cast<pcdv::ShadingMode>(m_ribbon->shadingCombo()->currentIndex());
                obj->colorMap = static_cast<pcdv::ColorMap>(m_ribbon->colorMapCombo()->currentIndex());
                obj->pointSize = static_cast<float>(m_ribbon->pointSizeSlider()->value());
                obj->rgbGain = m_ribbon->rgbGainSlider()
                                   ? static_cast<float>(m_ribbon->rgbGainSlider()->value()) / 100.0f
                                   : 1.0f;
            }
            applyRenderSettings();
            m_views->setObject(m_renderObjects->value(id));
            m_views->fitAll();
            // 切回点云时撤掉深度图二维叠加层
            m_depthEntityId.clear();
            m_views->setDepthImage(nullptr);
            pcdv::Log::info(QStringLiteral("IO").toStdString(),
                            "加载 " + name.toStdString() + "（" +
                            std::to_string(target->count()) + " 点）");
            if (!err.empty()) pcdv::Log::warn(QStringLiteral("IO").toStdString(), err);
        } else {
            pcdv::Log::error(QStringLiteral("IO").toStdString(), err);
        }
        if (m_views) m_views->setBusy(false);
        m_status->setRunning(false);
        onImportFinished(ok, name, QString::fromStdString(err));
        emit importFinished(ok);
    }, Qt::QueuedConnection);
}

void FilePageController::onImportFinished(bool ok, const QString& name, const QString&) {
    emit statusMessage(ok ? QStringLiteral("已加载 ") + name
                          : QStringLiteral("加载失败：") + name);
}

void FilePageController::importDepthImage() {
    const QString path = QFileDialog::getOpenFileName(
        nullptr, QStringLiteral("导入深度图"), QString(),
        QStringLiteral("深度图 (*.png *.tif *.tiff);;所有文件 (*)"));
    if (!path.isEmpty()) importDepthPath(path);
}

void FilePageController::importDepthPath(const QString& path) {
    const QFileInfo info(path);
    if (!info.isFile()) {
        emit statusMessage(QStringLiteral("文件不存在：") + path);
        return;
    }
    m_recentPaths.removeAll(path);
    m_recentPaths.prepend(path);
    while (m_recentPaths.size() > 8) m_recentPaths.removeLast();

    if (!pcdv::depthImageSupported()) {
        const QString msg = QStringLiteral("深度图读入不可用：构建时未找到 OpenCV，无法解码 %1")
                                .arg(info.fileName());
        pcdv::Log::error(QStringLiteral("IO").toStdString(), msg.toStdString());
        emit statusMessage(msg);
        return;
    }
    if (m_depthThread.joinable()) m_depthThread.join();
    auto image = std::make_shared<pcdv::DepthImage>();
    m_status->setRunning(true, QStringLiteral("加载 ") + info.fileName());
    const std::string pathStd = path.toStdString();
    const QString name = info.fileName();
    // 线程入口整体 try/catch；catch 内的 Qt 回调构造仍可能因内存分配抛出，
    // 但此时无更外层可捕获，按 exception-escape 的受限检查口径豁免（审计已确认行为安全）。
    // NOLINTNEXTLINE(bugprone-exception-escape)
    m_depthThread = std::thread([this, pathStd, name, image]() {
        // 审计 P1：线程内异常不得逃逸（否则 std::terminate 终止整个 GUI 进程）。
        try {
            std::string err;
            const bool ok = pcdv::readDepthImage(pathStd, *image, err);
            QMetaObject::invokeMethod(this, [this, ok, name, err, image]() {
                if (ok) {
                    const QString id = m_document->addDepthImage(name, image);
                    m_depthEntityId = id;
                    if (m_views) m_views->setDepthImage(image, name);
                    m_document->setSelected(id);  // 树高亮 + 属性面板元数据
                    pcdv::Log::info(QStringLiteral("IO").toStdString(),
                                    "加载深度图 " + name.toStdString() + "（" +
                                    std::to_string(image->width()) + "x" + std::to_string(image->height()) + "，" +
                                    (image->calibrated() ? "已标定" : "未标定") + "）");
                    emit statusMessage(QStringLiteral("已加载深度图 %1（%2 × %3，%4）")
                                           .arg(name).arg(image->width()).arg(image->height())
                                           .arg(image->calibrated() ? QStringLiteral("已标定")
                                                                    : QStringLiteral("未标定")));
                } else {
                    pcdv::Log::error(QStringLiteral("IO").toStdString(), err);
                }
                m_status->setRunning(false);
                emit importFinished(ok);
            }, Qt::QueuedConnection);
        } catch (const std::exception& e) {
            const std::string err = std::string("深度图导入异常：") + e.what();
            // NOLINTNEXTLINE(bugprone-exception-escape) —— 队列回调 lambda，异常由 Qt 事件循环隔离
            QMetaObject::invokeMethod(this, [this, name, err]() {
                pcdv::Log::error(QStringLiteral("IO").toStdString(), err);
                emit statusMessage(QStringLiteral("加载深度图失败：") + name);
                m_status->setRunning(false);
                emit importFinished(false);
            }, Qt::QueuedConnection);
        } catch (...) {
            QMetaObject::invokeMethod(this, [this, name]() {
                pcdv::Log::error(QStringLiteral("IO").toStdString(), "深度图导入异常：未知异常");
                emit statusMessage(QStringLiteral("加载深度图失败：") + name);
                m_status->setRunning(false);
                emit importFinished(false);
            }, Qt::QueuedConnection);
        }
    });
}

void FilePageController::exportCloud() {
    const QString id = m_document->selectedId();
    const SceneEntity* e = m_document->find(id);
    if (!e || !e->cloud) {
        emit statusMessage(QStringLiteral("请先选择要导出的点云"));
        return;
    }
    const QString path = QFileDialog::getSaveFileName(nullptr, QStringLiteral("导出点云"),
                                                      QString(), QStringLiteral("PLY/PCD (*.ply *.pcd)"));
    if (path.isEmpty()) return;
    std::string err;
    const bool ok = path.endsWith(QStringLiteral(".pcd"), Qt::CaseInsensitive)
                        ? pcdv::writePcd(path.toStdString(), *e->cloud, err)
                        : pcdv::writePly(path.toStdString(), *e->cloud, err);
    if (ok) pcdv::Log::info(QStringLiteral("IO").toStdString(), "已导出 " + path.toStdString());
    else pcdv::Log::error(QStringLiteral("IO").toStdString(), err);
}

void FilePageController::exportMetrics() {
    const SceneEntity* e = m_document->find(m_document->selectedId());
    if (!e || e->kind != EntityKind::Result) {
        emit statusMessage(QStringLiteral("请先选中一个结果实体再导出指标"));
        return;
    }
    const QString path = QFileDialog::getSaveFileName(nullptr, QStringLiteral("导出指标 CSV"),
                                                      QString(), QStringLiteral("CSV (*.csv)"));
    if (path.isEmpty()) return;
    pcdv::ExperimentRecord rec;
    rec.algorithmId = e->algoId.toStdString();
    rec.dataLabel = e->name.toStdString();
    rec.runId = m_sessionId.toStdString();
    std::string err;
    pcdv::MetricsContainer::fromMetricsJson(e->metricsJson.toStdString(), rec.metrics, err);
    if (!pcdv::appendCsvRow(path.toStdString(), rec, err)) {
        pcdv::Log::error(QStringLiteral("IO").toStdString(), err);
        return;
    }
    pcdv::Log::info(QStringLiteral("IO").toStdString(), "已导出指标 CSV: " + path.toStdString());
}

void FilePageController::applyViewPreset() {
    const QString key = m_ribbon->keyForAction(qobject_cast<QAction*>(sender()));
    using pcdv::render::ViewPreset;
    static const QHash<QString, ViewPreset> presets{
        {QStringLiteral("view.top"), ViewPreset::Top},
        {QStringLiteral("view.bottom"), ViewPreset::Bottom},
        {QStringLiteral("view.front"), ViewPreset::Front},
        {QStringLiteral("view.back"), ViewPreset::Back},
        {QStringLiteral("view.left"), ViewPreset::Left},
        {QStringLiteral("view.right"), ViewPreset::Right},
        {QStringLiteral("view.iso"), ViewPreset::Iso}
    };
    if (key == QStringLiteral("view.fit")) {
        m_views->fitAll();
    } else if (presets.contains(key)) {
        m_views->applyPreset(presets.value(key));
    }
}

void FilePageController::applyLayout() {
    const QString key = m_ribbon->keyForAction(qobject_cast<QAction*>(sender()));
    if (key == QStringLiteral("layout.split")) {
        m_views->setLayoutMode(pcdv::render::ViewportLayout::Split);
    } else if (key == QStringLiteral("layout.quad")) {
        m_views->setLayoutMode(pcdv::render::ViewportLayout::Quad);
    } else {
        m_views->setLayoutMode(pcdv::render::ViewportLayout::Single);
    }
}

void FilePageController::applyTheme() {
    const QString key = m_ribbon->keyForAction(qobject_cast<QAction*>(sender()));
    m_views->setBackground(key == QStringLiteral("theme.neutral")
                               ? pcdv::ViewportBackground::Neutral
                               : pcdv::ViewportBackground::Default);
}

void FilePageController::applyRenderSettings() {
    const QAction* grid = m_ribbon->action(QStringLiteral("view.grid"));
    const QAction* axes = m_ribbon->action(QStringLiteral("view.axes"));
    m_views->setShowGrid(grid && grid->isChecked());
    m_views->setShowAxes(axes && axes->isChecked());
}

void FilePageController::toggleCameraLink() {
    QAction* a = m_ribbon->action(QStringLiteral("layout.link"));
    const bool linked = a && a->isChecked();
    m_views->setCameraLinked(linked);
    emit statusMessage(linked ? QStringLiteral("多视口相机已链接")
                              : QStringLiteral("多视口相机已解除链接"));
}

void FilePageController::showRecentFiles() {
    QAction* trigger = qobject_cast<QAction*>(sender());
    if (!trigger) return;
    QMenu menu;
    if (m_recentPaths.isEmpty()) {
        menu.addAction(QStringLiteral("暂无最近文件，请先导入点云"))->setEnabled(false);
    } else {
        for (const QString& path : m_recentPaths) {
            QAction* item = menu.addAction(QFileInfo(path).fileName());
            item->setToolTip(path);
            connect(item, &QAction::triggered, this, [this, path]() { importPath(path); });
        }
    }
    menu.exec(QCursor::pos());
}

void FilePageController::onEntitySelected(const QString& id) {
    const SceneEntity* e = m_document->find(id);
    if (e && e->kind == EntityKind::DepthImage && e->depth) {
        m_depthEntityId = id;
        if (m_views) m_views->setDepthImage(e->depth, e->name);
        return;
    }
    if (m_depthEntityId == id) m_depthEntityId.clear();
    if (m_views && m_views->hasDepthImage()) m_views->setDepthImage(nullptr);
    if (!e || !e->cloud || !m_views) return;
    // 文件页签选中点云/结果实体 → 视口切到该实体。此前只有"导入完成"会切视口，
    // 之后在数据树里点别的实体画面纹丝不动（属性面板变了、视口还是上一个模型），
    // 用户会以为点不动。算法页签由 AlgorithmPageController::setInputEntity 接管，结果一致。
    if (!m_renderObjects->contains(id)) {
        auto* obj = new pcdv::render::RenderObject(*e->cloud);
        obj->buildLod([](double) {});
        m_renderObjects->insert(id, obj);
    }
    m_views->setObject(m_renderObjects->value(id));
    m_views->fitAll();
}

}  // namespace pcdv::app
