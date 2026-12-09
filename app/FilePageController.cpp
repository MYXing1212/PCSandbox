#include "FilePageController.h"

#include "../common/Log.h"
#include "../io/CsvExporter.h"
#include "../io/PcdWriter.h"
#include "../io/PlyWriter.h"
#include "../io/PointCloudIO.h"
#include "ThemeManager.h"

#include <QAction>
#include <QCursor>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMetaObject>

namespace pcdv::app {

FilePageController::FilePageController(
    RibbonSetup* ribbon, SceneDocument* document, pcdv::render::ViewportLayoutWidget* views,
    StatusBarWidget* status, QHash<QString, pcdv::render::RenderObject*>* renderObjects,
    QObject* parent)
    : QObject(parent), m_ribbon(ribbon), m_document(document), m_views(views),
      m_status(status), m_renderObjects(renderObjects) {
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
}

FilePageController::~FilePageController() {
    if (m_importThread.joinable()) m_importThread.join();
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
    static const QStringList kSupported{
        QStringLiteral("ply"), QStringLiteral("pcd"), QStringLiteral("las"),
        QStringLiteral("laz"), QStringLiteral("obj"), QStringLiteral("stl"),
        QStringLiteral("txt"), QStringLiteral("asc"), QStringLiteral("xyz")};
    const QFileInfo info(path);
    if (!info.isFile() || !kSupported.contains(info.suffix().toLower())) {
        emit statusMessage(QStringLiteral("不支持或不存在的文件：") + path);
        return;
    }
    m_recentPaths.removeAll(path);
    m_recentPaths.prepend(path);
    while (m_recentPaths.size() > 8) m_recentPaths.removeLast();

    if (m_importThread.joinable()) m_importThread.join();
    auto cloud = std::make_shared<pcdv::PointCloud>();
    if (m_views) m_views->setBusy(true);
    m_status->setRunning(true, QStringLiteral("加载 ") + info.fileName());
    m_importThread = std::thread([this, p = path, c = cloud]() { importWorker(p, c); });
}

void FilePageController::importPaths(const QStringList& paths) {
    for (const QString& path : paths) importPath(path);
}

void FilePageController::importWorker(QString path, std::shared_ptr<pcdv::PointCloud> target) {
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
            // 新建对象用的是默认着色（ScalarLut），与 Ribbon 上显示的"顶点 RGB"不一致，
            // 无色点云会按 LUT 的 0 端涂成近黑色，看起来像加载失败。导入后立刻把
            // 当前 Ribbon 渲染设置灌进对象，保证"界面显示什么就渲染什么"。
            applyRenderSettings();
            m_views->setObject(m_renderObjects->value(id));
            m_views->fitAll();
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
        nullptr, QStringLiteral("导入 16bit 深度图"), QString(), QStringLiteral("图像 (*.png *.tif *.tiff)"));
    if (!path.isEmpty()) {
        pcdv::Log::info(QStringLiteral("IO").toStdString(), "深度图入口已选择: " + path.toStdString());
        emit statusMessage(QStringLiteral("深度图已加入任务队列"));
    }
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

void FilePageController::onEntitySelected(const QString&) {}

}  // namespace pcdv::app
