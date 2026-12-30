/** InferenceManager.cpp — 四后端装配、就绪查询、回退链（BACKEND_STATUS.md §4）。 */

#include "InferenceManager.h"

#include "../common/Log.h"
#include "CudaContext.h"

#include <algorithm>

namespace pcdv {

InferenceManager& InferenceManager::instance() {
    static InferenceManager mgr;
    return mgr;
}

InferenceManager::InferenceManager() {
    const GpuInfo gi = CudaContext::instance().probeGpu();
    Log::info("InferenceManager",
              gi.available ? "GPU: " + gi.name + " 显存 " +
                                 std::to_string(gi.totalMemBytes / (1024ull * 1024ull)) + "MB"
                           : "GPU 不可用：全功能 CPU 模式（AC-11 回退）");
    refreshAllStatus();
}

void InferenceManager::refreshAllStatus() {
    // 依 model.json 的 backend 字段把对应格式的模型路径注入各后端就绪判定。
    const auto& models = ModelRegistry::instance().all();
    ModelSpec ortModel, torchModel, trtModel;
    bool hasOrt = false, hasTorch = false, hasTrt = false;
    for (const auto& m : models) {
        if (m.backend == "ort" && !hasOrt) { ortModel = m; hasOrt = true; }
        else if (m.backend == "torch" && !hasTorch) { torchModel = m; hasTorch = true; }
        else if (m.backend == "trt" && !hasTrt) { trtModel = m; hasTrt = true; }
    }
    m_ort.refreshStatus(hasOrt ? &ortModel : nullptr);
    m_torch.refreshStatus(hasTorch ? &torchModel : nullptr);
    m_trt.refreshStatus(hasTrt ? &trtModel : nullptr);
    m_open3d.refreshStatus(nullptr);  // 经典基线无需外部模型文件
}

std::vector<BackendStatus> InferenceManager::backend_status() {
    std::lock_guard<std::mutex> lk(m_mutex);
    refreshAllStatus();
    // 固定顺序 ort → torch → trt → open3d（BACKEND_STATUS §2）。
    return {m_ort.status(), m_torch.status(), m_trt.status(), m_open3d.status()};
}

GpuInfo InferenceManager::gpuInfo() const {
    return CudaContext::instance().probeGpu();
}

bool InferenceManager::queryGpuMemory(GpuInfo& out) {
    return CudaContext::instance().queryGpuMemory(out);
}

PcdvStream InferenceManager::mainStream() {
    return CudaContext::instance().mainStream();
}

IInferenceBackend* InferenceManager::load(const ModelSpec& spec, PcdvDevice pref,
                                          std::string& usedBackend, std::string& usedDevice,
                                          std::string& err) {
    std::lock_guard<std::mutex> lk(m_mutex);
    refreshAllStatus();

    // 回退链（AC-08）：所选后端 → ort → torch → trt → open3d；任何情况不得崩溃。
    IInferenceBackend* chain[4] = {&m_ort, &m_torch, &m_trt, &m_open3d};
    const char* ids[4] = {"ort", "torch", "trt", "open3d"};

    auto tryOne = [&](IInferenceBackend* be, const char* id) -> bool {
        if (!be->status().ready) return false;
        const PcdvStatus st = be->loadModel(spec);
        if (st != PCDV_OK) return false;
        usedBackend = id;
        usedDevice = be->status().device;
        m_lastBackend = be;
        return true;
    };

    // 首选 backend 提前；其余按固定链序。
    int preferred = 0;
    for (int i = 0; i < 4; ++i)
        if (spec.backend == ids[i]) preferred = i;

    if (pref == PCDV_DEVICE_CPU) {
        // 强 CPU：ORT CPU EP 优先（无 CUDA 也可），其余链兜底。
        if (tryOne(&m_ort, "ort")) return m_lastBackend;
    } else {
        if (tryOne(chain[preferred], ids[preferred])) return m_lastBackend;
    }
    for (int i = 0; i < 4; ++i) {
        if (i == preferred) continue;
        if (tryOne(chain[i], ids[i])) {
            Log::warn("InferenceManager",
                      std::string("后端回退：") + spec.backend + " → " + ids[i] +
                          "（" + chain[i]->status().reason + "）");
            return m_lastBackend;
        }
    }

    err = "全部推理后端不可用：ORT/TRT/Open3D 缺失或设备探测失败；请检查 models/ 与 external/（AC-08）";
    // AC-08：Console WARN 必须有服务端来源；Provider 的 log_text 是另一条前端转出路径。
    Log::warn("InferenceManager", err);
    return nullptr;
}

}  // namespace pcdv
