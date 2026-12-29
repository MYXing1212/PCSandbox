#include "ImageFrame.h"

namespace pcdv {

std::string ImageFrame::kindText() const {
    if (hasDepth()) return "深度+RGB";
    return sourceGray ? "灰度" : "RGB";
}

bool ImageFrame::depthOk(int x, int y) const {
    if (!hasDepth()) return false;
    if (x < 0 || y < 0 || x >= width || y >= height) return false;
    return depthValid[static_cast<size_t>(y) * static_cast<size_t>(width) +
                      static_cast<size_t>(x)] != 0;
}

}  // namespace pcdv
