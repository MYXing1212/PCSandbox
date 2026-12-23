#pragma once

/**
 * RunStore.h — 运行记录（run 工单）落盘与查询（PRD v1.3 §7.1 / §7.2 / §7.4）。
 *
 * 存储布局（相对仓库 out/）：
 *   out/runs/<run_id>/run.json        一次算法运行的完整记录（schema pcdv.run/1）
 *   out/runs/<run_id>/instances.jsonl 逐实例匹配明细（schema pcdv.instances/1，迭代 1 只交读写 API）
 *   out/runs/index.jsonl              追加索引（每行 run_id + session_id + 摘要，列表不扫全部 run.json）
 *
 * run_id 每次运行新发（r-<UTC时间戳>-<4位随机>）；session_id 对应既有 CSV 的 run_id 列语义
 * （会话/批次级：UI=ui-<UTC>-<uuid6>，其余 batch|probe|mcp-<UTC>）。UI / CLI / probe / MCP 共用。
 */

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace pcdv {

struct RunInput {
    QString role;      // primary | secondary | depth
    QString name;      // 文件/实体显示名
    int points = 0;
    QString hash;      // SHA-256 hex；读取失败为空 → run.json 记 null
    QString hashMode;  // full | sampled
};

struct RunArtifacts {
    QString instances;      // 相对路径；迭代 1 恒空 → null
    QString resultCloud;    // 输出点云文件（可空）
    QStringList screenshots;
    QString report;
};

struct RunRecord {
    QString runId;
    QString sessionId;
    QString createdAt;       // ISO8601
    QString source;          // ui | probe | batch | mcp
    QString algoId;
    QString backend;
    QString status;          // succeeded | failed | aborted
    qint64 durationMs = 0;
    QString paramsPreset;    // 预设名（可空）
    QJsonObject paramsExpanded;  // 归一化后的最终参数快照
    QList<RunInput> inputs;
    QString metricsJson;     // DLL metrics_json 原文（失败为空）
    QJsonObject verdict;     // evalVerdict 快照；失败/中止为空 → run.json 记 null
    RunArtifacts artifacts;
    QString error;           // 失败原因（status != succeeded）
    QJsonObject metricsFlat; // 索引摘要用（key→数值，剔除 elapsed_ms）
};

struct InstanceRecord {
    QString instanceId;
    QString predId;  // 空 → null
    double iou = 0.0;
    QString match;   // tp | fp | fn
    QString label;
    QString source;  // gt | pred | human
};

struct RunDigest {
    QString digest;       // canonicalDigest 的 SHA-256 hex
    QStringList hashModes;
    bool strict = false;  // 全部输入 hash_mode == full
};

class RunStore {
public:
    /** 运行记录目录：<exe>/../runs（pcdv.exe / pcdv_cli.exe 均位于 out/bin）；无 QCoreApplication 时 out/runs。 */
    static QString runsDir();

    /** 新发 run_id：r-yyyyMMdd-HHmmss-xxxx。 */
    static QString makeRunId();

    /** 会话级 session_id：ui-<UTC>-<uuid6>；其余 <source>-<UTC>。 */
    static QString makeSessionId(const QString& source);

    /** 追加一条运行记录：写 run.json + 追加 index.jsonl（lock 保护）。失败返回 false + err。 */
    static bool append(const RunRecord& rec, QString* err = nullptr);

    /** 读取索引（最近在前）；limit<=0 表示不限。索引缺失时返回空表。 */
    static QList<RunRecord> listRuns(int limit = 200);

    /** 读取单条 run.json（校验 schema / status / verdict 值域）。 */
    static bool readRun(const QString& runId, RunRecord& out, QString* err = nullptr);

    /** 校验并解析 run.json 对象（readRun 与测试共用）。 */
    static bool parseRunJson(const QJsonObject& obj, RunRecord& out, QString* err = nullptr);

    /** 从 metrics_json 抽取 key→value（仅数值型指标，剔除 elapsed_ms）。 */
    static QJsonObject flattenMetrics(const QString& metricsJson);

    /**
     * 可复现摘要：algo_id + backend + params.expanded + inputs[].hash + metrics，
     * 剔除所有以 _ms 结尾的键与 timestamp / device / device_text / run_id / session_id 后 SHA-256。
     * 不比较 run_id；返回 digest、hash_modes[]、strict（全 full）。
     */
    static bool canonicalDigest(const RunRecord& rec, RunDigest& out, QString* err = nullptr);

    /** 两次运行的一致性三态：strict | sampled | different。 */
    static QString equivalence(const RunDigest& a, const RunDigest& b);

    /** 写逐实例明细 out/runs/<run_id>/instances.jsonl（覆盖写；空列表写空文件）。 */
    static bool writeInstances(const QString& runId, const QList<InstanceRecord>& items,
                               QString* err = nullptr);

    /** 读逐实例明细；值域校验（schema / match / source / instance_id / iou），非法值报明确错误。 */
    static bool readInstances(const QString& runId, QList<InstanceRecord>& out,
                              QString* err = nullptr);
};

}  // namespace pcdv
