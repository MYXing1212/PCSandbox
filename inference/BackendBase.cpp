/** BackendBase.cpp — 四后端共享的就绪判定与 bind 实现。 */

#include "BackendBase.h"

#include "CudaContext.h"

#include <Windows.h>

#include <algorithm>
#include <cstring>
#include <filesystem>

namespace pcdv {

namespace fs = std::filesystem;

BackendBase::BackendBase(const char* id, ReadyPolicy policy, bool libraryAvailable,
                         const char* missingReason, const char* extraHint)
    : m_id(id), m_policy(policy), m_libraryAvailable(libraryAvailable),
      m_missingReason(missingReason), m_extraHint(extraHint) {
    m_status.id = m_id;
    refreshStatus(nullptr);
}

void BackendBase::setReason(const char* text) {
    if (!text) { m_reasonBuf[0] = '\0'; return; }
    if (std::snprintf(m_reasonBuf, sizeof(m_reasonBuf), "%s", text) <= 0) m_reasonBuf[0] = '\0';
    m_status.reason = m_reasonBuf;
}

bool libraryPresent(const char* dll) {
    HMODULE h = ::LoadLibraryA(dll);
    if (!h) return false;
    ::FreeLibrary(h);
    return true;
}

void BackendBase::refreshStatus(const ModelSpec* spec) {
    if (spec) m_spec = *spec;
    const GpuInfo gi = CudaContext::instance().probeGpu();
    m_status.cudaAvailable = gi.available;
    m_status.device = gi.available ? "GPU" : "CPU";

    const bool hasModel = spec && !spec->weightPath.empty() && fs::exists(spec->weightPath);
    m_status.modelFilePresent = hasModel;
    const bool hasEngine = spec && !spec->enginePath.empty() && fs::exists(spec->enginePath);
    m_status.engineFilePresent = hasEngine;

    bool ready = false;
    const char* why = "";
    switch (m_policy) {
        case ReadyPolicy::NeedModelAndLib:
            if (!m_libraryAvailable) why = m_missingReason;
            else if (!hasModel) why = (std::strcmp(m_id, "torch") == 0)
                                          ? "TorchScript 模型文件缺失" : "模型 ONNX 文件缺失";
            else ready = true;
            break;
        case ReadyPolicy::NeedEngineCuda:
            if (!gi.available) why = "NVIDIA 驱动/CUDA 不可用";
            else if (!m_libraryAvailable) why = m_missingReason;
            else if (!hasEngine) why = "engine 未构建";
            else if (!hasModel) why = "模型 ONNX 源文件缺失";
            else ready = true;
            break;
        case ReadyPolicy::NeedOpsDll:
            if (!m_libraryAvailable) why = m_missingReason;
            else ready = true;
            break;
    }

    m_status.ready = ready;
    // AC-09：额外提示（如 "Windows 不支持 TensorFlow ops"）必须与 ready 无关地呈现，
    // 否则 open3d 未就绪时该提示永不显示。未就绪时拼接为 "原因；提示"。
    const bool haveHint = (m_extraHint && m_extraHint[0] != '\0');
    if (ready) {
        setReason(haveHint ? m_extraHint : "");
    } else if (haveHint && why && why[0] != '\0') {
        char joined[sizeof(m_reasonBuf)];
        if (std::snprintf(joined, sizeof(joined), "%s；%s", why, m_extraHint) > 0) setReason(joined);
        else setReason(why);
    } else {
        setReason(why);
    }
}

PcdvStatus BackendBase::bind(PcdvStream stream, const TensorView& in, const TensorView& out) {
    if (in.data == nullptr || out.data == nullptr) return PCDV_ERR_INVALID_ARG;
    m_stream = stream ? stream : CudaContext::instance().mainStream();
    // 纯零拷贝：只登记调用方已备好的视图指针（共享 device buffer 由 ChunkedRunner 预置），
    // 此处绝不改写 data 指针，避免无声数据丢失。
    m_in = in;
    m_out = out;
    return PCDV_OK;
}

}  // namespace pcdv
