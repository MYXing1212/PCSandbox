#pragma once

/**
 * JsonParam.h — 参数 schema 解析 + 默认值 + 范围校验（ARCHITECTURE §4.1）。
 *
 * schema（rapidjson 兼容子集，DLL pcdv_param_schema() 与 UI AlgorithmParamForm 同源）：
 * {
 *   "id": "denoise.dmrdenoise/v1",
 *   "params": [
 *     {"key":"voxel_size","type":"double","default":1.0,"min":0.01,"max":50.0,
 *      "label":"体素尺寸","unit":"mm","desc":"...","step":0.1},
 *     {"key":"num_iter","type":"int","default":10,"min":1,"max":100,...},
 *     {"key":"color_mode","type":"enum","default":"auto","options":["auto","native"],...},
 *     {"key":"use_gpu","type":"bool","default":true,...}
 *   ]
 * }
 */

#include <map>
#include <string>
#include <vector>

#include <rapidjson/document.h>

namespace pcdv {

/** 单个参数的 schema 描述。 */
struct ParamSpec {
    std::string key;
    std::string type;        // double | int | bool | enum | string
    std::string label;       // UI 展示名
    std::string unit;        // mm / ms / '' ...
    std::string desc;        // 一句话说明
    double defaultValue = 0.0;   // bool/int/double 统一存 double；enum/string 走 defaultStr
    std::string defaultStr;
    bool hasMin = false;
    double min = 0.0;
    bool hasMax = false;
    double max = 0.0;
    double step = 1.0;       // UI spin 步长
    std::vector<std::string> options;  // enum 选项
};

/** schema 全量描述 + 校验/填默认能力。 */
class JsonParam {
public:
    /** 解析 schema JSON（DLL pcdv_param_schema() 输出）。失败返回 false，err 带原因。 */
    static bool parseSchema(const std::string& schemaJson, JsonParam& out, std::string& err);

    /** 参数快照 → 按 schema 校验 + 未给参数填默认值。输出规范化 params JSON。 */
    bool normalize(const std::string& paramsJson, std::string& normalized, std::string& err) const;

    const std::vector<ParamSpec>& specs() const { return m_specs; }
    const std::string& schemaId() const { return m_schemaId; }

    /** 生成全部默认值的 params JSON（UI 参数表单初值）。 */
    std::string defaultsJson() const;

private:
    static bool parseSpec(const rapidjson::Value& v, ParamSpec& spec, std::string& err);

    std::string m_schemaId;
    std::vector<ParamSpec> m_specs;
};

}  // namespace pcdv
