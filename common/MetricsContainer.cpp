#include "MetricsContainer.h"

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

namespace pcdv {

bool MetricsContainer::fromMetricsJson(const std::string& metricsJson, MetricsContainer& out,
                                       std::string& err) {
    rapidjson::Document d;
    if (d.Parse(metricsJson.c_str()).HasParseError()) {
        err = "metrics JSON 解析失败";
        return false;
    }
    const rapidjson::Value* arr = nullptr;
    if (d.IsArray()) {
        arr = &d;
    } else if (d.IsObject() && d.HasMember("metrics") && d["metrics"].IsArray()) {
        arr = &d["metrics"];
    } else {
        err = "metrics 必须是数组或含 metrics 数组的对象";
        return false;
    }

    out.m_items.clear();
    for (const auto& v : arr->GetArray()) {
        if (!v.IsObject() || !v.HasMember("key") || !v.HasMember("value")) continue;
        Metric m;
        m.key = v["key"].GetString();
        if (v["value"].IsNumber()) m.value = v["value"].GetDouble();
        else if (v["value"].IsInt64()) m.value = static_cast<double>(v["value"].GetInt64());
        else continue;
        if (v.HasMember("unit") && v["unit"].IsString()) m.unit = v["unit"].GetString();
        if (v.HasMember("threshold") && v["threshold"].IsNumber()) {
            m.hasThreshold = true;
            m.threshold = v["threshold"].GetDouble();
        }
        if (v.HasMember("higher_is_better") && v["higher_is_better"].IsBool())
            m.higherIsBetter = v["higher_is_better"].GetBool();
        if (v.HasMember("pass") && v["pass"].IsBool())
            m.passState = v["pass"].GetBool() ? 1 : 0;
        else
            m.passState = -1;
        out.m_items.push_back(std::move(m));
    }
    return true;
}

void MetricsContainer::setThreshold(const std::string& key, double threshold, bool higherIsBetter) {
    if (Metric* m = find(key)) {
        m->hasThreshold = true;
        m->threshold = threshold;
        m->higherIsBetter = higherIsBetter;
        m->passState = higherIsBetter ? (m->value >= threshold ? 1 : 0)
                                      : (m->value <= threshold ? 1 : 0);
    }
}

TriState MetricsContainer::pass(const std::string& key) const {
    const Metric* m = find(key);
    if (!m) return TriState::Unknown;
    if (m->passState >= 0) return static_cast<TriState>(m->passState);
    if (!m->hasThreshold) return TriState::Unknown;
    const bool ok = m->higherIsBetter ? (m->value >= m->threshold) : (m->value <= m->threshold);
    return ok ? TriState::True : TriState::False;
}

const Metric* MetricsContainer::find(const std::string& key) const {
    for (const auto& m : m_items)
        if (m.key == key) return &m;
    return nullptr;
}

Metric* MetricsContainer::find(const std::string& key) {
    for (auto& m : m_items)
        if (m.key == key) return &m;
    return nullptr;
}

std::string MetricsContainer::toJson() const {
    rapidjson::Document d(rapidjson::kArrayType);
    auto& alloc = d.GetAllocator();
    for (const auto& m : m_items) {
        rapidjson::Value o(rapidjson::kObjectType);
        o.AddMember("key", rapidjson::Value(m.key.c_str(), static_cast<rapidjson::SizeType>(m.key.size())), alloc);
        o.AddMember("value", m.value, alloc);
        o.AddMember("unit", rapidjson::Value(m.unit.c_str(), static_cast<rapidjson::SizeType>(m.unit.size())), alloc);
        if (m.hasThreshold) o.AddMember("threshold", m.threshold, alloc);
        o.AddMember("higher_is_better", m.higherIsBetter, alloc);
        if (m.passState >= 0) o.AddMember("pass", m.passState == 1, alloc);
        d.PushBack(o, alloc);
    }
    rapidjson::StringBuffer sb;
    rapidjson::Writer<rapidjson::StringBuffer> w(sb);
    d.Accept(w);
    return sb.GetString();
}

}  // namespace pcdv
