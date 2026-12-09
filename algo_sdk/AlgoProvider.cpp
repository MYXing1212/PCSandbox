#include "AlgoProvider.h"

#include "Log.h"

#include <QByteArray>
#include <QDir>

namespace pcdv {

bool AlgoProvider::load(const QString& dllPath, QString& errText) {
    m_lib = std::make_unique<QLibrary>(dllPath);
    m_lib->setLoadHints(QLibrary::LoadHint(0x2));  // PreventUnloadHint：DLL 生命周期内驻留
    if (!m_lib->load()) {
        errText = QString("加载 %1 失败: %2").arg(dllPath, m_lib->errorString());
        m_lib.reset();
        return false;
    }

    auto abiFn = reinterpret_cast<uint32_t (*)()>(m_lib->resolve("pcdv_algo_abi_version"));
    auto idFn = reinterpret_cast<const char* (*)()>(m_lib->resolve("pcdv_provider_id"));
    if (!abiFn || !idFn) {
        errText = QString("%1 缺少契约导出函数（pcdv_algo_abi_version/pcdv_provider_id）").arg(dllPath);
        m_lib->unload();
        m_lib.reset();
        return false;
    }
    const uint32_t abi = abiFn();
    if (abi != PCDV_ALGO_ABI_VERSION) {
        errText = QString("%1 ABI 版本不符（DLL=%2，主程序=%3）")
                      .arg(dllPath).arg(abi).arg(PCDV_ALGO_ABI_VERSION);
        m_lib->unload();
        m_lib.reset();
        return false;
    }
    m_providerId = QString::fromUtf8(idFn());
    m_dllPath = dllPath;
    m_loaded = true;
    Log::info("AlgoProvider", "已加载 " + m_providerId.toStdString() + " (" +
                                  QDir::toNativeSeparators(dllPath).toStdString() + ")");
    return true;
}

QString AlgoProvider::listAlgorithmsJson() const {
    if (!m_loaded) return QString();
    auto fn = reinterpret_cast<const char* (*)()>(m_lib->resolve("pcdv_list_algorithms"));
    if (!fn) return QString();
    const char* s = fn();
    return s ? QString::fromUtf8(s) : QString();
}

QString AlgoProvider::paramSchema(const QString& algoId) const {
    if (!m_loaded) return QString();
    auto fn = reinterpret_cast<const char* (*)(const char*)>(m_lib->resolve("pcdv_param_schema"));
    if (!fn) return QString();
    const QByteArray id = algoId.toUtf8();
    const char* s = fn(id.constData());
    return s ? QString::fromUtf8(s) : QString();
}

PcdvStatus AlgoProvider::execute(const PcdvAlgoRequest* req, PcdvAlgoOutput* out) const {
    if (!m_loaded || !req || !out) return PCDV_ERR_INVALID_ARG;
    auto fn = reinterpret_cast<PcdvStatus (*)(const PcdvAlgoRequest*, PcdvAlgoOutput*)>(
        m_lib->resolve("pcdv_algo_execute"));
    if (!fn) return PCDV_ERR_EXEC_FAILED;
    return fn(req, out);
}

void AlgoProvider::freeOutput(PcdvAlgoOutput* out) const {
    if (!m_loaded || !out) return;
    auto fn = reinterpret_cast<void (*)(PcdvAlgoOutput*)>(m_lib->resolve("pcdv_algo_free_output"));
    if (fn) fn(out);
}

PcdvStatus AlgoProvider::selftest(const QString& modelDir, QString& report) const {
    report.clear();
    if (!m_loaded) return PCDV_ERR_EXEC_FAILED;
    auto fn = reinterpret_cast<PcdvStatus (*)(const char*, char*, size_t)>(
        m_lib->resolve("pcdv_provider_selftest"));
    if (!fn) return PCDV_ERR_EXEC_FAILED;
    QByteArray buf(4096, '\0');
    const QByteArray md = modelDir.toUtf8();
    const PcdvStatus st = fn(md.constData(), buf.data(), static_cast<size_t>(buf.size()));
    report = QString::fromUtf8(buf);
    return st;
}

}  // namespace pcdv
