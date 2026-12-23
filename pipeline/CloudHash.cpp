#include "CloudHash.h"

#include <QCryptographicHash>
#include <QtEndian>

#include <cmath>
#include <cstring>

namespace pcdv {

namespace {

void addU64(QCryptographicHash& h, quint64 v) {
    uchar buf[8];
    qToLittleEndian(v, buf);
    h.addData(QByteArrayView(reinterpret_cast<const char*>(buf), 8));
}

void addF32(QCryptographicHash& h, float f) {
    quint32 bits = 0;
    std::memcpy(&bits, &f, 4);
    uchar buf[4];
    qToLittleEndian(bits, buf);
    h.addData(QByteArrayView(reinterpret_cast<const char*>(buf), 4));
}

}  // namespace

CloudHashResult hashCloud(const PointCloud& cloud, int fullPointLimit, bool forceFull) {
    CloudHashResult r;
    const uint64_t n = cloud.count();
    r.points = static_cast<int>(n);
    if (fullPointLimit <= 0) fullPointLimit = 2000000;
    const bool useFull = forceFull || n <= static_cast<uint64_t>(fullPointLimit);
    const std::vector<float>& xyz = cloud.xyz();

    QCryptographicHash h(QCryptographicHash::Sha256);
    if (useFull) {
        r.mode = QStringLiteral("full");
        h.addData("pcdv.full.v1");
        addU64(h, static_cast<quint64>(n));
        if (n > 0) h.addData(QByteArrayView(reinterpret_cast<const char*>(xyz.data()),
                                            static_cast<qsizetype>(n * 3 * sizeof(float))));
    } else {
        r.mode = QStringLiteral("sampled");
        constexpr uint64_t kSampleCap = 100000;
        const uint64_t stride = (n + kSampleCap - 1) / kSampleCap;
        float bmin[3] = {0, 0, 0};
        float bmax[3] = {0, 0, 0};
        for (uint64_t i = 0; i < n; ++i) {
            for (int c = 0; c < 3; ++c) {
                const float v = xyz[static_cast<size_t>(i * 3 + c)];
                if (i == 0 || v < bmin[c]) bmin[c] = v;
                if (i == 0 || v > bmax[c]) bmax[c] = v;
            }
        }
        h.addData("pcdv.sampled.v1");
        addU64(h, static_cast<quint64>(n));
        addU64(h, stride);
        for (int c = 0; c < 3; ++c) addF32(h, bmin[c]);
        for (int c = 0; c < 3; ++c) addF32(h, bmax[c]);
        for (uint64_t i = 0; i < n; i += stride) {
            addF32(h, xyz[static_cast<size_t>(i * 3 + 0)]);
            addF32(h, xyz[static_cast<size_t>(i * 3 + 1)]);
            addF32(h, xyz[static_cast<size_t>(i * 3 + 2)]);
        }
    }
    r.hash = QString::fromLatin1(h.result().toHex());
    return r;
}

}  // namespace pcdv
