#include "Manifest.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

namespace pcdv {

bool Manifest::load(const QString& path, QJsonObject& out, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (err) *err = QStringLiteral("无法读取 manifest：") + path;
        return false;
    }
    QJsonParseError pe{};
    const QJsonDocument jd = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !jd.isObject()) {
        if (err) *err = QStringLiteral("manifest 不是合法 JSON 对象：") + path;
        return false;
    }
    out = jd.object();
    return true;
}

QJsonObject Manifest::findAlgorithm(const QJsonObject& manifest, const QString& algoId) {
    for (const QJsonValue& v : manifest.value(QStringLiteral("algorithms")).toArray()) {
        const QJsonObject o = v.toObject();
        if (o.value(QStringLiteral("id")).toString() == algoId) return o;
    }
    return {};
}

QJsonObject Manifest::acceptanceFor(const QJsonObject& manifest, const QString& algoId) {
    const QJsonObject algo = findAlgorithm(manifest, algoId);
    return algo.value(QStringLiteral("acceptance")).toObject();
}

int Manifest::fullPointLimit(const QJsonObject& manifest) {
    const QJsonObject h = manifest.value(QStringLiteral("hash")).toObject();
    const int v = h.value(QStringLiteral("full_point_limit")).toInt(2000000);
    return v > 0 ? v : 2000000;
}

QStringList Manifest::algorithmIds(const QJsonObject& manifest) {
    QStringList ids;
    for (const QJsonValue& v : manifest.value(QStringLiteral("algorithms")).toArray())
        ids.append(v.toObject().value(QStringLiteral("id")).toString());
    return ids;
}

QStringList Manifest::allowedRequiredKeys(const QString& family) {
    if (family == QStringLiteral("defect"))
        return {QStringLiteral("precision"), QStringLiteral("recall"), QStringLiteral("f1")};
    if (family == QStringLiteral("denoise")) return {QStringLiteral("chamfer")};
    if (family == QStringLiteral("register")) return {QStringLiteral("rmse")};
    if (family == QStringLiteral("measure"))
        return {QStringLiteral("aabb_x_dev"), QStringLiteral("aabb_y_dev"),
                QStringLiteral("aabb_z_dev")};
    return {};
}

QStringList Manifest::knownMetricKeys(const QString& family) {
    if (family == QStringLiteral("defect"))
        return {QStringLiteral("precision"), QStringLiteral("recall"), QStringLiteral("f1"),
                QStringLiteral("instance_recall"), QStringLiteral("iou"), QStringLiteral("auc"),
                QStringLiteral("recall_c0"), QStringLiteral("recall_c1")};
    if (family == QStringLiteral("denoise"))
        return {QStringLiteral("chamfer"), QStringLiteral("p2p_mse"), QStringLiteral("point_ratio"),
                QStringLiteral("outlier_precision"), QStringLiteral("outlier_recall"),
                QStringLiteral("outlier_f1")};
    if (family == QStringLiteral("register"))
        return {QStringLiteral("rmse"), QStringLiteral("overlap"), QStringLiteral("rre"),
                QStringLiteral("rte"), QStringLiteral("quality_score"),
                QStringLiteral("inlier_rmse")};
    if (family == QStringLiteral("measure"))
        return {QStringLiteral("aabb_x_dev"), QStringLiteral("aabb_y_dev"),
                QStringLiteral("aabb_z_dev"), QStringLiteral("thickness"),
                QStringLiteral("flatness"), QStringLiteral("planes"),
                QStringLiteral("inlier_ratio")};
    return {};
}

bool Manifest::validate(const QJsonObject& manifest, const QStringList& validIds, QString* err) {
    QStringList problems;
    const QString schema = manifest.value(QStringLiteral("schema")).toString();
    if (schema != QStringLiteral("pcdv.algorithms/1"))
        problems.append(QStringLiteral("schema 应为 pcdv.algorithms/1，实际：") + schema);

    const QJsonArray arr = manifest.value(QStringLiteral("algorithms")).toArray();
    QStringList seen;
    QStringList dup;
    for (const QJsonValue& v : arr) {
        if (!v.isObject()) {
            problems.append(QStringLiteral("algorithms 存在非对象条目"));
            continue;
        }
        const QJsonObject o = v.toObject();
        const QString id = o.value(QStringLiteral("id")).toString();
        if (id.isEmpty()) {
            problems.append(QStringLiteral("算法条目缺少 id"));
            continue;
        }
        if (seen.contains(id)) dup.append(id);
        seen.append(id);

        for (const QString& field : {QStringLiteral("name"), QStringLiteral("kind"),
                                     QStringLiteral("type"), QStringLiteral("cost"),
                                     QStringLiteral("description")}) {
            if (o.value(field).toString().trimmed().isEmpty())
                problems.append(QStringLiteral("%1 缺字段 %2").arg(id, field));
        }
        const QString risk = o.value(QStringLiteral("risk")).toString();
        if (risk != QStringLiteral("read") && risk != QStringLiteral("write") &&
            risk != QStringLiteral("destructive"))
            problems.append(QStringLiteral("%1 的 risk 非法：%2").arg(id, risk));
        if (!o.value(QStringLiteral("backends")).isArray() ||
            o.value(QStringLiteral("backends")).toArray().isEmpty())
            problems.append(QStringLiteral("%1 缺 backends 数组").arg(id));
        if (!o.value(QStringLiteral("inputs")).isArray() || o.value(QStringLiteral("inputs")).toArray().isEmpty())
            problems.append(QStringLiteral("%1 缺 inputs 数组").arg(id));
        if (!o.value(QStringLiteral("needs_secondary")).isBool())
            problems.append(QStringLiteral("%1 缺 needs_secondary 布尔").arg(id));
        const QString fb = o.value(QStringLiteral("fallback")).toString();
        if (!fb.isEmpty() && !validIds.contains(fb))
            problems.append(QStringLiteral("%1 的 fallback 指向未知算法：%2").arg(id, fb));

        const QJsonObject acc = o.value(QStringLiteral("acceptance")).toObject();
        if (acc.isEmpty()) {
            problems.append(QStringLiteral("%1 缺 acceptance 对象").arg(id));
            continue;
        }
        const QString family = acc.value(QStringLiteral("family")).toString();
        const QString policy = acc.value(QStringLiteral("unknown_policy")).toString();
        if (policy != QStringLiteral("unknown"))
            problems.append(QStringLiteral("%1 的 unknown_policy 仅支持 unknown，实际：%2").arg(id, policy));
        if (!acc.value(QStringLiteral("required")).isArray())
            problems.append(QStringLiteral("%1 的 acceptance.required 必须是数组").arg(id));
        const QStringList allowed = allowedRequiredKeys(family);
        const QStringList known = knownMetricKeys(family);
        const QStringList reqs = [&]() {
            QStringList l;
            for (const QJsonValue& rv : acc.value(QStringLiteral("required")).toArray())
                l.append(rv.toString());
            return l;
        }();
        for (const QString& k : reqs) {
            bool knownKey = known.contains(k);
            if (!knownKey && family == QStringLiteral("defect") &&
                k.startsWith(QStringLiteral("recall_c")))
                knownKey = true;  // recall_c<k> 模式
            if (!knownKey) {
                problems.append(QStringLiteral("%1 的 acceptance.required 含 DLL 不产出的指标键：%2")
                                    .arg(id, k));
            } else if (!allowed.contains(k)) {
                problems.append(QStringLiteral("%1 的 acceptance.required 含报告位（不应进 required）：%2")
                                    .arg(id, k));
            }
        }
        const QJsonArray pf = acc.value(QStringLiteral("pass_flag_keys")).toArray();
        for (const QJsonValue& pv : pf) {
            const QString k = pv.toString();
            if (!reqs.contains(k))
                problems.append(QStringLiteral("%1 的 pass_flag_keys 键未出现在 required：%2").arg(id, k));
        }
        if (reqs.isEmpty() && !pf.isEmpty())
            problems.append(QStringLiteral("%1 无 required 却有 pass_flag_keys").arg(id));
    }

    for (const QString& d : dup)
        if (!problems.contains(d)) problems.append(QStringLiteral("算法条目重复：") + d);
    if (dup.isEmpty()) {
        for (const QString& id : validIds)
            if (!seen.contains(id)) problems.append(QStringLiteral("manifest 缺少算法：") + id);
        for (const QString& id : seen)
            if (!validIds.contains(id)) problems.append(QStringLiteral("manifest 含未知算法：") + id);
    }

    const QJsonObject hashObj = manifest.value(QStringLiteral("hash")).toObject();
    if (hashObj.isEmpty())
        problems.append(QStringLiteral("缺 hash 配置块（full_point_limit）"));
    else if (hashObj.value(QStringLiteral("full_point_limit")).toInt(0) <= 0)
        problems.append(QStringLiteral("hash.full_point_limit 必须为正整数"));

    if (!problems.isEmpty()) {
        if (err) *err = problems.join(QStringLiteral("；"));
        return false;
    }
    return true;
}

}  // namespace pcdv
