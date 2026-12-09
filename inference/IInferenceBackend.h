#pragma once

/**
 * IInferenceBackend.h — 推理后端五方法统一契约（Spec §5.4 / BACKEND_STATUS.md §1）。
 *
 *   status() / loadModel(spec) / bind(stream,in,out) / runAsync() / wait(timeoutMs)
 *
 * 四实现：OrtBackend / LibTorchBackend / TensorRTBackend / Open3dMlBackend。
 * 四后端共享单例主 CUDA stream + 同一 device buffer（TensorView 零拷贝），
 * 未用后端零显存/零库加载；禁止四套重复业务逻辑（共用 CudaContext/BackendCommon）。
 * Qt-free、无 CUDA 头文件硬依赖（stream 以 void* 透传）。
 */

#include "../algo_sdk/PcdvAlgoTypes.h"

#include <cstdint>
#include <string>
#include <vector>

namespace pcdv {

/** CUDA stream 透传句柄（= cudaStream_t；无 CUDA 时为 nullptr，CPU 路径忽略）。 */
using PcdvStream = void*;

/** GPU 探测信息（NVML 动态探测，无 CUDA 时 available=false）。 */
struct GpuInfo {
    bool available = false;
    std::string name;
    uint64_t totalMemBytes = 0;
    uint64_t freeMemBytes = 0;
};

/** 轻量张量视图（§5.3）：裸指针 + shape + dtype，四后端共用，零拷贝桥接。 */
struct TensorView {
    enum class DType : int { F32 = 0, I64 = 1, U8 = 2 };

    void* data = nullptr;                 // 设备或主机裸指针，由 memKind 标注
    std::vector<int64_t> shape;           // {N,C,...}
    DType dtype = DType::F32;
    std::string name;                     // 输入/输出口名（如 "points"）
    bool onDevice = false;                // true = device buffer；false = pinned host
};

/** 模型描述（ModelRegistry 解析 model.schema.json 得到）。 */
struct ModelSpec {
    std::string algoId;            // 六 id 之一
    std::string version;          // MAJOR.MINOR.PATCH
    std::string backend;          // "ort" | "torch" | "trt" | "open3d"
    std::string weightPath;       // 按 backend 解析出的主权重（.onnx/.pt/.engine）
    std::string onnxPath;         // ONNX 源（TRT 首次构建用）
    std::string torchscriptPath;
    std::string enginePath;
    std::string sha256;
    uint64_t maxPoints = 250000;   // 单块上限（schema maximum 250000）
    bool needsSecondary = false;  // 配准为 true
    double normalizeVoxelCm = 0.0; // GeoTransformer 2.5cm；0 = 无需归一
    std::vector<std::string> inputNames;
    std::vector<std::string> outputNames;
    std::vector<std::string> classes;      // 缺陷类别表
    std::vector<std::string> metricsKeys;  // metrics_def 的 key 集合
    bool commercialOk = false;             // 许可证门禁：false 拒绝入库
};

/** 后端就绪状态（BACKEND_STATUS.md §2）—— UI 状态灯唯一数据源。 */
struct BackendStatus {
    const char* id = "";               // "ort" | "torch" | "trt" | "open3d"
    bool ready = false;                // 可选用
    const char* reason = "";           // ready=false 时中文原因；true 时空串
    bool cudaAvailable = false;        // cudaGetDeviceCount() > 0
    bool modelFilePresent = false;     // 对应格式权重存在
    bool engineFilePresent = false;    // TRT engine 已构建（仅 trt 有意义）
    const char* device = "CPU";        // "GPU" | "CPU"
};

/** 推理后端五方法接口。所有方法返回 PcdvStatus（六值），不抛异常跨界。 */
class IInferenceBackend {
public:
    virtual ~IInferenceBackend() = default;

    /** 就绪查询（UI 状态灯唯一数据源）；字符串指针指向内部静态存储，不得释放。 */
    virtual BackendStatus status() const = 0;

    /** 模型/engine 加载；失败返回 NO_MODEL / BACKEND_UNAVAILABLE / EXEC_FAILED。 */
    virtual PcdvStatus loadModel(const ModelSpec& spec) = 0;

    /** 共享主 CUDA stream + 同一 device buffer 绑定，零拷贝；未用后端返回 BACKEND_UNAVAILABLE。 */
    virtual PcdvStatus bind(PcdvStream stream, const TensorView& in, const TensorView& out) = 0;

    /** 异步提交到主 stream；调用方随后 wait()。 */
    virtual PcdvStatus runAsync() = 0;

    /** 显式同步；timeoutMs < 0 表示无限等待。 */
    virtual PcdvStatus wait(int timeoutMs = -1) = 0;
};

}  // namespace pcdv
