#pragma once

/**
 * ProviderRegistry.h — 主程序侧：plugins/ 扫描、算法元信息聚合（ARCHITECTURE §4.5）。
 *
 * 启动流程：扫描 plugins/*.dll → QLibrary::load → 校验 ABI + provider_id
 * → 解析 list_algorithms → 聚合为全局算法目录（Ribbon 算法下拉框数据源）。
 */

#include "AlgoProvider.h"

#include <QList>
#include <QString>
#include <memory>

namespace pcdv {

/** 单个算法的元信息（pcdv_list_algorithms 元素，§4.3 schema）。 */
struct AlgoMeta {
    QString id;                 // "denoise.dmrdenoise" 等，见 SPEC §5.3 六 id
    QString name;               // 显示名
    QString kind;               // denoise | register | defect
    QString type;               // dl | classic
    QString description;
    QString backend;            // ort | torch | none
    bool needsSecondary = false;
    QString paramSchemaRef;
    QString modelDir;           // models/ 下相对目录
    QString providerDll;        // 来源 DLL 路径
    QStringList metrics;        // 输出指标 key 列表
    QString paramSchemaJson;    // 惰性拉取缓存
};

class ProviderRegistry {
public:
    static ProviderRegistry& instance();

    /** 扫描 pluginsDir 下 pcdv_*.dll 并加载（启动时一次；训练完成后可重扫 selftest）。 */
    void scanPlugins(const QString& pluginsDir);

    /** 按 kind 过滤的算法目录（Ribbon 下拉框数据源）。 */
    QList<AlgoMeta> algorithmsByKind(const QString& kind) const;
    const QList<AlgoMeta>& allAlgorithms() const { return m_algos; }

    /** 查找算法元信息（nullptr = 不存在）。 */
    const AlgoMeta* findAlgorithm(const QString& algoId) const;

    /** 取算法参数 schema（惰性向 DLL 拉取并缓存）。 */
    QString paramSchema(const QString& algoId);

    /** 启动自检：对全部 Provider 调 selftest，报告文本聚合返回（进 Console）。 */
    QString runSelftests(const QString& modelDir);

    /** 找算法所属 Provider（用于 execute 路由）。 */
    std::shared_ptr<AlgoProvider> providerFor(const QString& algoId) const;

private:
    ProviderRegistry() = default;

    QList<std::shared_ptr<AlgoProvider>> m_providers;
    QList<AlgoMeta> m_algos;
};

}  // namespace pcdv
