#pragma once

/**
 * AlgorithmResult.h — 算法输出包装（§7 类图）。
 *
 * 由 AlgoJobRunner 在主程序侧把 PcdvAlgoOutput 包装为 ResultEntity 的中间态：
 *   - outCloud   : DLL 输出点云（从 out_xyz/out_scalar/out_labels 建实体）
 *   - transform  : 配准 4x4（行主序，目标 = source × T）
 *   - metricsJson: §4.4 格式全量 JSON（含 params/device/data 快照，可复现）
 *   - logText    : 算法过程日志（进 Console）
 * Qt-free。
 */

#include "MetricsContainer.h"
#include "PointCloud.h"
#include "Se3.h"

#include <string>

namespace pcdv {

class AlgorithmResult {
public:
    AlgorithmResult() = default;

    PointCloud& outCloud() { return m_outCloud; }
    const PointCloud& outCloud() const { return m_outCloud; }

    const Mat4f& transform() const { return m_transform; }
    void setTransform(const Mat4f& T) { m_transform = T; }

    const std::string& metricsJson() const { return m_metricsJson; }
    void setMetricsJson(std::string j) { m_metricsJson = std::move(j); }

    const std::string& logText() const { return m_logText; }
    void setLogText(std::string t) { m_logText = std::move(t); }

    const std::string& algorithmId() const { return m_algoId; }
    void setAlgorithmId(std::string id) { m_algoId = std::move(id); }

    /** metrics_json → MetricsContainer（阈值注入在 UI 侧做）。失败返回空容器。 */
    MetricsContainer metrics() const {
        MetricsContainer mc;
        std::string err;
        MetricsContainer::fromMetricsJson(m_metricsJson, mc, err);
        return mc;
    }

private:
    PointCloud m_outCloud;
    Mat4f m_transform = Mat4f::Identity();
    std::string m_metricsJson;
    std::string m_logText;
    std::string m_algoId;
};

}  // namespace pcdv
