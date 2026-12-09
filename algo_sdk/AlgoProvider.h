#pragma once

/**
 * AlgoProvider.h — 主程序侧：QLibrary 加载单个算法 DLL（ARCHITECTURE §2.2）。
 *
 * 职责：加载 plugins/ 下一个 pcdv_*.dll，校验 ABI，包装 7 个契约函数为
 * 类型安全调用。所有失败以 PcdvStatus/bool 返回，绝不抛异常跨界（§11.2）。
 * 本类属于主程序侧加载器（Qt 依赖）；三个算法 DLL 本身不链接本文件产物。
 */

#include "PcdvAlgoApi.h"

#include <QLibrary>
#include <QString>
#include <memory>

namespace pcdv {

class AlgoProvider {
public:
    AlgoProvider() = default;
    ~AlgoProvider() = default;

    AlgoProvider(const AlgoProvider&) = delete;
    AlgoProvider& operator=(const AlgoProvider&) = delete;

    /** 加载并校验 DLL（abi_version + provider_id）。失败返回 false，errText 进 Console WARN。 */
    bool load(const QString& dllPath, QString& errText);

    bool isLoaded() const { return m_loaded; }
    QString providerId() const { return m_providerId; }
    QString dllPath() const { return m_dllPath; }

    /** pcdv_list_algorithms() 原文（JSON 数组）。 */
    QString listAlgorithmsJson() const;

    /** pcdv_param_schema(algoId) 原文。失败返回空串。 */
    QString paramSchema(const QString& algoId) const;

    /** 同步执行（工作线程调用）。 */
    PcdvStatus execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out) const;

    /** 释放输出（主程序侧唯一合法释放通道，§11.6）。 */
    void freeOutput(PcdvAlgoOutput* out) const;

    /** 启动自检（modelDir = models/ 根；报告文本写入 report）。 */
    PcdvStatus selftest(const QString& modelDir, QString& report) const;

private:
    std::unique_ptr<QLibrary> m_lib;
    bool m_loaded = false;
    QString m_providerId;
    QString m_dllPath;
};

}  // namespace pcdv
