#pragma once

/**
 * SegOnnxRunner.h — 分割页签 ONNX 模型运行时（实现 common 的 SegDlProvider）。
 *
 * 模型清单与权重位于 models/segmentation/（seg_models.json + *.onnx），
 * 搜索顺序：setModelDir() > 环境变量 PCDV_SEG_MODELS_DIR > <exe>/../models/segmentation >
 *           ./out/models/segmentation > ./models/segmentation > 上级目录 models/segmentation。
 *
 * 预处理与 tools/train/train_seg_models.py 严格对齐：
 *   prompt 模型 7 通道 [R,G,B,Depth,Pos,Neg,Region]；saliency 4 通道 [R,G,B,Depth]；
 *   refiner 5 通道 [R,G,B,Coarse,Depth]；图像等比缩放到 160×160（非等比拉伸，与训练一致），
 *   RGB/深度归一化到 0..1；点提示为 2.6px 半径圆盘；区域按全图坐标栅格化填充。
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
    std::string kind;          // prompt | saliency | refiner
    std::string description;
    std::string file;
    std::string path;          // 解析后的绝对路径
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

    bool available(const std::string& modelId, std::string* why = nullptr) const override;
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
