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

}  // namespace

bool appendCsvRow(const std::string& path, const ExperimentRecord& rec, std::string& err) {
    std::ifstream probe(path);
    const bool exists = probe.good();
    std::ofstream f(path, std::ios::app);
    if (!f) { err = "无法写入 CSV: " + path; return false; }

    std::ostringstream row;
    if (!exists) row << "algorithm_id,algorithm_name,data_label,params_json,device,timestamp,"
                        "metrics_json\n";
    row << csvQuote(rec.algorithmId) << ',' << csvQuote(rec.algorithmName) << ','
        << csvQuote(rec.dataLabel) << ',' << csvQuote(rec.paramsJson) << ','
        << csvQuote(rec.deviceText) << ',' << csvQuote(rec.timestamp) << ','
        << csvQuote(rec.metrics.toJson()) << '\n';
    f << row.str();
    if (!f.good()) { err = "CSV 写入中断: " + path; return false; }
    return true;
}

}  // namespace pcdv
