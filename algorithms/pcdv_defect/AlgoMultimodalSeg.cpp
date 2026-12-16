/** AlgoMultimodalSeg.cpp — 多模态缺陷检测：DL patch 推理 + 深度融合/曲率确定性回退。 */

#include "AlgoMultimodalSeg.h"

#include "DefectAlgoCommon.h"
#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace pcdv::algo {

PcdvStatus runMultimodalSegNet(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                               std::string* usedBackend, std::string* usedDevice) {
    return runPatchSegNet(req, out, "defect.multimodal-seg", 6, "multimodal-seg",
                          usedBackend, usedDevice);
}

PcdvStatus runMultimodalSeg(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                            double threshold, uint64_t chunkPoints, std::string* note) {
    const uint64_t n = req->input.count;
    if (n == 0) return PCDV_ERR_INVALID_ARG;
    const uint64_t cp = chunkPoints > 0 ? chunkPoints : 250000;
    const float thr = static_cast<float>(threshold > 0.0 ? threshold : 0.02);

    std::vector<float> curv;
    PcdvStatus st = computeCurvature(req->input.xyz, n, 16, cp, req, "multimodal-seg", curv);
    if (st != PCDV_OK) return st;

    const bool hasDepth = req->depth.depth != nullptr && req->depth.w > 0 && req->depth.h > 0;
    std::vector<float> depthScore(static_cast<size_t>(n), 0.0f);
    float depthGate = 1e30f;
    if (hasDepth) {
        const uint32_t w = req->depth.w, h = req->depth.h;
        const uint16_t* raw = req->depth.depth;
        // 物理深度：标定非零时 raw*scale+offset，否则按归一化值处理。
        const bool calib = (req->depth.scale != 0.0f || req->depth.offset != 0.0f);
        std::vector<float> dm(static_cast<size_t>(w) * static_cast<size_t>(h), 0.0f);
        std::vector<uint8_t> valid(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                const size_t o = static_cast<size_t>(y) * w + x;
                if (raw[o] == 0) continue;
                valid[o] = 1;
                dm[o] = calib ? static_cast<float>(raw[o]) * req->depth.scale + req->depth.offset
                              : static_cast<float>(raw[o]);
            }
        }
        // 深度梯度幅值：中心差分，邻域无效时退化单侧差分。
        std::vector<float> grad(static_cast<size_t>(w) * static_cast<size_t>(h), 0.0f);
        double sum = 0.0;
        size_t cnt = 0;
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                const size_t o = static_cast<size_t>(y) * w + x;
                if (!valid[o]) continue;
                float gx = 0.0f, gy = 0.0f;
                if (x > 0 && x + 1 < w && valid[o - 1] && valid[o + 1])
                    gx = (dm[o + 1] - dm[o - 1]) * 0.5f;
                if (y > 0 && y + 1 < h && valid[o - w] && valid[o + w])
                    gy = (dm[o + w] - dm[o - w]) * 0.5f;
                grad[o] = std::sqrt(gx * gx + gy * gy);
                sum += grad[o];
                ++cnt;
            }
        }
        const float mean = cnt > 0 ? static_cast<float>(sum / static_cast<double>(cnt)) : 0.0f;
        double var = 0.0;
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                const size_t o = static_cast<size_t>(y) * w + x;
                if (!valid[o]) continue;
                const double d = grad[o] - mean;
                var += d * d;
            }
        }
        const float stdv = cnt > 0 ? static_cast<float>(std::sqrt(var / static_cast<double>(cnt))) : 0.0f;
        depthGate = mean + 2.0f * stdv;
        const float gmax = std::max(depthGate, 1e-6f);

        // 点云 XY 包围盒 → 像素坐标，取对应深度梯度作融合分数。
        float minx = req->input.xyz[0], maxx = req->input.xyz[0];
        float miny = req->input.xyz[1], maxy = req->input.xyz[1];
        for (uint64_t i = 0; i < n; ++i) {
            minx = std::min(minx, req->input.xyz[3 * i]);
            maxx = std::max(maxx, req->input.xyz[3 * i]);
            miny = std::min(miny, req->input.xyz[3 * i + 1]);
            maxy = std::max(maxy, req->input.xyz[3 * i + 1]);
        }
        const float dx = std::max(maxx - minx, 1e-6f);
        const float dy = std::max(maxy - miny, 1e-6f);
        for (uint64_t i = 0; i < n; ++i) {
            if ((i % cp) == 0 && cancelled(req)) return PCDV_ERR_ABORTED;
            const float fu = (req->input.xyz[3 * i] - minx) / dx;
            const float fv = (req->input.xyz[3 * i + 1] - miny) / dy;
            const uint32_t px = static_cast<uint32_t>(std::min(static_cast<float>(w - 1),
                                                               std::max(0.0f, fu * static_cast<float>(w - 1))));
            const uint32_t py = static_cast<uint32_t>(std::min(static_cast<float>(h - 1),
                                                               std::max(0.0f, fv * static_cast<float>(h - 1))));
            const size_t o = static_cast<size_t>(py) * w + px;
            if (valid[o]) depthScore[static_cast<size_t>(i)] = grad[o] / gmax;
        }
    }

    if (!allocLabels(out, n) || !allocScalar(out, n) || !allocXyz(out, n))
        return PCDV_ERR_EXEC_FAILED;
    copyXyz(req, out);
    for (uint64_t i = 0; i < n; ++i) {
        if ((i % cp) == 0 && cancelled(req)) return PCDV_ERR_ABORTED;
        const float c = curv[static_cast<size_t>(i)];
        const float d = depthScore[static_cast<size_t>(i)];
        float fused = c;
        bool bad = c > thr;
        if (hasDepth) {
            fused = c + 0.5f * d;
            bad = bad || (d > 0.5f && depthGate < 1e29f);
        }
        out.out_scalar[i] = fused;
        out.out_labels[i] = bad ? 1 : 0;
    }
    if (note) {
        if (hasDepth)
            *note = "多模态缺陷检测模型/后端不可用，已回退深度融合（曲率+深度梯度）基线";
        else
            *note = "多模态缺陷检测模型/后端不可用，且未提供深度图，已回退曲率异常基线";
    }
    reportProgress(req, 1.0, "multimodal-seg-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
