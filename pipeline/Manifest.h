#pragma once

/**
 * Manifest.h — 算法任务级清单的加载与校验（models/algorithms.manifest.json，schema pcdv.algorithms/1）。
 *
 * 借鉴 CVAT 自动标注函数契约 / FiftyOne Operator 可发现插件：清单只放 DLL 参数 schema
 * 不提供的任务级字段（风险、算力、可用后端、输入槽位、验收指标族），参数 schema 仍以
 * DLL pcdv_param_schema() 为唯一来源。阈值数字不进 manifest（唯一来源是 metrics_json）。
 *
 * validate() 用于构建期 gtest：条目集合必须恰好等于 validAlgoIds()（多一条少一条都红）；
 * acceptance.required 必须在「该家族可验收判定位白名单」内，越界或把报告位塞进 required
 * 都会失败并点出键名。
 */

#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace pcdv {

class Manifest {
public:
    /** 读取 manifest 文件。失败返回 false + err。 */
    static bool load(const QString& path, QJsonObject& out, QString* err = nullptr);

    /** 取某算法条目（未找到返回空对象）。 */
    static QJsonObject findAlgorithm(const QJsonObject& manifest, const QString& algoId);

    /** 取某算法的 acceptance 规则对象（未找到返回 {} → 判定为 no_acceptance）。 */
    static QJsonObject acceptanceFor(const QJsonObject& manifest, const QString& algoId);

    /** 取 manifest.hash.full_point_limit（缺省 2000000）。 */
    static int fullPointLimit(const QJsonObject& manifest);

    /** 取某算法的所有算法 id（按 manifest 顺序）。 */
    static QStringList algorithmIds(const QJsonObject& manifest);

    /**
     * 校验清单与 validAlgoIds() 的一致性及字段完备性。
     * 失败返回 false，err 汇总所有问题（分号分隔）。
     */
    static bool validate(const QJsonObject& manifest, const QStringList& validIds,
                         QString* err = nullptr);

    /** 家族可验收 required 键白名单（MVP 定稿口径）。 */
    static QStringList allowedRequiredKeys(const QString& family);

    /** 家族 DLL 可产出指标键（含报告位；required 之外的键不应进 acceptance.required）。 */
    static QStringList knownMetricKeys(const QString& family);
};

}  // namespace pcdv
