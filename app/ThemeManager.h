#pragma once

/**
 * ThemeManager.h — SARibbon 暗色 + 全局 QSS Token 注入（架构 §2.4 双层机制）。
 * 原生层由 SARibbon RibbonThemeDark 打底；此处生成运行时 QSS 覆盖细节，
 * 并向渲染层/HUD 注入 RendererPalette/HudStyle——全链路零硬编码颜色。
 */

#include "../renderer/HudOverlay.h"
#include "../renderer/Palette.h"
#include "ThemeTokens.h"

#include <QString>
#include <QStringList>

namespace pcdv::app {

class ThemeManager {
public:
    static ThemeManager& instance();
    /** main() 最早调用；失败返回 false（缺 Token 时宁可不启动）。 */
    bool initialize();
    bool isReady() const { return m_ready; }

    void applyToApplication();
    QString stylesheet() const;

    pcdv::render::RendererPalette rendererPalette() const;
    pcdv::render::HudStyle hudStyle() const;

    QString iconPath(const QString& name) const;  // 语义名 → QRC 路径
    QString fontFamily(const QString& kind) const;

private:
    ThemeManager() = default;
    /** font-family/size/weight 分列声明——Qt QSS 的 font 简写不接受逗号字体列表。 */
    QString fontDecl(const QString& sizeToken, const QString& weightToken, bool mono) const;
    void appendControlRules(QStringList& qss) const;
    void appendRibbonRules(QStringList& qss) const;

    bool m_ready = false;
};

}  // namespace pcdv::app
