/** CsvExporter.cpp — 指标 CSV 追加导出（Excel 可直接打开）。 */

#include "CsvExporter.h"

#include <chrono>
#include <ctime>
#include <fstream>
#include <sstream>

namespace pcdv {

namespace {

std::string csvQuote(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\"\"";
        else out += c;
    }
    out += "\"";
    return out;
}

const char* kHeader =
    "algorithm_id,algorithm_name,data_label,params_json,device,timestamp,metrics_json,run_id\n";

/**
 * 旧版 CSV 表头没有 run_id 列：原地升级表头并在每行末尾补空列，保留历史数据。
 * 逐行处理不需要解析引号（metrics_json 始终是升级前的最后一列）。
 */
bool upgradeLegacyCsv(const std::string& path, std::string& err) {
    std::ifstream in(path);
    if (!in.good()) return true;  // 文件不存在：交给调用方写新表头
    std::ostringstream buf;
    buf << in.rdbuf();
    in.close();
    const std::string content = buf.str();
    const size_t eol = content.find('\n');
    const std::string header = content.substr(0, eol == std::string::npos ? content.size() : eol);
    if (header.find("run_id") != std::string::npos) return true;  // 已是最新格式
    std::string upgraded;
    bool first = true;
    size_t pos = 0;
    while (pos < content.size()) {
        const size_t nl = content.find('\n', pos);
        const bool hasNl = nl != std::string::npos;
        std::string line = content.substr(pos, hasNl ? nl - pos : std::string::npos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (first) {
            upgraded += line + ",run_id\n";
            first = false;
        } else if (!line.empty()) {
            upgraded += line + ",\"\"\n";
        }
        if (!hasNl) break;
        pos = nl + 1;
    }
    if (upgraded.empty()) upgraded = kHeader;
    std::ofstream out(path, std::ios::trunc);
    if (!out) { err = "无法升级旧版 CSV: " + path; return false; }
    out << upgraded;
    if (!out.good()) { err = "CSV 升级写入失败: " + path; return false; }
    return true;
}

}  // namespace

bool appendCsvRow(const std::string& path, const ExperimentRecord& rec, std::string& err) {
    if (!upgradeLegacyCsv(path, err)) return false;

    std::ifstream probe(path);
    const bool exists = probe.good() && probe.peek() != std::ifstream::traits_type::eof();
    if (exists) probe.close();
    std::ofstream f(path, std::ios::app);
    if (!f) { err = "无法写入 CSV: " + path; return false; }

    std::ostringstream row;
    if (!exists) row << kHeader;
    row << csvQuote(rec.algorithmId) << ',' << csvQuote(rec.algorithmName) << ','
        << csvQuote(rec.dataLabel) << ',' << csvQuote(rec.paramsJson) << ','
        << csvQuote(rec.deviceText) << ',' << csvQuote(rec.timestamp) << ','
        << csvQuote(rec.metrics.toJson()) << ',' << csvQuote(rec.runId) << '\n';
    f << row.str();
    if (!f.good()) { err = "CSV 写入中断: " + path; return false; }
    return true;
}

}  // namespace pcdv
