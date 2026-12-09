/** AlgoOutput.cpp — DLL 输出分配 + metrics_json 构造（rapidjson）。 */

#include "AlgoOutput.h"

#include <cstdlib>
#include <cstring>

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

namespace pcdv::algo {

void initOutput(PcdvAlgoOutput& out) {
    out.out_xyz = nullptr;
    out.out_scalar = nullptr;
    out.out_labels = nullptr;
    out.out_count = 0;
    for (int i = 0; i < 16; ++i) out.transform[i] = 0.0f;
    out.transform[0] = out.transform[5] = out.transform[10] = out.transform[15] = 1.0f;  // 单位阵
    out.metrics_json = nullptr;
    out.log_text = nullptr;
}

void freeOutput(PcdvAlgoOutput& out) {
    std::free(out.out_xyz);     out.out_xyz = nullptr;
    std::free(out.out_scalar);  out.out_scalar = nullptr;
    std::free(out.out_labels);  out.out_labels = nullptr;
    std::free(out.metrics_json); out.metrics_json = nullptr;
    std::free(out.log_text);    out.log_text = nullptr;
    out.out_count = 0;
}

bool allocXyz(PcdvAlgoOutput& out, uint64_t count) {
    if (count == 0) return true;
    out.out_xyz = static_cast<float*>(std::calloc(static_cast<size_t>(count) * 3, sizeof(float)));
    if (!out.out_xyz) { freeOutput(out); return false; }
    out.out_count = count;
    return true;
}

bool allocScalar(PcdvAlgoOutput& out, uint64_t count) {
    if (count == 0) return true;
    out.out_scalar = static_cast<float*>(std::calloc(static_cast<size_t>(count), sizeof(float)));
    if (!out.out_scalar) { freeOutput(out); return false; }
    return true;
}

bool allocLabels(PcdvAlgoOutput& out, uint64_t count) {
    if (count == 0) return true;
    out.out_labels = static_cast<uint8_t*>(std::calloc(static_cast<size_t>(count), sizeof(uint8_t)));
    if (!out.out_labels) { freeOutput(out); return false; }
    return true;
}

std::string makeMetricsJson(const std::string& algoId, const std::string& paramsJsonObj,
                            const std::string& deviceJsonObj, const std::string& dataJsonObj,
                            const std::vector<MetricEntry>& metrics) {
    using namespace rapidjson;
    Document d(kObjectType);
    auto& a = d.GetAllocator();
    d.AddMember("algorithm_id", Value(algoId.c_str(), a).Move(), a);

    auto parseObj = [&](const std::string& s) -> Value {
        Document tmp;
        if (!s.empty() && !tmp.Parse(s.c_str()).HasParseError() && tmp.IsObject()) {
            Value v(kObjectType);
            v.CopyFrom(tmp, a);  // rapidjson Value 拷贝构造私有，必须 CopyFrom
            return v;
        }
        return Value(kObjectType);
    };
    d.AddMember("params", parseObj(paramsJsonObj), a);
    d.AddMember("device", parseObj(deviceJsonObj), a);
    d.AddMember("data", parseObj(dataJsonObj), a);

    Value arr(kArrayType);
    for (const auto& m : metrics) {
        Value o(kObjectType);
        o.AddMember("key", Value(m.key.c_str(), a).Move(), a);
        o.AddMember("value", m.value, a);
        o.AddMember("unit", Value(m.unit.c_str(), a).Move(), a);
        if (m.hasThreshold) o.AddMember("threshold", m.threshold, a);
        // pass 恰好写一次：报告值=null，达标/超标=bool（ALGO_SDK §9）
        if (m.hasPass) o.AddMember("pass", m.pass, a);
        else o.AddMember("pass", Value(kNullType).Move(), a);
        o.AddMember("higher_is_better", m.higherIsBetter, a);
        arr.PushBack(o, a);
    }
    d.AddMember("metrics", arr, a);

    StringBuffer sb;
    Writer<StringBuffer> w(sb);
    d.Accept(w);
    return sb.GetString();
}

void setCStr(char*& field, const std::string& text) {
    std::free(field);
    field = static_cast<char*>(std::malloc(text.size() + 1));
    if (field) std::memcpy(field, text.c_str(), text.size() + 1);
}

}  // namespace pcdv::algo
