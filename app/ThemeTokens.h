#pragma once

/**
 * ThemeTokens.h — design-tokens.json 运行时读取（唯一事实源）。
 *
 * 加载 :/design/design-tokens.json（构建期从 design-system/ 复制），递归拍平成
 * CSS 变量名式的扁平键（如 color.cExtension.viewportBg1 → viewport-bg-1），
 * QSS 生成、RendererPalette、HudStyle 全部经此取值——禁止硬编码颜色。
 */

#include <QColor>
#include <QJsonObject>
#include <QString>
#include <QVariantMap>

namespace pcdv::app {

class ThemeTokens {
public:
    static ThemeTokens& instance();

    /** 从 QRC 加载；重复调用幂等。失败返回 false。 */
    bool load();
    bool isLoaded() const { return m_loaded; }

    /** 取原始字符串值（已展开 {token.path} 引用）；缺失返回空串。 */
    QString value(const QString& cssName) const;
    QColor color(const QString& cssName) const;
    /** '280px' → 280；'150ms' → 150；无单位数值原样返回。 */
    double number(const QString& cssName) const;

    void setReducedMotion(bool reduced) { m_reducedMotion = reduced; }
    bool reducedMotion() const { return m_reducedMotion; }
    QString motion(const QString& cssName) const;  // reduced-motion 时 0ms（缺陷脉冲除外）

private:
    ThemeTokens() = default;
    void flatten(const QJsonObject& obj, const QString& prefix, int depth = 0);
    /** 把已生成的 CSS 变量名同时登记到代码里沿用的契约别名。 */
    void insertWithAliases(const QString& cssName, const QString& resolved);
    static QString kebab(const QString& text);
    static QString categoryPrefix(const QString& path);
    static QString resolveReferences(const QString& raw);

    QVariantMap m_values;
    QString m_error;
    bool m_loaded = false;
    bool m_reducedMotion = false;
};

}  // namespace pcdv::app
