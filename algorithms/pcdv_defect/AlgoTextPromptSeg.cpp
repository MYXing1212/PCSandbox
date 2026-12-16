/** AlgoTextPromptSeg.cpp — 文本提示分割：网络输出按目标类别过滤 + 关键词/曲率回退。 */

#include "AlgoTextPromptSeg.h"

#include "DefectAlgoCommon.h"
#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"

#include <cctype>
#include <string>
#include <vector>

namespace pcdv::algo {
namespace {
bool blank(const std::string& s) {
    for (unsigned char ch : s)
        if (!std::isspace(ch)) return false;
    return true;
}
}  // namespace

PcdvStatus runTextPromptSegNet(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                               const std::string& prompt, std::string* usedBackend,
                               std::string* usedDevice) {
    if (blank(prompt)) return PCDV_ERR_INVALID_ARG;
    const PcdvStatus st = runPatchSegNet(req, out, "defect.text-prompt-seg", 6, "text-prompt",
                                         usedBackend, usedDevice);
    if (st != PCDV_OK) return st;
    const int target = promptToClassId(prompt);
    for (uint64_t i = 0; i < out.out_count; ++i) {
        if (out.out_labels && out.out_labels[i] != target) out.out_labels[i] = 0;
    }
    return PCDV_OK;
}

PcdvStatus runTextPromptSeg(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                            const std::string& prompt, double threshold, uint64_t chunkPoints,
                            std::string* note) {
    if (blank(prompt)) return PCDV_ERR_INVALID_ARG;
    const uint64_t n = req->input.count;
    if (n == 0) return PCDV_ERR_INVALID_ARG;
    const int target = promptToClassId(prompt);
    const float thr = static_cast<float>(threshold > 0.0 ? threshold : 0.02);

    std::vector<float> curv;
    const PcdvStatus st = computeCurvature(req->input.xyz, n, 16, chunkPoints, req,
                                           "text-prompt-seg", curv);
    if (st != PCDV_OK) return st;
    if (!allocLabels(out, n) || !allocScalar(out, n) || !allocXyz(out, n))
        return PCDV_ERR_EXEC_FAILED;
    copyXyz(req, out);
    for (uint64_t i = 0; i < n; ++i) {
        const float c = curv[static_cast<size_t>(i)];
        out.out_scalar[i] = c;
        out.out_labels[i] = c > thr ? static_cast<uint8_t>(target) : 0;
    }
    if (note)
        *note = "文本提示分割模型/后端不可用，已回退关键词+曲率基线（目标类别 " +
                std::to_string(target) + "）";
    reportProgress(req, 1.0, "text-prompt-seg-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
