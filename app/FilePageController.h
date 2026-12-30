#pragma once

/**
 * FilePageController.h — 文件页签：导入/导出/视图/渲染/视口布局/主题（AC-01/02/12/13）。
 * 导入在后台线程执行，进度经 queued 信号回状态栏，UI 零阻塞。
 */

#include "RibbonSetup.h"
#include "SceneDocument.h"
#include "StatusBarWidget.h"

#include "../common/DepthImage.h"

#include "../renderer/RenderObject.h"
#include "../renderer/ViewportLayoutWidget.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <memory>
#include <thread>

namespace pcdv::app {

class FilePageController : public QObject {
    Q_OBJECT
public:
    FilePageController(RibbonSetup* ribbon, SceneDocument* document,
                       pcdv::render::ViewportLayoutWidget* views, StatusBarWidget* status,
                       QHash<QString, pcdv::render::RenderObject*>* renderObjects,
                       QObject* parent = nullptr);
    ~FilePageController() override;

    /** 文件对话框与拖放共用的导入入口；批量导入按顺序逐个加载。 */
    void importPath(const QString& path);
    void importPaths(const QStringList& paths);
    /** 深度图导入（png/tif/tiff，后台线程解码 + sidecar 标定）。 */
    void importDepthPath(const QString& path);
    /** 本次 UI 会话批次号（写入指标 CSV 的 run_id 列；run.json.session_id 与其同值）。 */
    QString sessionId() const { return m_sessionId; }

public slots:
    void importPointCloud();
    void importDepthImage();
    void exportCloud();
    void exportMetrics();
    void applyViewPreset();
    void applyLayout();
    void applyTheme();
    void applyRenderSettings();
    void toggleCameraLink();
    void showRecentFiles();
    void onEntitySelected(const QString& id);

signals:
    void statusMessage(const QString& text);
    void importFinished(bool ok);

private:
    void importWorker(const QString& path, const std::shared_ptr<pcdv::PointCloud>& target);
    void onImportFinished(bool ok, const QString& name, const QString& error);

    RibbonSetup* m_ribbon = nullptr;
    SceneDocument* m_document = nullptr;
    pcdv::render::ViewportLayoutWidget* m_views = nullptr;
    StatusBarWidget* m_status = nullptr;
    QHash<QString, pcdv::render::RenderObject*>* m_renderObjects = nullptr;
    std::thread m_importThread;
    std::thread m_depthThread;
    QString m_depthEntityId;
    QStringList m_recentPaths;
    QString m_sessionId;   // 本次 UI 会话批次号，写入指标 CSV 的 run_id 列
};

}  // namespace pcdv::app
