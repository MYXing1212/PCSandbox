#pragma once

/**
 * SegOnnxRunner.h — 分割页签 ONNX 模型运行时（实现 common 的 SegDlProvider）。
 *
 * 模型清单与权重位于 models/segmentation/（seg_models.json + *.onnx），
 * 搜索顺序：setModelDir() > 环境变量 PCDV_SEG_MODELS_DIR > <exe>/../models/segmentation >
 *           ./out/models/segmentation > ./models/segmentation > 上级目录 models/segmentation。
 *
 * 支持五类模型后端（由 seg_models.json 的 kind 字段决定）：
 *   1. 自训稠密模型（kind=prompt / saliency / refiner）：
 *      prompt 7 通道 [R,G,B,Depth,Pos,Neg,Region]，saliency 4 通道 [R,G,B,Depth]，
 *      refiner 5 通道 [R,G,B,Coarse,Depth]；等比缩放到 input_size（默认 160）。
 *   2. SAM 1 系两段式（kind=sam1，SlimSAM / MobileSAM）：编码器 1024 长边 letterbox 图像嵌入
 *      （按模型缓存，同一图像多次点选只编码一次）+ 提示编码/掩码解码。区域提示（矩形/圆/套索）
 *      转多点正负提示（SlimSAM / MobileSAM 的解码器无独立 box 输入）。
 *   3. SAM 2 系两段式（kind=sam2，SAM 2.1 Hiera-Tiny）：编码器输出 3 级 FPN 嵌入；
 *      解码器支持 input_points / input_labels / input_boxes（区域提示直接给框 + 内点）。
 *   4. DINOv3 原型分割（kind=dino_proto）：DINOv3 ViT-S/16 冻结补丁特征，按图像均值中心化后
 *      与正/负提示原型做余弦匹配（免训练，可在任意分辨率网格上工作）。
 *   5. PicoSAM3 ROI 框提示（kind=pico）：1.37M 纯 CNN；提示框外扩 10% 取方形 ROI → 96×96 推理
 *      → 双线性回填。区域提示直接取包围盒；纯点提示按 0.2×短边首框 + 第二遍自收敛近似。
 *
 * 环境变量 PCDV_SEG_CUDA=1 时尝试 CUDA EP（失败自动回退 CPU）。
 * 所有模型推理的公共预处理约定与 tools/train/train_seg_models.py 对齐。
 */

#include "../common/ImageSegmentation.h"

#include <memory>
#include <string>
#include <vector>

namespace pcdv::seg {

struct SegModelEntry {
    std::string id;
    std::string shortName;
    std::string displayName;
    std::string kind;          // prompt | saliency | refiner | sam1 | sam2 | dino_proto | pico
    std::string description;
    std::string file;          // 主模型（稠密模型 / SAM 编码器）
    std::string path;          // 解析后的绝对路径
    std::string decoderFile;   // 两段式模型的解码器（SAM1/SAM2）
    std::string decoderPath;
    std::string dataFile;        // 主模型外置权重（*.onnx_data，可空）
    std::string decoderDataFile; // 解码器外置权重（可空）
    std::string prep;          // sam1 预处理/解码接口变体：slimsam | mobilesam
    std::string license;       // SPDX 标识（供 UI/文档展示）
    std::string origin;        // 来源：论文/HF 仓库/训练脚本
    double paramsM = 0.0;      // 参数量（百万）
    int inputSize = 160;
    int inChannels = 7;
    bool fileExists = false;
};

class SegOnnxRunner : public SegDlProvider {
public:
    static SegOnnxRunner& instance();

    /** 覆盖模型目录（测试/部署可显式指定）；空串恢复自动搜索。 */
    void setModelDir(const std::string& dir);
    std::string modelDir() const;
    /** 模型清单（按 seg_models.json 顺序；文件缺失也列出，fileExists=false）。 */
    std::vector<SegModelEntry> models() const;
    /** 按 id 查条目（不存在返回 false）。 */
    bool entry(const std::string& modelId, SegModelEntry* out) const;

    bool available(const std::string& modelId, std::string* why = nullptr) const override;
    /** 只检查权重文件是否齐全（不加载会话，供下拉框快速判定「未就绪」）。 */
    bool filesReady(const std::string& modelId, std::string* why = nullptr) const;
    bool predict(const std::string& modelId, const ImageFrame& frame, const PromptSet& prompts,
                 int outW, int outH, std::vector<float>& prob, std::string& err) const override;
    bool predictRefine(const std::string& modelId, const ImageFrame& frame,
                       const std::vector<float>& coarse, int w, int h,
                       std::vector<float>& refined, std::string& err) const override;

    /** 最近一次错误（调试/状态栏用）。 */
    std::string lastError() const;

private:
    SegOnnxRunner();
    struct Impl;
    std::shared_ptr<Impl> m_impl;
};

}  // namespace pcdv::seg
