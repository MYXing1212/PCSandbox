#include "PointBufferPool.h"

#include <QOpenGLContext>
#include <QOpenGLVersionFunctionsFactory>

#include <algorithm>
#include <cstring>
#include <limits>

namespace pcdv::render {
namespace {

/** 与 points.frag 的 std430 PointAttrib 逐字段对齐（24 字节）。 */
struct Attrib {
    float scalar;
    uint32_t label;
    uint32_t rgbPacked;
    float nx, ny, nz;
};
static_assert(sizeof(Attrib) == 24, "SSBO std430 layout mismatch");

}  // namespace

bool PointBufferPool::initialize() {
    QOpenGLContext* ctx = QOpenGLContext::currentContext();
    if (!ctx) return false;
    gl = QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_4_3_Core>(ctx);
    if (!gl) return false;
    gl->initializeOpenGLFunctions();

    gl->glGenVertexArrays(1, &m_vao);
    gl->glBindVertexArray(m_vao);
    gl->glGenBuffers(1, &m_vbo);
    gl->glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    gl->glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(kCapacity) * 16, nullptr,
                     GL_DYNAMIC_DRAW);
    gl->glEnableVertexAttribArray(0);
    gl->glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 16, nullptr);

    gl->glGenBuffers(1, &m_ssbo);
    gl->glBindBuffer(GL_SHADER_STORAGE_BUFFER, m_ssbo);
    gl->glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(kCapacity) * sizeof(Attrib),
                     nullptr, GL_DYNAMIC_DRAW);
    gl->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, m_ssbo);
    gl->glBindVertexArray(0);
    m_ready = true;
    return true;
}

void PointBufferPool::release() {
    if (!gl) return;
    if (m_vbo) gl->glDeleteBuffers(1, &m_vbo);
    if (m_ssbo) gl->glDeleteBuffers(1, &m_ssbo);
    if (m_vao) gl->glDeleteVertexArrays(1, &m_vao);
    m_vbo = m_ssbo = m_vao = 0;
    m_cloud = nullptr;
    m_slots.clear();
    m_resident = 0;
    m_ready = false;
}

void PointBufferPool::setCloud(const PointCloud& cloud) {
    m_cloud = &cloud;
    std::fill(m_slots.begin(), m_slots.end(), Slot{});
    m_cursor = 0;
    m_resident = 0;
    m_uploadedBytes = 0;
}

uint64_t PointBufferPool::allocSlot(uint32_t count) {
    while (m_cursor + count > kCapacity) {
        size_t victim = m_slots.size();
        uint64_t oldest = std::numeric_limits<uint64_t>::max();
        for (size_t i = 0; i < m_slots.size(); ++i) {
            if (m_slots[i].count && m_slots[i].stamp < oldest) {
                oldest = m_slots[i].stamp;
                victim = i;
            }
        }
        if (victim == m_slots.size()) return std::numeric_limits<uint64_t>::max();
        m_resident -= m_slots[victim].count;
        m_slots[victim] = Slot{};
    }
    const uint64_t begin = m_cursor;
    m_cursor += count;
    m_resident += count;
    return begin;
}

int PointBufferPool::findSlot(const OctreeLod& lod, const DrawRange& range) const {
    (void)lod;  // 槽位仅按节点编号索引，LOD 对象不参与判定
    const int node = range.node;
    if (node < 0 || static_cast<size_t>(node) >= m_slots.size()) return -1;
    return m_slots[static_cast<size_t>(node)].count ? node : -1;
}

void PointBufferPool::uploadAttribRange(uint64_t dst, const OctreeLod& lod,
                                        const DrawRange& range) {
    if (!m_cloud || !gl) return;
    std::vector<Attrib> attribs(range.count);
    const std::vector<uint8_t>& rgb = m_cloud->rgb();
    const std::vector<float>& normals = m_cloud->normals();
    const ScalarField* field = m_cloud->field(m_cloud->activeScalarIdx);
    for (uint32_t i = 0; i < range.count; ++i) {
        const uint64_t src = range.fromRepresentative ? lod.repIndex(range.begin + i)
                                                     : lod.sourceIndex(range.begin + i);
        Attrib& a = attribs[i];
        a.scalar = (field && src < field->size()) ? (*field)[static_cast<size_t>(src)] : 0.0f;
        a.label = (src < m_cloud->labels().size()) ? m_cloud->labels()[static_cast<size_t>(src)] : 0u;
        if (src * 3 + 2 < rgb.size()) {
            const auto r = static_cast<uint32_t>(rgb[3 * src]);
            const auto g = static_cast<uint32_t>(rgb[3 * src + 1]);
            const auto b = static_cast<uint32_t>(rgb[3 * src + 2]);
            a.rgbPacked = r | (g << 8) | (b << 16);
        } else {
            a.rgbPacked = 0;
        }
        const bool hasN = src * 3 + 2 < normals.size();
        a.nx = hasN ? normals[3 * src] : 0.0f;
        a.ny = hasN ? normals[3 * src + 1] : 0.0f;
        a.nz = hasN ? normals[3 * src + 2] : 1.0f;
    }
    gl->glBindBuffer(GL_SHADER_STORAGE_BUFFER, m_ssbo);
    gl->glBufferSubData(GL_SHADER_STORAGE_BUFFER, static_cast<GLintptr>(dst * sizeof(Attrib)),
                        static_cast<GLsizeiptr>(attribs.size() * sizeof(Attrib)), attribs.data());
}

bool PointBufferPool::uploadNode(const OctreeLod& lod, const DrawRange& range) {
    if (!m_cloud || !gl || range.count == 0) return false;
    const int node = range.node;
    if (node < 0) return false;
    if (static_cast<size_t>(node) >= m_slots.size()) m_slots.resize(static_cast<size_t>(node) + 1);

    const uint64_t dst = allocSlot(range.count);
    if (dst == std::numeric_limits<uint64_t>::max()) return false;
    Slot& slot = m_slots[static_cast<size_t>(node)];
    slot.begin = dst;
    slot.srcBegin = range.begin;
    slot.count = range.count;
    slot.fromRep = range.fromRepresentative;
    slot.stamp = ++m_clock;

    const std::vector<float>& xyz = m_cloud->xyz();
    std::vector<float> packed(static_cast<size_t>(range.count) * 4);
    for (uint32_t i = 0; i < range.count; ++i) {
        const uint64_t src = range.fromRepresentative ? lod.repIndex(range.begin + i)
                                                     : lod.sourceIndex(range.begin + i);
        packed[static_cast<size_t>(i) * 4] = xyz[3ULL * src];
        packed[static_cast<size_t>(i) * 4 + 1] = xyz[3ULL * src + 1];
        packed[static_cast<size_t>(i) * 4 + 2] = xyz[3ULL * src + 2];
        packed[static_cast<size_t>(i) * 4 + 3] = static_cast<float>(dst + i);  // SSBO 全局索引
    }
    gl->glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    gl->glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(dst * 16),
                        static_cast<GLsizeiptr>(packed.size() * sizeof(float)), packed.data());
    m_uploadedBytes += packed.size() * sizeof(float);
    uploadAttribRange(dst, lod, range);
    return true;
}

void PointBufferPool::prepare(const OctreeLod& lod, const std::vector<DrawRange>& ranges) {
    m_firsts.clear();
    m_counts.clear();
    m_firsts.reserve(static_cast<size_t>(ranges.size()));
    m_counts.reserve(static_cast<size_t>(ranges.size()));
    for (const DrawRange& r : ranges) {
        int node = findSlot(lod, r);
        if (node < 0 || m_slots[static_cast<size_t>(node)].count != r.count) {
            if (!uploadNode(lod, r)) continue;
            node = r.node;
        } else {
            m_slots[static_cast<size_t>(node)].stamp = ++m_clock;
        }
        m_firsts.push_back(static_cast<int>(m_slots[static_cast<size_t>(node)].begin));
        m_counts.push_back(static_cast<int>(r.count));
    }
}

void PointBufferPool::draw(const std::vector<DrawRange>& ranges) {
    if (!gl || !m_ready || ranges.empty() || m_firsts.empty()) return;
    (void)ranges;
    gl->glBindVertexArray(m_vao);
    gl->glMultiDrawArrays(GL_POINTS, m_firsts.data(), m_counts.data(),
                          static_cast<GLsizei>(m_firsts.size()));
    gl->glBindVertexArray(0);
}

void PointBufferPool::refreshAttributes(const OctreeLod& lod) {
    if (!gl || !m_cloud) return;
    for (size_t node = 0; node < m_slots.size(); ++node) {
        const Slot& s = m_slots[node];
        if (!s.count) continue;
        const DrawRange range{static_cast<int>(node), s.srcBegin, s.count, s.fromRep};
        uploadAttribRange(s.begin, lod, range);  // 只动 SSBO，不重建八叉树与几何 VBO
    }
}

}  // namespace pcdv::render
