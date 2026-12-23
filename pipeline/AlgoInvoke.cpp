#include "AlgoInvoke.h"

#include "../algo_sdk/ProviderRegistry.h"

#include <QJsonDocument>
#include <QJsonObject>

#include <cstring>

namespace pcdv {

namespace {

void progressTrampoline(void* user, double ratio, const char* stage) {
    auto* fn = static_cast<std::function<void(double, const char*)>*>(user);
    if (fn && *fn) (*fn)(ratio, stage);
}

}  // namespace

bool invokeAlgorithm(const AlgoInvokeInput& in, AlgorithmResult& result, std::string& message) {
    if (in.algoId.empty()) {
        message = "缺少算法 ID";
        return false;
    }
    if (!in.input) {
        message = "缺少输入点云";
        return false;
    }
    const auto provider = ProviderRegistry::instance().providerFor(QString::fromStdString(in.algoId));
    if (!provider || !provider->isLoaded()) {
        message = "算法 Provider 未加载：" + in.algoId;
        return false;
    }

    const QByteArray paramsJson = QByteArray::fromStdString(in.paramsJson.empty() ? "{}" : in.paramsJson);
    const QByteArray hint = QJsonDocument(QJsonObject{
        {QStringLiteral("backend"), QString::fromStdString(in.backend.empty() ? std::string("ort") : in.backend)},
        {QStringLiteral("device"), QStringLiteral("auto")}
    }).toJson(QJsonDocument::Compact);
    const QByteArray idBytes = QByteArray::fromStdString(in.algoId);
    const QByteArray jobDir = QByteArray::fromStdString(in.jobDir);
    const QByteArray modelDir = QByteArray::fromStdString(in.modelDir);

    PcdvAlgoRequest req{};
    req.abi_version = PCDV_ALGO_ABI_VERSION;
    req.algorithm_id = idBytes.constData();
    req.params_json = paramsJson.constData();
    req.device = PCDV_DEVICE_AUTO;
    req.input = in.input->toPcdvPointBuffer();
    if (in.secondary) req.secondary = in.secondary->toPcdvPointBuffer();
    if (in.depth && in.depth->width() > 0 && in.depth->height() > 0) {
        req.depth.depth = in.depth->pixels().data();
        req.depth.w = in.depth->width();
        req.depth.h = in.depth->height();
        req.depth.scale = in.depth->scale();
        req.depth.offset = in.depth->offset();
    }
    void* progUser = nullptr;
    if (in.progress) {
        // std::function::operator() 为 const 可调用，这里只作为只读视图传给 C 回调。
        progUser = const_cast<std::function<void(double, const char*)>*>(&in.progress);
        req.ctx.progress = &progressTrampoline;
    }
    req.ctx.progress_user = progUser;
    req.ctx.cancel_flag = in.cancel ? in.cancel->flagPtr() : nullptr;
    req.ctx.job_dir = jobDir.constData();
    req.ctx.model_dir = modelDir.constData();
    req.ctx.device_hint_json = hint.constData();

    PcdvAlgoOutput out{};
    const PcdvStatus status = provider->execute(&req, &out);
    if (status != PCDV_OK) {
        provider->freeOutput(&out);
        message = status == PCDV_ERR_ABORTED
                      ? "已中止"
                      : "算法返回状态 " + std::to_string(static_cast<int>(status));
        return false;
    }

    result.setAlgorithmId(in.algoId);
    if (out.out_xyz && out.out_count) {
        auto& cloud = result.outCloud();
        cloud.resize(out.out_count);
        std::memcpy(cloud.xyz().data(), out.out_xyz,
                    static_cast<size_t>(out.out_count) * 3 * sizeof(float));
        if (out.out_scalar) {
            const int idx = cloud.appendScalarField("result", out.out_count);
            std::memcpy(cloud.field(idx)->data(), out.out_scalar,
                        static_cast<size_t>(out.out_count) * sizeof(float));
            // 算法输出的逐点分数/残差/曲率必须设为激活标量场，否则视口 ScalarLut 与导出取不到它
            cloud.activeScalarIdx = idx;
        }
        if (out.out_labels) {
            cloud.ensureLabels();
            std::memcpy(cloud.labels().data(), out.out_labels,
                        static_cast<size_t>(out.out_count));
        }
    }
    if (out.metrics_json) {
        std::string metrics = out.metrics_json;
        // Provider 回退基线（log_text 含“回退”）是降级事件：把 fallback=true 与原因写进
        // 指标 JSON，让结果面板、报告导出与后续离线分析都能识别，而不是只留在日志里。
        if (out.log_text && std::string(out.log_text).find("回退") != std::string::npos) {
            QJsonDocument jd = QJsonDocument::fromJson(QByteArray::fromStdString(metrics));
            if (jd.isObject()) {
                QJsonObject obj = jd.object();
                obj.insert(QStringLiteral("fallback"), true);
                obj.insert(QStringLiteral("fallback_reason"), QString::fromUtf8(out.log_text));
                metrics = QJsonDocument(obj).toJson(QJsonDocument::Compact).toStdString();
            }
        }
        result.setMetricsJson(metrics);
    }
    if (out.log_text) result.setLogText(out.log_text);
    Mat4f T = Mat4f::Identity();
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) T(r, c) = out.transform[4 * r + c];
    }
    result.setTransform(T);
    provider->freeOutput(&out);
    message = "推理完成";
    return true;
}

}  // namespace pcdv
