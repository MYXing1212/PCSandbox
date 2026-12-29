/** SegOnnxRunnerStub.cpp — 未找到 ONNX Runtime 时的分割模型运行时桩。 */

#include "SegOnnxRunner.h"

namespace pcdv::seg {

struct SegOnnxRunner::Impl {};

SegOnnxRunner::SegOnnxRunner() : m_impl(std::make_shared<Impl>()) {}
SegOnnxRunner& SegOnnxRunner::instance() {
    static SegOnnxRunner inst;
    return inst;
}
void SegOnnxRunner::setModelDir(const std::string&) {}
std::string SegOnnxRunner::modelDir() const { return std::string(); }
std::vector<SegModelEntry> SegOnnxRunner::models() const { return {}; }
bool SegOnnxRunner::available(const std::string&, std::string* why) const {
    if (why) *why = "ONNX Runtime 不可用（构建时未找到 onnxruntime）";
    return false;
}
std::string SegOnnxRunner::lastError() const { return "ONNX Runtime 不可用"; }
bool SegOnnxRunner::predict(const std::string&, const ImageFrame&, const PromptSet&, int, int,
                            std::vector<float>&, std::string& err) const {
    err = "ONNX Runtime 不可用（构建时未找到 onnxruntime）";
    return false;
}
bool SegOnnxRunner::predictRefine(const std::string&, const ImageFrame&, const std::vector<float>&,
                                  int, int, std::vector<float>&, std::string& err) const {
    err = "ONNX Runtime 不可用（构建时未找到 onnxruntime）";
    return false;
}

}  // namespace pcdv::seg
