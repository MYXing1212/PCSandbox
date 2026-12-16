#pragma once

/**
 * AlgoInfer.h — DLL 侧 SOTA 推理共享辅助（host F32 单输入/单输出张量）。
 *
 * 三个 SOTA（DMR / PC-Reg / PC-Defect）的 ONNX 均为单输入 points、单输出，
 * 经 InferenceManager 回退链选后端；本辅助只做「加载 + 同步执行一次」，
 * 分块与输出消费由各 Algo 自行负责（形状/语义各不相同）。
 */

#include "../../inference/InferenceManager.h"
#include "../../inference/ModelRegistry.h"
#include "../algo_sdk/PcdvAlgoApi.h"

#include <string>
#include <vector>

namespace pcdv::algo {

/**
 * 按 algo_id 加载其最新 SOTA 模型并选后端。
 * 返回 nullptr 时用 errPrefix 区分 NO_MODEL（"NO_MODEL:"）与后端不可用。
 * usedBackend/usedDevice（可选）回显实际选中的后端与设备，供 metrics_json 留痕。
 */
inline IInferenceBackend* loadSotaBackend(const PcdvAlgoRequest* req, const char* algoId,
                                          std::string& err, bool& noModel,
                                          std::string* usedBackend = nullptr,
                                          std::string* usedDevice = nullptr) {
    ModelSpec spec;
    noModel = false;
    if (usedBackend) usedBackend->clear();
    if (usedDevice) usedDevice->clear();
    if (!ModelRegistry::instance().latestModel(algoId, spec)) {
        noModel = true;
        err = std::string(algoId) + ": model.json 未入库（检查 models/ 部署）";
        return nullptr;
    }
    std::string used, device;
    IInferenceBackend* be = InferenceManager::instance().load(spec, req->device, used, device, err);
    if (be) {
        err = "后端 " + used + " / " + device;
        if (usedBackend) *usedBackend = used;
        if (usedDevice) *usedDevice = device;
    }
    return be;
}

/** 执行一次同步推理：bind → runAsync → wait。in/out 均为 host F32。 */
inline PcdvStatus inferHostF32(IInferenceBackend* be,
                               const std::vector<int64_t>& inShape, const float* inData,
                               const std::vector<int64_t>& outShape, float* outData) {
    TensorView in;
    in.data = const_cast<float*>(inData);  // ORT 输入只读，接口以 void* 透传
    in.shape = inShape;
    in.dtype = TensorView::DType::F32;
    in.onDevice = false;
    in.name = "points";

    TensorView out;
    out.data = outData;
    out.shape = outShape;
    out.dtype = TensorView::DType::F32;
    out.onDevice = false;
    out.name = "output";

    PcdvStatus st = be->bind(InferenceManager::instance().mainStream(), in, out);
    if (st != PCDV_OK) return st;
    st = be->runAsync();
    if (st != PCDV_OK) return st;
    return be->wait();
}

}  // namespace pcdv::algo
