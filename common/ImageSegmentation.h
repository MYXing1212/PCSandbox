#pragma once

/**
 * ImageSegmentation.h — 交互式图像实例分割引擎（纯 C++，无 Qt/OpenCV 依赖）。
 *
 * 主模型（SegMainModel，可切换）：
 *   深度学习（ONNX，经 SegDlProvider 注入）：
 *     - PromptUnet  : PromptUNet 轻量 U-Net 交互分割（RGB/灰度 + 深度 + 正/负点 + 区域）
 *     - PromptAspp  : PromptASPP 多尺度空洞卷积交互分割
 *     - SaliencyNet : SaliencyNet 无提示显著性 FPN（可无提示自动分割；有提示时按提示选目标）
 *   传统方法：
 *     - ClassicGraphCut   : 直方图（Lab+深度）数据项 + 对比度敏感平滑项的图割（GrabCut 式）
 *     - ClassicRegionGrow : 种子优先队列区域生长（前景/背景似然比 + 邻域连通）
 *     - ClassicWatershed  : 梯度图上的标记控制分水岭（前景/背景标记竞争）
 * 后处理辅助（SegAssist，可切换）：
 *     None / GuidedFilter（全分辨率引导滤波）/ RegionGrow（带内区域生长精修）/
 *     Watershed（梯度分水岭修边）/ GraphCut（图割融合，DL 概率作为一元先验）/
 *     DeepRefine（DeepRefine ONNX 边界细化网络）
 * 相似目标：由主目标颜色/深度模型生成候选概率图 → 连通域 → 直方图 + 形状相似度打分。
 *
 * 结果 labelMap 与 ImageFrame 同尺寸：0=背景，1=主目标，2..N=相似目标（按相似度降序）。
 */

#include "ImageFrame.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace pcdv::seg {

struct PromptPoint {
    float x = 0.0f;
    float y = 0.0f;
    bool positive = true;
};

enum class RegionKind { None = 0, Rect = 1, Circle = 2, Lasso = 3 };

struct PromptRegion {
    RegionKind kind = RegionKind::None;
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;              // 矩形（左上角 + 宽高）
    float cx = 0.0f, cy = 0.0f, r = 0.0f;                     // 圆
    std::vector<std::pair<float, float>> polygon;             // 套索（图像像素顶点）
    bool valid() const;
    std::string kindText() const;
};

struct PromptSet {
    std::vector<PromptPoint> points;
    PromptRegion region;
    bool empty() const { return points.empty() && region.kind == RegionKind::None; }
    int positiveCount() const;
    int negativeCount() const;
    void clear() { points.clear(); region = PromptRegion(); }
};

/** 主分割模型（自训 DL 三种 + 开源 SOTA 五种 + 传统三种）。 */
enum class SegMainModel {
    PromptUnet = 0,
    PromptAspp = 1,
    SaliencyNet = 2,
    ClassicGraphCut = 3,
    ClassicRegionGrow = 4,
    ClassicWatershed = 5,
    SlimSam = 6,        // SlimSAM-77（SAM ViT-B 结构剪枝 + 8bit 量化，Apache-2.0）
    MobileSam = 7,      // MobileSAM（TinyViT 编码器，MIT）
    Sam2Tiny = 8,       // SAM 2.1 Hiera-Tiny（Apache-2.0）
    DinoV3Proto = 9,    // DINOv3 ViT-S/16 冻结补丁特征 + 正负原型余弦匹配（免训练）
    PicoSam3 = 10,      // PicoSAM3（1.37M 纯 CNN，ROI 框提示，Apache-2.0）
};

/** 后处理/辅助方法。 */
enum class SegAssist {
    None = 0,
    GuidedFilter = 1,
    RegionGrow = 2,
    Watershed = 3,
    GraphCut = 4,
    DeepRefine = 5,
};

inline bool isDlModel(SegMainModel m) {
    return m == SegMainModel::PromptUnet || m == SegMainModel::PromptAspp ||
           m == SegMainModel::SaliencyNet || m == SegMainModel::SlimSam ||
           m == SegMainModel::MobileSam || m == SegMainModel::Sam2Tiny ||
           m == SegMainModel::DinoV3Proto || m == SegMainModel::PicoSam3;
}
std::string mainModelId(SegMainModel m);     // "prompt_unet" / ... / "classic_graphcut"
std::string mainModelName(SegMainModel m);   // 中文显示名
std::string assistId(SegAssist a);
std::string assistName(SegAssist a);

struct SegOptions {
    SegMainModel model = SegMainModel::ClassicGraphCut;   // 默认传统图割（无 DL 模型时也稳定可用）
    SegAssist assist = SegAssist::GuidedFilter;
    bool findSimilar = true;              // 同时搜索相似目标
    double similarityThreshold = 0.78;    // 相似目标接受阈值 0.3..0.99
    double depthWeight = 0.65;            // 深度权重 0..1（仅深度+RGB 生效）
    double minAreaRatio = 0.12;           // 相似目标最小面积 / 主目标面积
    double maxAreaRatio = 4.0;            // 相似目标最大面积 / 主目标面积
    double edgeSensitivity = 0.5;         // 边界敏感度 0..1（平滑项强度）
    int maxInstances = 12;                // 含主目标在内的实例上限 1..64
    int maxWorkingDim = 448;              // 工作分辨率长边上限（性能/精度折中）
    int iterations = 2;                   // 仅点提示时的图割迭代轮数（1..3；区域提示固定 1 轮）
    bool refineBoundary = true;           // 全分辨率引导滤波细化（assist=None 或 DeepRefine 时关闭）
};

struct SegInstance {
    int label = 0;              // 1..N
    bool primary = false;
    double similarity = 1.0;    // 主目标=1；相似目标=综合得分
    int area = 0;               // 像素数（全分辨率）
    double areaRatio = 0.0;     // 面积 / 整图
    int bx = 0, by = 0, bw = 0, bh = 0;
    double cx = 0.0, cy = 0.0;
    double meanRgb[3] = {0.0, 0.0, 0.0};
    double meanDepth = 0.0;     // 已标定=mm，未标定=原始值；无深度=0
    bool hasDepth = false;
};

struct SegResult {
    bool ok = false;
    std::string error;
    int width = 0, height = 0;
    int elapsedMs = 0;
    bool usedDepth = false;
    bool findSimilar = false;
    bool dlUsed = false;                     // 主模型或辅助真正执行了深度学习推理
    bool autoSegmented = false;              // 无提示（SaliencyNet 自动模式）
    std::string sourceKind;
    std::string engine;                      // "dl:prompt_unet" / "classic:graphcut" ...
    std::string assist;                      // "guided" / "watershed" / ...
    std::string note;                        // 回退/提示信息
    std::vector<uint8_t> labelMap;
    std::vector<SegInstance> instances;
    PromptSet prompts;
    SegOptions options;

    const SegInstance* primary() const;
    const SegInstance* find(int label) const;
    int instanceCount() const { return static_cast<int>(instances.size()); }
    /** 主目标二值掩膜（0/255，宽×高）。 */
    std::vector<uint8_t> primaryMask() const;
    /** 指定标签的二值掩膜（0/255）。 */
    std::vector<uint8_t> maskOf(int label) const;
    /** 相似目标数量（不含主目标）。 */
    int similarCount() const { return instances.size() > 1 ? static_cast<int>(instances.size()) - 1 : 0; }
};

/** 深度学习推理提供者（由 inference/SegOnnxRunner 实现；引擎本身不依赖 ORT）。 */
class SegDlProvider {
public:
    virtual ~SegDlProvider() = default;
    /** 模型是否可用（文件存在且运行时已加载）；why 返回原因。 */
    virtual bool available(const std::string& modelId, std::string* why = nullptr) const = 0;
    /** 交互/显著性模型推理：输出 outW×outH 的前景概率图（0..1，与图像同布局）。 */
    virtual bool predict(const std::string& modelId, const ImageFrame& frame, const PromptSet& prompts,
                         int outW, int outH, std::vector<float>& prob, std::string& err) const = 0;
    /** 边界细化模型推理：coarse 为 w×h 的粗掩膜（0..1），输出同尺寸细化概率。 */
    virtual bool predictRefine(const std::string& modelId, const ImageFrame& frame,
                               const std::vector<float>& coarse, int w, int h,
                               std::vector<float>& refined, std::string& err) const = 0;
};

/** 标签 → 显示/导出统一调色板（与 UI 叠加层、导出 overlay 共用；label 从 1 开始）。 */
void instanceColor(int label, uint8_t rgb[3]);

/** 执行一次交互式分割。dl 为空且选择 DL 模型时返回失败（error 给出原因）。 */
SegResult segmentImage(const ImageFrame& frame, const PromptSet& prompts,
                       const SegOptions& options = SegOptions(),
                       const SegDlProvider* dl = nullptr);

}  // namespace pcdv::seg
