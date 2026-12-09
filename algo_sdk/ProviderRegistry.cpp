#include "ProviderRegistry.h"

#include "Log.h"

#include <QDir>
#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

namespace pcdv {

ProviderRegistry& ProviderRegistry::instance() {
    static ProviderRegistry reg;
    return reg;
}

void ProviderRegistry::scanPlugins(const QString& pluginsDir) {
    m_providers.clear();
    m_algos.clear();

    QDir dir(pluginsDir);
    if (!dir.exists()) {
        Log::warn("ProviderRegistry", "plugins 目录不存在: " + pluginsDir.toStdString());
        return;
    }

    const QStringList entries = dir.entryList({"pcdv_*.dll"}, QDir::Files);
    for (const QString& f : entries) {
        const QString path = dir.filePath(f);
        QString err;
        auto provider = std::make_shared<AlgoProvider>();
        if (!provider->load(path, err)) {
            Log::warn("ProviderRegistry", err.toStdString());
            continue;
        }
        m_providers.push_back(provider);

        // 解析 list_algorithms JSON 数组（§4.3 元信息 schema）
        const QJsonDocument doc = QJsonDocument::fromJson(provider->listAlgorithmsJson().toUtf8());
        if (!doc.isArray()) {
            Log::warn("ProviderRegistry",
                      provider->providerId().toStdString() + " list_algorithms 非法 JSON");
            continue;
        }
        for (const QJsonValue& v : doc.array()) {
            const QJsonObject o = v.toObject();
            AlgoMeta m;
            m.id = o.value("id").toString();
            m.name = o.value("name").toString();
            m.kind = o.value("kind").toString();
            m.type = o.value("type").toString();
            m.description = o.value("description").toString();
            m.backend = o.value("backend").toString("none");
            m.needsSecondary = o.value("needs_secondary").toBool(false);
            m.paramSchemaRef = o.value("param_schema_ref").toString();
            m.modelDir = o.value("model_dir").toString();
            m.providerDll = path;
            const QJsonArray metrics = o.value("metrics").toArray();
            for (const QJsonValue& mk : metrics) m.metrics << mk.toString();
            if (!m.id.isEmpty()) m_algos.push_back(std::move(m));
        }
    }
    Log::info("ProviderRegistry",
              "扫描 " + pluginsDir.toStdString() + "：加载 " +
                  std::to_string(m_providers.size()) + " 个 Provider，聚合 " +
                  std::to_string(m_algos.size()) + " 个算法");
}

QList<AlgoMeta> ProviderRegistry::algorithmsByKind(const QString& kind) const {
    QList<AlgoMeta> out;
    for (const auto& a : m_algos)
        if (a.kind == kind) out.push_back(a);
    return out;
}

const AlgoMeta* ProviderRegistry::findAlgorithm(const QString& algoId) const {
    for (const auto& a : m_algos)
        if (a.id == algoId) return &a;
    return nullptr;
}

QString ProviderRegistry::paramSchema(const QString& algoId) {
    for (auto& a : m_algos) {
        if (a.id != algoId) continue;
        if (!a.paramSchemaJson.isEmpty()) return a.paramSchemaJson;
        auto provider = providerFor(algoId);
        if (!provider) return QString();
        a.paramSchemaJson = provider->paramSchema(algoId);
        return a.paramSchemaJson;
    }
    return QString();
}

QString ProviderRegistry::runSelftests(const QString& modelDir) {
    QString aggregated;
    for (const auto& p : m_providers) {
        QString report;
        const PcdvStatus st = p->selftest(modelDir, report);
        aggregated += QString("[%1] status=%2\n%3\n")
                          .arg(p->providerId())
                          .arg(static_cast<int>(st))
                          .arg(report);
    }
    return aggregated;
}

std::shared_ptr<AlgoProvider> ProviderRegistry::providerFor(const QString& algoId) const {
    for (const auto& a : m_algos) {
        if (a.id == algoId) {
            for (const auto& p : m_providers)
                if (p->dllPath() == a.providerDll) return p;
        }
    }
    return nullptr;
}

}  // namespace pcdv
