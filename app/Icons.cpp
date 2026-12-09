#include "Icons.h"

#include "ThemeTokens.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QRectF>
#include <QPainter>
#include <QPixmap>
#include <QSet>

#ifdef PCDV_HAVE_QT_SVG
#  include <QSvgRenderer>
#endif

namespace pcdv::app {
namespace {

const QSet<QString>& extendedNames() {
    static const QSet<QString> names{
        QStringLiteral("axis-3d"), QStringLiteral("point-cloud"),
        QStringLiteral("brain-circuit"), QStringLiteral("gauge")
    };
    return names;
}

QIcon loadSvg(const QString& path, int size, const QString& colorHex) {
#ifdef PCDV_HAVE_QT_SVG
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QIcon();
    QByteArray svg = f.readAll();
    svg.replace("currentColor", colorHex.toUtf8());
    QSvgRenderer renderer(svg);
    if (!renderer.isValid()) return QIcon();
    // Lucide SVG 自带 width=24/height=24 viewBox。若 render() 不传目标矩形，
    // 16px 图标会被按 24px 绘制后裁掉右下、32px 图标则缩在左上角留出空白——
    // 这正是"图标显示不全"的根因。必须显式缩放满目标尺寸。
    //
    // 高 DPI：按屏幕 devicePixelRatio 放大位图并回写 DPR，否则 150%/200% 缩放下
    // Qt 会把 32px 位图硬放大到 48/64px，笔画发虚、边缘被抗锯齿吃掉，看起来"缺角"。
    const qreal dpr = qApp ? qApp->devicePixelRatio() : 1.0;
    const int px = qMax(1, qRound(size * dpr));
    QPixmap pixmap(QSize(px, px));
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    renderer.render(&painter, QRectF(0.0, 0.0, static_cast<double>(px),
                                     static_cast<double>(px)));
    painter.end();
    pixmap.setDevicePixelRatio(dpr);
    QIcon icon(pixmap);
    // 同时登记 1x 版本，供非缩放场景（导出、打印预览）取用。
    QPixmap base(QSize(size, size));
    base.fill(Qt::transparent);
    QPainter bp(&base);
    bp.setRenderHint(QPainter::Antialiasing, true);
    renderer.render(&bp, QRectF(0.0, 0.0, static_cast<double>(size),
                                static_cast<double>(size)));
    bp.end();
    icon.addPixmap(base);
    return icon;
#else
    (void)colorHex;
    return QIcon(path);  // Qt 内建 SVG icon engine
#endif
}

}  // namespace

bool Icons::isExtended(const QString& name) { return extendedNames().contains(name); }

QString Icons::path(const QString& name) {
    const ThemeTokens& t = ThemeTokens::instance();
    QString prefix = isExtended(name) ? t.value("icon-qrc-extended")
                                      : t.value("icon-qrc-official");
    // design-tokens 里前缀写作 "/icons/lucide/"，但 QFile/QIcon 访问 QRC 必须带
    // 冒号（":/icons/lucide/"）。缺冒号会让所有图标静默变成空 QIcon。
    if (prefix.startsWith(QLatin1Char('/')) && !prefix.startsWith(QStringLiteral(":/"))) {
        prefix.prepend(QLatin1Char(':'));
    }
    return prefix + name + QStringLiteral(".svg");
}

int Icons::size(const QString& tokenName) {
    const double px = ThemeTokens::instance().number(tokenName);
    return px > 0.0 ? static_cast<int>(px) : 20;
}

QIcon Icons::official(const QString& name, int size, const QString& colorToken) {
    const QString hex = ThemeTokens::instance().value(colorToken);
    return loadSvg(path(name), size, hex);
}

QIcon Icons::get(const QString& name, int size, const QString& colorToken) {
    return official(name, size, colorToken);
}

QString Icons::qssUrl(const QString& name, const QString& colorToken) {
    static QHash<QString, QString> cache;
    const QString key = name + QLatin1Char('|') + colorToken;
    const auto cached = cache.constFind(key);
    if (cached != cache.constEnd()) return *cached;

    const QString hex = ThemeTokens::instance().value(colorToken);
    QString outPath;
    QFile in(path(name));
    if (in.open(QIODevice::ReadOnly)) {
        QByteArray svg = in.readAll();
        svg.replace("currentColor", hex.toUtf8());
        const QString dir = QDir(QDir::tempPath()).filePath(QStringLiteral("cloudsentry-qss"));
        QDir().mkpath(dir);
        QString color = hex;
        color.remove(QLatin1Char('#'));
        outPath = QDir(dir).filePath(name + QLatin1Char('-') + color + QStringLiteral(".svg"));
        QFile out(outPath);
        if (out.open(QIODevice::WriteOnly)) out.write(svg);
    }
    // QSS 里用正斜杠最稳，反斜杠会被当成转义。
    outPath = QDir::fromNativeSeparators(outPath);
    cache.insert(key, outPath);
    return outPath;
}

}  // namespace pcdv::app
