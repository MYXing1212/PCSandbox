#include "ThemeTokens.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonValue>
#include <QRegularExpression>

#include <cmath>

namespace pcdv::app {
namespace {

/**
 * 契约别名：QSS/C++/设计稿里沿用的变量名与 JSON 路径直译不一致时在此登记。
 * 只做别名，不新增任何颜色或数值——值仍来自 design-tokens.json。
 */
QString contractAlias(const QString& cssName) {
    if (cssName == QStringLiteral("icon-ribbon-large")) return QStringLiteral("icon-ribbon-lg");
    if (cssName == QStringLiteral("status-bar-height")) return QStringLiteral("statusbar-height");
    if (cssName == QStringLiteral("fg2")) return QStringLiteral("fg-2");
    if (cssName == QStringLiteral("viewport-bg1")) return QStringLiteral("viewport-bg-1");
    if (cssName == QStringLiteral("viewport-bg2")) return QStringLiteral("viewport-bg-2");
    if (cssName == QStringLiteral("tracking-all-caps")) return QStringLiteral("tracking-caps");
    return QString();
}

}  // namespace

ThemeTokens& ThemeTokens::instance() {
    static ThemeTokens instance;
    return instance;
}

QString ThemeTokens::kebab(const QString& text) {
    QString out;
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        // 字母→大写 与 字母→数字 都要断词：fg2 → fg-2、viewportBg1 → viewport-bg-1。
        // 历史实现只处理大写，导致 fg-2 / viewport-bg-1 / viewport-bg-2 全部缺失。
        const bool breakBefore = i > 0 && (c.isUpper() || c.isDigit()) && text.at(i - 1).isLetter();
        if (breakBefore) out += QLatin1Char('-');
        out += c.toLower();
    }
    return out;
}

QString ThemeTokens::categoryPrefix(const QString& path) {
    if (path.startsWith(QStringLiteral("font.family."))) return QStringLiteral("font-");
    if (path.startsWith(QStringLiteral("font.size."))) return QStringLiteral("text-");
    if (path.startsWith(QStringLiteral("font.weight."))) return QStringLiteral("weight-");
    if (path.startsWith(QStringLiteral("font.tracking."))) return QStringLiteral("tracking-");
    if (path.startsWith(QStringLiteral("font.leading."))) return QStringLiteral("leading-");
    if (path.startsWith(QStringLiteral("icon.size.")) || path.startsWith(QStringLiteral("icon.qrc")))
        return QStringLiteral("icon-");
    if (path.startsWith(QStringLiteral("space."))) return QStringLiteral("space-");
    if (path.startsWith(QStringLiteral("radius."))) return QStringLiteral("radius-");
    if (path.startsWith(QStringLiteral("motion."))) return QStringLiteral("motion-");
    if (path.startsWith(QStringLiteral("elevation."))) return QStringLiteral("elev-");
    return QString();
}

QString ThemeTokens::resolveReferences(const QString& raw) {
    QString resolved = raw;
    static const QRegularExpression ref(QStringLiteral("\\{([a-zA-Z0-9.]+)\\}"));
    // 最多展开 4 轮，兼容被引用 token 本身又是引用的情况；不猜值，缺失引用留空。
    for (int pass = 0; pass < 4; ++pass) {
        QRegularExpressionMatchIterator matches = ref.globalMatch(resolved);
        bool replaced = false;
        while (matches.hasNext()) {
            const QString p = matches.next().captured(1);
            const QString replacement = instance().value(p);
            if (replacement.isEmpty()) continue;
            resolved.replace(QLatin1Char('{') + p + QLatin1Char('}'), replacement);
            replaced = true;
        }
        if (!replaced) break;
    }
    return resolved;
}

void ThemeTokens::insertWithAliases(const QString& cssName, const QString& resolved) {
    m_values.insert(cssName, resolved);
    const QString alias = contractAlias(cssName);
    if (!alias.isEmpty()) m_values.insert(alias, resolved);
}

// NOLINTNEXTLINE(misc-no-recursion) —— 递归深度由 kMaxFlattenDepth 硬上限约束
void ThemeTokens::flatten(const QJsonObject& obj, const QString& prefix, int depth) {
    constexpr int kMaxFlattenDepth = 32;
    if (depth > kMaxFlattenDepth) return;  // 超深 token 嵌套直接忽略，避免栈溢出
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        const QString key = it.key();
        if (key.startsWith(QLatin1Char('$'))) continue;
        const QString path = prefix.isEmpty() ? key : prefix + QLatin1Char('.') + key;
        const QJsonValue v = it.value();
        if (v.isObject()) {
            if (v.toObject().contains(QStringLiteral("value"))) {
                // 标准 Design Tokens 格式：{ "value": "...", "type": "..." }
                QString raw = v.toObject().value(QStringLiteral("value")).toString();
                const QString leaf = kebab(key);
                const QString cssName = prefix.isEmpty() ? leaf : categoryPrefix(path) + leaf;
                insertWithAliases(cssName, resolveReferences(raw));
                m_values.insert(path, value(cssName));  // 兼容嵌套键查询
            } else {
                flatten(v.toObject(), path, depth + 1);
            }
        } else if (v.isString() || v.isDouble() || v.isBool()) {
            // 兼容扁平格式：{ "color": { "bg": "#14161A" } } / app/design_tokens.json。
            // 之前只认带 value 的对象节点，扁平文件会让 m_values 为空、load() 失败。
            QString raw = v.isString() ? v.toString()
                                       : (v.isBool() ? (v.toBool() ? QStringLiteral("true")
                                                                  : QStringLiteral("false"))
                                                     : QString::number(v.toDouble(), 'g', 10));
            const QString leaf = kebab(key);
            const QString cssName = prefix.isEmpty() ? leaf : categoryPrefix(path) + leaf;
            insertWithAliases(cssName, resolveReferences(raw));
            m_values.insert(path, value(cssName));
        }
    }
}

bool ThemeTokens::load() {
    if (m_loaded) return true;
    QFile f(QStringLiteral(":/design/design-tokens.json"));
    if (!f.open(QIODevice::ReadOnly)) {
        m_error = QStringLiteral("design-tokens.json 未打包进 QRC");
        return false;
    }
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        m_error = err.errorString();
        return false;
    }
    flatten(doc.object(), QString());
    // 第二遍：解析前向引用（被引用 token 在 JSON 中排在后面）与扁平文件里的引用。
    for (auto it = m_values.begin(); it != m_values.end(); ++it) {
        QString resolved = resolveReferences(it.value().toString());
        if (resolved != it.value().toString()) it.value() = resolved;
    }
    m_loaded = !m_values.isEmpty();
    return m_loaded;
}

QString ThemeTokens::value(const QString& cssName) const {
    return m_values.contains(cssName) ? m_values.value(cssName).toString() : QString();
}

QColor ThemeTokens::color(const QString& cssName) const {
    const QString raw = value(cssName);
    if (raw.isEmpty()) return QColor();  // 未注入 = 无效色，调用方不得猜色
    return QColor(raw);
}

double ThemeTokens::number(const QString& cssName) const {
    QString raw = value(cssName).trimmed();
    if (raw.isEmpty()) return 0.0;
    // Design Token 的 dimension 值带单位（如 "280px"、"24px"）。
    // MainWindow 用 number() 取 Dock 宽高；若直接 toDouble 会因 "px" 后缀失败
    // 返回 0，导致数据树/属性面板/Console 被 setFixedWidth(0) 压成不可见。
    for (const QString& unit : {QStringLiteral("px"), QStringLiteral("pt"), QStringLiteral("%")}) {
        if (raw.endsWith(unit, Qt::CaseInsensitive)) {
            raw.chop(unit.size());
            break;
        }
    }
    bool ok = false;
    const double v = raw.trimmed().toDouble(&ok);
    return ok ? v : 0.0;
}

QString ThemeTokens::motion(const QString& cssName) const {
    if (m_reducedMotion && cssName != QStringLiteral("motion-defect-pulse")) {
        return QStringLiteral("0ms");  // 缺陷脉冲承载信息，reduced-motion 下保留
    }
    const QString raw = value(cssName);
    return raw.isEmpty() ? QStringLiteral("150ms") : raw;
}

}  // namespace pcdv::app
