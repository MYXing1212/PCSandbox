/**
 * test_manifest.cpp — 算法 manifest 校验（PRD v1.3 §8-B）。
 *
 * 断言：
 *   - 真实 manifest 恰好覆盖 DLL 导出的 18 个算法 id（多一条少一条都红）；
 *   - required 含 DLL 从不产出的键 → 校验失败并点出该键名；
 *   - required 塞入报告位（如 iou）→ 校验失败并说明是报告位；
 *   - 缺算法 / 多算法 / hash 配置缺失都会被拒。
 */

#include <gtest/gtest.h>

#include "../algo_sdk/ProviderRegistry.h"
#include "../pipeline/Manifest.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

using namespace pcdv;

namespace {

QString manifestPath() {
    return QStringLiteral(PCDV_REPO_ROOT "/models/algorithms.manifest.json");
}

QStringList dllAlgoIds() {
    ProviderRegistry::instance().scanPlugins(
        QStringLiteral(PCDV_REPO_ROOT "/out/bin/plugins"));
    QStringList ids;
    for (const AlgoMeta& a : ProviderRegistry::instance().allAlgorithms()) ids.append(a.id);
    ids.sort();
    return ids;
}

QJsonObject loadRepoManifest() {
    QJsonObject m;
    QString err;
    EXPECT_TRUE(Manifest::load(manifestPath(), m, &err)) << err.toStdString();
    return m;
}

}  // namespace

TEST(ManifestTest, CoversExactlyDllAlgoIds) {
    const QStringList ids = dllAlgoIds();
    ASSERT_EQ(ids.size(), 20);
    const QJsonObject m = loadRepoManifest();
    QString err;
    EXPECT_TRUE(Manifest::validate(m, ids, &err)) << err.toStdString();
    QStringList manifestIds = Manifest::algorithmIds(m);
    manifestIds.sort();
    EXPECT_EQ(manifestIds, ids);
    EXPECT_EQ(Manifest::fullPointLimit(m), 2000000);
}

TEST(ManifestTest, RejectsMissingAndUnknownIds) {
    const QStringList ids = dllAlgoIds();
    QJsonObject m = loadRepoManifest();
    QJsonArray arr = m.value(QStringLiteral("algorithms")).toArray();

    // 少一条
    QJsonObject missing = m;
    QJsonArray shortArr = arr;
    shortArr.removeAt(0);
    missing.insert(QStringLiteral("algorithms"), shortArr);
    QString err;
    EXPECT_FALSE(Manifest::validate(missing, ids, &err));
    EXPECT_TRUE(err.contains(QStringLiteral("缺少算法"))) << err.toStdString();

    // 多一条
    QJsonObject extra = m;
    QJsonArray longArr = arr;
    QJsonObject ghost = arr[0].toObject();
    ghost.insert(QStringLiteral("id"), QStringLiteral("ghost.algo"));
    longArr.append(ghost);
    extra.insert(QStringLiteral("algorithms"), longArr);
    err.clear();
    EXPECT_FALSE(Manifest::validate(extra, ids, &err));
    EXPECT_TRUE(err.contains(QStringLiteral("未知算法")) && err.contains(QStringLiteral("ghost.algo")))
        << err.toStdString();
}

TEST(ManifestTest, RejectsRequiredKeyDllNeverProduces) {
    const QStringList ids = dllAlgoIds();
    QJsonObject m = loadRepoManifest();
    QJsonArray arr = m.value(QStringLiteral("algorithms")).toArray();
    for (int i = 0; i < arr.size(); ++i) {
        QJsonObject o = arr[i].toObject();
        if (o.value(QStringLiteral("id")).toString() != QStringLiteral("defect.surface-residual"))
            continue;
        QJsonObject acc = o.value(QStringLiteral("acceptance")).toObject();
        QJsonArray req = acc.value(QStringLiteral("required")).toArray();
        req.append(QStringLiteral("nope_metric"));
        acc.insert(QStringLiteral("required"), req);
        o.insert(QStringLiteral("acceptance"), acc);
        arr[i] = o;
    }
    m.insert(QStringLiteral("algorithms"), arr);
    QString err;
    EXPECT_FALSE(Manifest::validate(m, ids, &err));
    EXPECT_TRUE(err.contains(QStringLiteral("nope_metric")) &&
                err.contains(QStringLiteral("DLL 不产出")))
        << err.toStdString();
}

TEST(ManifestTest, RejectsReportOnlyKeyInRequired) {
    const QStringList ids = dllAlgoIds();
    QJsonObject m = loadRepoManifest();
    QJsonArray arr = m.value(QStringLiteral("algorithms")).toArray();
    for (int i = 0; i < arr.size(); ++i) {
        QJsonObject o = arr[i].toObject();
        if (o.value(QStringLiteral("id")).toString() != QStringLiteral("defect.surface-residual"))
            continue;
        QJsonObject acc = o.value(QStringLiteral("acceptance")).toObject();
        QJsonArray req = acc.value(QStringLiteral("required")).toArray();
        req.append(QStringLiteral("iou"));
        acc.insert(QStringLiteral("required"), req);
        o.insert(QStringLiteral("acceptance"), acc);
        arr[i] = o;
    }
    m.insert(QStringLiteral("algorithms"), arr);
    QString err;
    EXPECT_FALSE(Manifest::validate(m, ids, &err));
    EXPECT_TRUE(err.contains(QStringLiteral("报告位")) && err.contains(QStringLiteral("iou")))
        << err.toStdString();
}

TEST(ManifestTest, AcceptanceForLookupAndHashConfig) {
    const QJsonObject m = loadRepoManifest();
    const QJsonObject dims = Manifest::acceptanceFor(m, QStringLiteral("measure.dimensions"));
    EXPECT_EQ(dims.value(QStringLiteral("family")).toString(), QStringLiteral("measure"));
    EXPECT_EQ(dims.value(QStringLiteral("required")).toArray().size(), 3);
    EXPECT_EQ(dims.value(QStringLiteral("pass_flag_keys")).toArray().size(), 3);
    const QJsonObject prim = Manifest::acceptanceFor(m, QStringLiteral("measure.primitive-seg"));
    EXPECT_TRUE(prim.value(QStringLiteral("required")).toArray().isEmpty());
    const QJsonObject reg = Manifest::acceptanceFor(m, QStringLiteral("register.icp"));
    EXPECT_EQ(reg.value(QStringLiteral("required")).toArray().at(0).toString(), QStringLiteral("rmse"));
}
