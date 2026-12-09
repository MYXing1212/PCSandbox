#include "BackendStatusSource.h"

#include "../inference/InferenceManager.h"

#include <QtGlobal>

namespace pcdv::app {
namespace {

const char* const kIds[] = {"ort", "torch", "trt", "open3d"};

BackendViewList unavailableDefaults() {
    BackendViewList out;
    for (const char* id : kIds) {
        BackendView v;
        v.id = QString::fromLatin1(id);
        v.ready = false;
        v.reason = QStringLiteral("后端状态接口尚未接入，暂不可用");
        v.device = QStringLiteral("CPU");
        out.push_back(v);
    }
    return out;
}

template <class T>
concept HasBackendStatus = requires(T& mgr) {
    { mgr.backend_status() };
};

template <class S>
QString stringField(const S& s, const char* name) {
    if constexpr (requires { s.id; }) {
        if (qstrcmp(name, "id") == 0) return QString::fromUtf8(s.id);
    }
    if constexpr (requires { s.reason; }) {
        if (qstrcmp(name, "reason") == 0) return QString::fromUtf8(s.reason);
    }
    if constexpr (requires { s.device; }) {
        if (qstrcmp(name, "device") == 0) return QString::fromUtf8(s.device);
    }
    return QString();
}

template <class S>
bool boolField(const S& s, const char* name) {
    if constexpr (requires { s.ready; }) {
        if (qstrcmp(name, "ready") == 0) return s.ready;
    }
    if constexpr (requires { s.cudaAvailable; }) {
        if (qstrcmp(name, "cudaAvailable") == 0) return s.cudaAvailable;
    }
    if constexpr (requires { s.modelFilePresent; }) {
        if (qstrcmp(name, "modelFilePresent") == 0) return s.modelFilePresent;
    }
    if constexpr (requires { s.engineFilePresent; }) {
        if (qstrcmp(name, "engineFilePresent") == 0) return s.engineFilePresent;
    }
    return false;
}

template <class T>
BackendViewList collect(T& manager) {
    if constexpr (!HasBackendStatus<T>) {
        return unavailableDefaults();
    } else {
        BackendViewList out;
        for (const auto& raw : manager.backend_status()) {
            BackendView v;
            v.id = stringField(raw, "id");
            v.ready = boolField(raw, "ready");
            v.reason = stringField(raw, "reason");
            v.device = stringField(raw, "device");
            v.cudaAvailable = boolField(raw, "cudaAvailable");
            v.modelFilePresent = boolField(raw, "modelFilePresent");
            v.engineFilePresent = boolField(raw, "engineFilePresent");
            if (!v.id.isEmpty()) out.push_back(v);
        }
        return out.isEmpty() ? unavailableDefaults() : out;
    }
}

}  // namespace

BackendViewList BackendStatusSource::refresh() {
    return collect(pcdv::InferenceManager::instance());
}

QString BackendStatusSource::displayName(const QString& id) {
    if (id == QStringLiteral("ort")) return QStringLiteral("ONNX Runtime");
    if (id == QStringLiteral("torch")) return QStringLiteral("LibTorch");
    if (id == QStringLiteral("trt")) return QStringLiteral("TensorRT");
    if (id == QStringLiteral("open3d")) return QStringLiteral("Open3D 内置 ML");
    return id;
}

QString BackendStatusSource::iconName(const QString& id) {
    if (id == QStringLiteral("ort")) return QStringLiteral("boxes");
    if (id == QStringLiteral("torch")) return QStringLiteral("brain-circuit");
    if (id == QStringLiteral("trt")) return QStringLiteral("gauge");
    if (id == QStringLiteral("open3d")) return QStringLiteral("box");
    return QStringLiteral("cpu");
}

QString BackendStatusSource::statusText(const QString& id, const BackendView& view) {
    const QString device = view.device.isEmpty() ? QStringLiteral("CPU") : view.device;
    return displayName(id) + QStringLiteral(" · ") + device;
}

}  // namespace pcdv::app
