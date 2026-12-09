#pragma once

/**
 * Icons.h — 全项目唯一图标入口（Lucide 单一库，P0-1）。
 *
 * 语义名（design-tokens.json 的 icon.semantic.*）→ QRC 资源；
 * 尺寸只取 Token 的 16/20/24/32；颜色取 Token 的 fg/fg-2/accent 并注入
 * SVG 的 currentColor（有 QtSvg 时预处理，无则回退 QIcon 直接加载）。
 * 业务代码禁止直接写图标路径，更禁止 emoji 顶替。
 */

#include <QIcon>
#include <QString>

namespace pcdv::app {

class Icons {
public:
    /** 语义名如 folder-open / axis-3d / brain-circuit。 */
    static QIcon get(const QString& name, int size = 20,
                     const QString& colorToken = QStringLiteral("fg-2"));
    /** 直接按 Lucide 官方名取图标（用于表格等批量场景）。 */
    static QIcon official(const QString& name, int size = 20,
                          const QString& colorToken = QStringLiteral("fg-2"));
    static bool isExtended(const QString& name);
    static QString path(const QString& name);
    static int size(const QString& tokenName);  // icon-inline/button/standalone/ribbon-lg
    /**
     * 给 QSS 用的图标 URL：QSS 的 image:url() 不能走 Icons::get 的着色流程，
     * 直接引用 currentColor 的 SVG 会被渲染成黑色（深色主题下等于隐形）。
     * 这里把着色后的 SVG 落到临时目录并返回 url() 可用的路径（同色同图有缓存）。
     */
    static QString qssUrl(const QString& name, const QString& colorToken);
};

}  // namespace pcdv::app
