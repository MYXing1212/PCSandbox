#include "ScalarField.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace pcdv {

void ScalarField::ensureStats() const {
    if (m_statsValid) return;
    m_min = std::numeric_limits<float>::infinity();
    m_max = -std::numeric_limits<float>::infinity();
    m_nanCount = 0;
    for (float v : m_data) {
        if (std::isnan(v)) {
            ++m_nanCount;
            continue;
        }
        m_min = std::min(m_min, v);
        m_max = std::max(m_max, v);
    }
    if (!(m_min <= m_max)) {  // 全空 / 全 NaN
        m_min = 0.0f;
        m_max = 0.0f;
    }
    m_statsValid = true;
}

}  // namespace pcdv
