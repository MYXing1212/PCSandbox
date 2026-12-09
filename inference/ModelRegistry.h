#pragma once

/**
 * ModelRegistry.h — models/<algo_id>/<ver>/model.json 扫描入库（Spec §5.5）。
 * 按 models/schema/model.schema.json 校验：六 algo_id、backend 四值、
 * license.commercial_ok（false 拒绝入库）、input_schema、metrics_def、model_files。
 * 训练完成 rescan() 即发现新模型（US-04 闭环）。Qt-free。
 */

#include "IInferenceBackend.h"

#include <string>
#include <vector>

namespace pcdv {

class ModelRegistry {
public:
    static ModelRegistry& instance();

    /** 扫描 modelDir（models/ 根），可重复调用。返回入库条数。 */
    size_t scan(const std::string& modelDir);

    /** 最新版本可用模型（语义版本降序；权重存在 + commercial_ok）。 */
    bool latestModel(const std::string& algoId, ModelSpec& out) const;
    bool findModel(const std::string& algoId, const std::string& version, ModelSpec& out) const;

    const std::vector<ModelSpec>& all() const { return m_models; }
    std::vector<std::string> versions(const std::string& algoId) const;

private:
    ModelRegistry() = default;
    bool parseManifest(const std::string& dir, const std::string& algoId,
                       const std::string& version, ModelSpec& out) const;

    std::string m_root;
    std::vector<ModelSpec> m_models;
};

}  // namespace pcdv
