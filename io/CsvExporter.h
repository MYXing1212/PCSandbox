#pragma once

/**
 * CsvExporter.h — 指标 CSV 导出（P0-F-05）。
 *
 * 一次实验一行：算法名/版本/参数快照/数据标识/设备/各指标 key=value。
 * Excel 可直接打开；同名文件追加模式（多次实验汇总对比）。
 */

#include "../common/MetricsContainer.h"

#include <string>

namespace pcdv {

struct ExperimentRecord {
    std::string algorithmId;
    std::string algorithmName;
    std::string dataLabel;       // 如 pointcloud_0042.ply
    std::string paramsJson;      // 参数快照
    std::string deviceText;     // 如 "ort/gpu/RTX 4070 Ti SUPER"
    std::string timestamp;       // 本地时间
    std::string runId;           // 运行批次/会话标识（同一次启动或探针运行写入同一值）
    MetricsContainer metrics;
};

bool appendCsvRow(const std::string& path, const ExperimentRecord& rec, std::string& err);

}  // namespace pcdv
