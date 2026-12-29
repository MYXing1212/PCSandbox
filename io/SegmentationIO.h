#pragma once

/**
 * SegmentationIO.h — 分割结果导出（掩膜 PNG / 叠加图 PNG / 结果 JSON）。
 *
 * 导出文件约定（exportSegmentationPackage 写入 dir）：
 *   mask_primary.png  8bit 灰度 0/255 主目标掩膜
 *   mask_labels.png   8bit 灰度 0=背景，1=主目标，2..N=相似目标（标签图）
 *   overlay.png       RGB 叠加图（原图 + 实例色 55% 混合）
 *   result.json       元数据：来源/提示/参数/引擎/实例几何与统计
 */

#include "../common/ImageFrame.h"
#include "../common/ImageSegmentation.h"

#include <string>
#include <vector>

namespace pcdv::seg {

/** 写掩膜 PNG：label>0 写指定实例二值掩膜；label==0 写主目标二值掩膜；label<0 写标签图（0..N）。 */
bool writeMaskPng(const SegResult& result, int label, const std::string& path, std::string& err);

/** 写叠加图 PNG（RGB，原图与实例色混合；实例颜色与 UI 调色板一致）。 */
bool writeOverlayPng(const SegResult& result, const ImageFrame& frame, const std::string& path, std::string& err);

/** 写结果 JSON。 */
bool writeResultJson(const SegResult& result, const std::string& path, std::string& err,
                     const std::vector<std::string>& files = {});

/** 导出完整结果包到 dir（自动创建目录）；written 返回写出的文件路径列表。 */
bool exportSegmentationPackage(const SegResult& result, const ImageFrame& frame, const std::string& dir,
                               std::string& err, std::vector<std::string>* written = nullptr);

}  // namespace pcdv::seg
