#include "StatusBarWidget.h"

#include "Icons.h"
#include "ThemeTokens.h"

#include <QFont>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QStyle>

namespace pcdv::app {

StatusBarWidget::StatusBarWidget(QWidget* parent) : QStatusBar(parent) {
    const ThemeTokens& t = ThemeTokens::instance();
    const int iconSize = Icons::size(QStringLiteral("icon-inline"));
    const auto makeSep = [this]() {
        auto* sep = new QLabel(QStringLiteral("|"), this);
        sep->setObjectName(QStringLiteral("statusSep"));
        return sep;
    };

    m_lamp = new QLabel(this);
    m_lamp->setPixmap(Icons::get(QStringLiteral("circle-check"), iconSize,
                                 QStringLiteral("success")).pixmap(iconSize));
    // 日志条左侧语义圆点：默认灰、失败红、成功绿（QSS 按 objectName 切换）。
    m_logDot = new QLabel(this);
    m_logDot->setObjectName(QStringLiteral("logDot"));
    const int dotSize = qMax(4, iconSize / 2);
    m_logDot->setFixedSize(dotSize, dotSize);
    m_mode = new QLabel(QStringLiteral("就绪"), this);
    m_mode->setObjectName(QStringLiteral("statusLog"));
    // 状态文案长度不可控（算法摘要/导出路径）：忽略 sizeHint 横向最小宽度，
    // 否则一条长消息会把整个主窗口最小宽度顶大（实测 1600→1935 逻辑像素）。
    m_mode->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_mode->setMinimumWidth(0);
    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 100);
    m_progress->setValue(0);
    m_progress->setFixedWidth(160);
    m_coord = new QLabel(QStringLiteral("X —  Y —  Z — mm"), this);
    m_coord->setObjectName(QStringLiteral("statusCoord"));
    m_stats = new QLabel(QStringLiteral("点云 0 · 顶点 0 · 面片 0"), this);
    m_stats->setObjectName(QStringLiteral("statusStats"));
    m_backend = new QLabel(QStringLiteral("后端 —"), this);
    m_gpu = new QLabel(QStringLiteral("显存 —"), this);
    m_fps = new QLabel(QStringLiteral("FPS —"), this);
    // 详细 Tooltip：把分块信息的可解释性补齐。
    m_coord->setToolTip(QStringLiteral("鼠标在视口参考平面上的世界坐标（单位 mm）"));
    m_stats->setToolTip(QStringLiteral("当前场景中的点云实体数 / 顶点总数 / 三角面片数"));
    m_backend->setToolTip(QStringLiteral("当前推理后端及其就绪状态"));
    m_gpu->setToolTip(QStringLiteral("GPU 显存占用；无可用 GPU 时显示 CPU 模式"));
    m_fps->setToolTip(QStringLiteral("视口实时渲染帧率"));
    // 就绪态不显示 0% 进度条：隐藏它，只在任务运行时出现。
    m_progress->setVisible(false);

    addWidget(m_lamp);
    addWidget(m_logDot);
    addWidget(m_mode);
    addWidget(m_progress);
    addPermanentWidget(m_coord);
    addPermanentWidget(makeSep());
    addPermanentWidget(m_stats);
    addPermanentWidget(makeSep());
    addPermanentWidget(m_backend);
    addPermanentWidget(makeSep());
    addPermanentWidget(m_gpu);
    addPermanentWidget(makeSep());
    addPermanentWidget(m_fps);
    setFixedHeight(static_cast<int>(t.number(QStringLiteral("statusbar-height"))));
}

void StatusBarWidget::setRunning(bool running, const QString& taskName) {
    const int iconSize = Icons::size(QStringLiteral("icon-inline"));
    m_lamp->setPixmap(Icons::get(running ? QStringLiteral("loader") : QStringLiteral("circle-check"),
                                 iconSize, running ? QStringLiteral("warn")
                                                   : QStringLiteral("success")).pixmap(iconSize));
    if (!taskName.isEmpty()) m_mode->setText(taskName);
    // 只在真正跑任务时显示进度条；就绪时保留"就绪"文字，不显示孤零零的 0%。
    m_progress->setVisible(running);
    if (!running) {
        m_progress->setValue(0);
        if (m_mode->text().isEmpty()) m_mode->setText(QStringLiteral("就绪"));
    }
}

void StatusBarWidget::setProgress(int percent) {
    m_progress->setValue(qBound(0, percent, 100));
}

void StatusBarWidget::setBackend(const QString& id, const BackendView& view) {
    m_backendId = id;
    const int iconSize = Icons::size(QStringLiteral("icon-inline"));
    const QString icon = view.ready ? BackendStatusSource::iconName(id)
                                    : QStringLiteral("triangle-alert");
    const QString color = view.ready ? QStringLiteral("success") : QStringLiteral("warn");
    m_lamp->setPixmap(Icons::get(icon, iconSize, color).pixmap(iconSize));
    m_backend->setText(BackendStatusSource::statusText(id, view));
    m_backend->setToolTip(view.ready ? QStringLiteral("就绪") : view.reason);
}

void StatusBarWidget::setGpu(const GpuSnapshot& snapshot) {
    if (!snapshot.available) {
        m_gpu->setText(QStringLiteral("设备 CPU"));
        return;
    }
    m_gpu->setText(QStringLiteral("显存 %1/%2 GB")
                       .arg(snapshot.usedMb / 1024.0, 0, 'f', 1)
                       .arg(snapshot.totalMb / 1024.0, 0, 'f', 1));
    m_gpu->setToolTip(snapshot.name);
}

void StatusBarWidget::setFps(double fps) {
    m_fps->setText(QStringLiteral("FPS %1").arg(fps, 0, 'f', 0));
}

void StatusBarWidget::setModeText(const QString& text) {
    const QString lower = text.toLower();
    const bool failed = lower.contains(QStringLiteral("失败")) ||
                        lower.contains(QStringLiteral("错误")) ||
                        lower.contains(QStringLiteral("error"));
    const bool succeeded = !failed &&
                           (lower.contains(QStringLiteral("完成")) ||
                            lower.contains(QStringLiteral("成功")));
    m_logDot->setObjectName(failed ? QStringLiteral("logDotError")
                                   : succeeded ? QStringLiteral("logDotSuccess")
                                               : QStringLiteral("logDot"));
    m_mode->setObjectName(failed ? QStringLiteral("statusLogError")
                                 : succeeded ? QStringLiteral("statusLogSuccess")
                                             : QStringLiteral("statusLog"));
    m_mode->setText(text);
    // 过长文案在状态栏按可用宽度裁切显示，完整文本放 Tooltip（不改变窗口宽度）。
    m_mode->setToolTip(text);
    // objectName 变更需重新 polish，否则 QSS 不会按新选择器重绘。
    m_logDot->style()->unpolish(m_logDot);
    m_logDot->style()->polish(m_logDot);
    m_mode->style()->unpolish(m_mode);
    m_mode->style()->polish(m_mode);
}

void StatusBarWidget::setCursorWorld(double x, double y, double z) {
    m_coord->setText(QStringLiteral("X %1  Y %2  Z %3 mm")
                         .arg(x, 0, 'f', 1)
                         .arg(y, 0, 'f', 1)
                         .arg(z, 0, 'f', 1));
}

void StatusBarWidget::setSceneStats(quint64 points, quint64 faces, int entities) {
    const QLocale locale(QLocale::C);
    m_stats->setText(QStringLiteral("点云 %1 · 顶点 %2 · 面片 %3")
                         .arg(entities)
                         .arg(locale.toString(static_cast<qulonglong>(points)))
                         .arg(locale.toString(static_cast<qulonglong>(faces))));
}

}  // namespace pcdv::app
