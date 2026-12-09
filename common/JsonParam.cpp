#include "JsonParam.h"

#include <cmath>
#include <sstream>

#include <rapidjson/prettywriter.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

namespace pcdv {

using rapidjson::Document;
using rapidjson::kObjectType;
using rapidjson::SizeType;
using rapidjson::Value;

bool JsonParam::parseSchema(const std::string& schemaJson, JsonParam& out, std::string& err) {
    Document d;
    if (d.Parse(schemaJson.c_str()).HasParseError()) {
        err = "schema JSON 解析失败（offset=" + std::to_string(d.GetErrorOffset()) + "）";
        return false;
    }
    if (!d.IsObject() || !d.HasMember("params") || !d["params"].IsArray()) {
        err = "schema 缺少 params 数组";
        return false;
    }
    if (d.HasMember("id") && d["id"].IsString()) out.m_schemaId = d["id"].GetString();
    out.m_specs.clear();
    for (const Value& v : d["params"].GetArray()) {
        ParamSpec spec;
        if (!parseSpec(v, spec, err)) return false;
        out.m_specs.push_back(std::move(spec));
    }
    return true;
}

bool JsonParam::parseSpec(const Value& v, ParamSpec& spec, std::string& err) {
    if (!v.IsObject() || !v.HasMember("key") || !v["key"].IsString() || !v.HasMember("type")) {
        err = "param 项缺少 key/type";
        return false;
    }
    spec.key = v["key"].GetString();
    spec.type = v["type"].IsString() ? v["type"].GetString() : "double";
    if (v.HasMember("label") && v["label"].IsString()) spec.label = v["label"].GetString();
    if (v.HasMember("unit") && v["unit"].IsString()) spec.unit = v["unit"].GetString();
    if (v.HasMember("desc") && v["desc"].IsString()) spec.desc = v["desc"].GetString();
    if (v.HasMember("step") && v["step"].IsNumber()) spec.step = v["step"].GetDouble();
    if (v.HasMember("min") && v["min"].IsNumber()) { spec.hasMin = true; spec.min = v["min"].GetDouble(); }
    if (v.HasMember("max") && v["max"].IsNumber()) { spec.hasMax = true; spec.max = v["max"].GetDouble(); }
    if (v.HasMember("options") && v["options"].IsArray()) {
        for (const Value& o : v["options"].GetArray())
            if (o.IsString()) spec.options.push_back(o.GetString());
    }
    if (v.HasMember("default")) {
        const Value& dv = v["default"];
        if (dv.IsBool()) spec.defaultValue = dv.GetBool() ? 1.0 : 0.0;
        else if (dv.IsInt64()) spec.defaultValue = static_cast<double>(dv.GetInt64());
        else if (dv.IsDouble()) spec.defaultValue = dv.GetDouble();
        else if (dv.IsString()) spec.defaultStr = dv.GetString();
        else { err = "default 类型不支持: " + spec.key; return false; }
    }
    return true;
}

bool JsonParam::normalize(const std::string& paramsJson, std::string& normalized, std::string& err) const {
    Document in;
    if (paramsJson.empty()) {
        in.SetObject();
    } else if (in.Parse(paramsJson.c_str()).HasParseError()) {
        err = "params JSON 解析失败";
        return false;
    }
    if (!in.IsObject()) {
        err = "params 必须是 JSON 对象";
        return false;
    }

    // 拒绝未知参数（防止拼写错误静默生效）
    for (auto it = in.MemberBegin(); it != in.MemberEnd(); ++it) {
        const char* k = it->name.GetString();
        bool known = false;
        for (const auto& s : m_specs)
            if (s.key == k) { known = true; break; }
        if (!known) {
            err = std::string("未知参数: ") + k;
            return false;
        }
    }

    Document out(kObjectType);
    auto& alloc = out.GetAllocator();
    for (const auto& s : m_specs) {
        bool present = in.HasMember(s.key.c_str());
        const Value* v = present ? &in[s.key.c_str()] : nullptr;

        if (s.type == "double" || s.type == "int") {
            double val = s.defaultValue;
            if (present) {
                if (!v->IsNumber()) { err = s.key + " 应为数值"; return false; }
                val = s.type == "int" ? static_cast<double>(v->GetInt64()) : v->GetDouble();
            }
            if (s.hasMin && val < s.min) { err = s.key + " 低于下限 " + std::to_string(s.min); return false; }
            if (s.hasMax && val > s.max) { err = s.key + " 高于上限 " + std::to_string(s.max); return false; }
            if (s.type == "int")
                out.AddMember(Value(s.key.c_str(), static_cast<SizeType>(s.key.size())),
                               Value(static_cast<int64_t>(std::llround(val))), alloc);
            else
                out.AddMember(Value(s.key.c_str(), static_cast<SizeType>(s.key.size())),
                               Value(val), alloc);
        } else if (s.type == "bool") {
            bool val = s.defaultValue > 0.5;
            if (present) {
                if (!v->IsBool()) { err = s.key + " 应为布尔"; return false; }
                val = v->GetBool();
            }
            out.AddMember(Value(s.key.c_str(), static_cast<SizeType>(s.key.size())), Value(val), alloc);
        } else if (s.type == "enum" || s.type == "string") {
            std::string val = s.defaultStr;
            if (present) {
                if (!v->IsString()) { err = s.key + " 应为字符串"; return false; }
                val = v->GetString();
            }
            if (s.type == "enum") {
                bool ok = false;
                for (const auto& o : s.options) if (o == val) { ok = true; break; }
                if (!ok) { err = s.key + " 枚举值非法: " + val; return false; }
            }
            out.AddMember(Value(s.key.c_str(), static_cast<SizeType>(s.key.size())),
                          Value(val.c_str(), static_cast<SizeType>(val.size())), alloc);
        } else {
            err = "schema type 不支持: " + s.type;
            return false;
        }
    }

    rapidjson::StringBuffer sb;
    rapidjson::Writer<rapidjson::StringBuffer> w(sb);
    out.Accept(w);
    normalized = sb.GetString();
    return true;
}

std::string JsonParam::defaultsJson() const {
    Document d(kObjectType);
    auto& alloc = d.GetAllocator();
    for (const auto& s : m_specs) {
        if (s.type == "int")
            d.AddMember(Value(s.key.c_str(), static_cast<SizeType>(s.key.size())),
                        Value(static_cast<int64_t>(std::llround(s.defaultValue))), alloc);
        else if (s.type == "bool")
            d.AddMember(Value(s.key.c_str(), static_cast<SizeType>(s.key.size())),
                        Value(s.defaultValue > 0.5), alloc);
        else if (s.type == "enum" || s.type == "string")
            d.AddMember(Value(s.key.c_str(), static_cast<SizeType>(s.key.size())),
                        Value(s.defaultStr.c_str(), static_cast<SizeType>(s.defaultStr.size())), alloc);
        else
            d.AddMember(Value(s.key.c_str(), static_cast<SizeType>(s.key.size())),
                        Value(s.defaultValue), alloc);
    }
    rapidjson::StringBuffer sb;
    rapidjson::Writer<rapidjson::StringBuffer> w(sb);
    d.Accept(w);
    return sb.GetString();
}

}  // namespace pcdv
