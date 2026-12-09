#include "DepthImage.h"

#include <algorithm>

namespace pcdv {

void DepthImage::normalized(std::vector<float>& out) const {
    const auto [lo, hi] = rawRange();
    out.resize(m_pixels.size());
    const float span = (hi > lo) ? static_cast<float>(hi - lo) : 1.0f;
    const float flo = static_cast<float>(lo);
    for (size_t i = 0; i < m_pixels.size(); ++i) {
        out[i] = (static_cast<float>(m_pixels[i]) - flo) / span;
    }
}

std::pair<uint16_t, uint16_t> DepthImage::rawRange() const {
    if (m_pixels.empty()) return {0, 0};
    auto it = std::minmax_element(m_pixels.begin(), m_pixels.end());
    return {*it.first, *it.second};
}

}  // namespace pcdv
