#pragma once

/**
 * BackendBase.h — 四后端共享基类（BACKEND_STATUS.md 判定集中于此，禁四套重复逻辑）。
 *
 * 共享：status()/bind()/就绪判定/设备探测/显存查询/字符串存储。
 * 派生仅实现 loadModel/runAsync/wait 的库差异（Real 实现）或全部走桩（Stub）。
 */

#include "IInferenceBackend.h"

#include <cstdio>

namespace pcdv {

/** 就绪判定策略：不同后端与门条件不同，集中在一处 switch。 */
enum class ReadyPolicy {
    NeedModelAndLib,   // ort / torch：库 + 对应格式模型文件；无 CUDA 仍 ready（CPU EP）
    NeedEngineCuda,    // trt：驱动 + TRT 库 + engine（未构建 = warn 但非 ready）
    NeedOpsDll         // open3d：Open3D.dll + open3d_torch_ops.dll；基线无需模型
};

class BackendBase : public IInferenceBackend {
public:
    BackendBase(const char* id, ReadyPolicy policy, bool libraryAvailable,
                const char* missingReason, const char* extraHint = "");

    BackendStatus status() const override { return m_status; }

    /** 共享 bind：把 TensorView 绑到主 stream + 共享 device buffer（零拷贝）。 */
    PcdvStatus bind(PcdvStream stream, const TensorView& in, const TensorView& out) override;

    /** 共享就绪判定；由 InferenceManager 在扫描模型后调用，刷新 m_status。 */
    void refreshStatus(const ModelSpec* spec);

protected:
    void markLoaded(bool loaded) { m_loaded = loaded; }
    bool loaded() const { return m_loaded; }

    const char* m_id;
    ReadyPolicy m_policy;
    bool m_libraryAvailable;
    const char* m_missingReason;
    const char* m_extraHint;
    BackendStatus m_status{};
    ModelSpec m_spec;
    bool m_loaded = false;
    PcdvStream m_stream = nullptr;
    TensorView m_in;
    TensorView m_out;

private:
    /** 稳定存储：status().reason 指向此处，避免返回临时缓冲。 */
    char m_reasonBuf[512]{};
    void setReason(const char* text);
};

}  // namespace pcdv
