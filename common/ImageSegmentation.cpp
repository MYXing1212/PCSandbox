/** ImageSegmentation.cpp — 交互式图像实例分割引擎实现（详见头文件说明）。 */

#include "ImageSegmentation.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>
#include <queue>

namespace pcdv::seg {

namespace {

constexpr int kColorBins = 8;
constexpr int kColorHistN = kColorBins * kColorBins * kColorBins;  // 512
constexpr int kDepthBins = 16;

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline double clampd(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }

struct Lab {
    float L = 0.0f, a = 0.0f, b = 0.0f;
};

inline float labDist2(const Lab& x, const Lab& y) {
    const float dl = x.L - y.L, da = x.a - y.a, db = x.b - y.b;
    return dl * dl + da * da + db * db;
}

float srgbToLinear(int c) {
    const float v = static_cast<float>(c) / 255.0f;
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

Lab rgbToLab(const uint8_t* p) {
    static float lut[256];
    static bool ready = false;
    if (!ready) {
        for (int i = 0; i < 256; ++i) lut[i] = srgbToLinear(i);
        ready = true;
    }
    const float r = lut[p[0]], g = lut[p[1]], b = lut[p[2]];
    const float X = (0.4124564f * r + 0.3575761f * g + 0.1804375f * b) / 0.95047f;
    const float Y = 0.2126729f * r + 0.7151522f * g + 0.0721750f * b;
    const float Z = (0.0193339f * r + 0.1191920f * g + 0.9503041f * b) / 1.08883f;
    const auto f = [](float t) {
        return t > 0.008856f ? std::cbrt(t) : (7.787f * t + 16.0f / 116.0f);
    };
    const float fx = f(X), fy = f(Y), fz = f(Z);
    Lab out;
    out.L = 116.0f * fy - 16.0f;
    out.a = 500.0f * (fx - fy);
    out.b = 200.0f * (fy - fz);
    return out;
}

inline int colorBin(const Lab& c) {
    const int l = std::clamp(static_cast<int>(c.L * 0.08f), 0, kColorBins - 1);
    const int a = std::clamp(static_cast<int>((c.a + 128.0f) / 256.0f * kColorBins), 0, kColorBins - 1);
    const int b = std::clamp(static_cast<int>((c.b + 128.0f) / 256.0f * kColorBins), 0, kColorBins - 1);
    return (l * kColorBins + a) * kColorBins + b;
}

inline int depthBin(float t) {
    return std::clamp(static_cast<int>(t * kDepthBins), 0, kDepthBins - 1);
}

/** 颜色/深度直方图（平滑 + 拉普拉斯平滑后为概率分布）。 */
struct Hist {
    std::array<float, kColorHistN> c{};
    std::array<float, kDepthBins> d{};
    double cn = 0.0;
    double dn = 0.0;
    std::array<float, kColorHistN> pc{};
    std::array<float, kDepthBins> pd{};

    void add(const Lab& lab, float depthT) {
        c[static_cast<size_t>(colorBin(lab))] += 1.0f;
        cn += 1.0;
        if (depthT >= 0.0f) {
            d[static_cast<size_t>(depthBin(depthT))] += 1.0f;
            dn += 1.0;
        }
    }

    void finalize() {
        // 3D 1-2-1 平滑（沿 L / a / b 三轴）
        std::array<float, kColorHistN> tmp = c;
        const int stride[3] = {kColorBins * kColorBins, kColorBins, 1};
        for (int axis = 0; axis < 3; ++axis) {
            const int st = stride[axis];
            std::array<float, kColorHistN> src = tmp;
            for (int i = 0; i < kColorHistN; ++i) {
                const int coord = (i / st) % kColorBins;
                const int prev = coord > 0 ? i - st : i;
                const int next = coord + 1 < kColorBins ? i + st : i;
                tmp[static_cast<size_t>(i)] = 0.25f * src[static_cast<size_t>(prev)] +
                                              0.5f * src[static_cast<size_t>(i)] +
                                              0.25f * src[static_cast<size_t>(next)];
            }
        }
        double sumC = 0.0;
        for (float v : tmp) sumC += v;
        if (sumC <= 0.0) {
            for (int i = 0; i < kColorHistN; ++i) pc[static_cast<size_t>(i)] = 1.0f / kColorHistN;
        } else {
            const double denom = sumC + 0.5 * kColorHistN;
            for (int i = 0; i < kColorHistN; ++i)
                pc[static_cast<size_t>(i)] = static_cast<float>((tmp[static_cast<size_t>(i)] + 0.5) / denom);
        }
        // 1D 深度直方图平滑
        std::array<float, kDepthBins> dt = d;
        for (int i = 0; i < kDepthBins; ++i) {
            const float prev = d[static_cast<size_t>(std::max(0, i - 1))];
            const float next = d[static_cast<size_t>(std::min(kDepthBins - 1, i + 1))];
            dt[static_cast<size_t>(i)] = 0.25f * prev + 0.5f * d[static_cast<size_t>(i)] + 0.25f * next;
        }
        double sumD = 0.0;
        for (float v : dt) sumD += v;
        if (sumD <= 0.0) {
            for (int i = 0; i < kDepthBins; ++i) pd[static_cast<size_t>(i)] = 1.0f / kDepthBins;
        } else {
            const double denom = sumD + 0.5 * kDepthBins;
            for (int i = 0; i < kDepthBins; ++i)
                pd[static_cast<size_t>(i)] = static_cast<float>((dt[static_cast<size_t>(i)] + 0.5) / denom);
        }
    }
};

struct WorkImage {
    int w = 0, h = 0;
    double ax = 1.0, ay = 1.0;           // full → work 比例
    std::vector<float> L, A, B;
    std::vector<float> d;                 // 归一化深度 0..1；<0 无效
    bool hasDepth = false;

    inline Lab lab(int i) const { return Lab{L[static_cast<size_t>(i)], A[static_cast<size_t>(i)], B[static_cast<size_t>(i)]}; }
};

WorkImage buildWorkImage(const ImageFrame& frame, int maxDim, double depthWeight) {
    WorkImage w;
    const int fw = frame.width, fh = frame.height;
    const double s = std::min(1.0, static_cast<double>(maxDim) / static_cast<double>(std::max(fw, fh)));
    w.w = std::max(1, static_cast<int>(std::lround(fw * s)));
    w.h = std::max(1, static_cast<int>(std::lround(fh * s)));
    w.ax = static_cast<double>(w.w) / fw;
    w.ay = static_cast<double>(w.h) / fh;
    const size_t n = static_cast<size_t>(w.w) * static_cast<size_t>(w.h);
    w.L.resize(n);
    w.A.resize(n);
    w.B.resize(n);
    for (int y = 0; y < w.h; ++y) {
        const int y0 = std::clamp(static_cast<int>(std::floor(y / w.ay)), 0, fh - 1);
        const int y1 = std::clamp(static_cast<int>(std::ceil((y + 1) / w.ay)), y0 + 1, fh);
        for (int x = 0; x < w.w; ++x) {
            const int x0 = std::clamp(static_cast<int>(std::floor(x / w.ax)), 0, fw - 1);
            const int x1 = std::clamp(static_cast<int>(std::ceil((x + 1) / w.ax)), x0 + 1, fw);
            double r = 0, g = 0, b = 0;
            int cnt = 0;
            for (int yy = y0; yy < y1; ++yy) {
                const uint8_t* row = frame.rgb.data() + static_cast<size_t>(yy) * fw * 3;
                for (int xx = x0; xx < x1; ++xx) {
                    const size_t o = static_cast<size_t>(xx) * 3;
                    r += row[o];
                    g += row[o + 1];
                    b += row[o + 2];
                    ++cnt;
                }
            }
            const uint8_t rgb[3] = {static_cast<uint8_t>(std::lround(r / std::max(1, cnt))),
                                    static_cast<uint8_t>(std::lround(g / std::max(1, cnt))),
                                    static_cast<uint8_t>(std::lround(b / std::max(1, cnt)))};
            const Lab lab = rgbToLab(rgb);
            const size_t idx = static_cast<size_t>(y) * w.w + x;
            w.L[idx] = lab.L;
            w.A[idx] = lab.a;
            w.B[idx] = lab.b;
        }
    }

    w.hasDepth = frame.hasDepth();
    w.d.assign(n, -1.0f);
    if (w.hasDepth && depthWeight > 0.01) {
        const float span = frame.depthMax - frame.depthMin;
        if (span > 1e-6f) {
            std::vector<float> tmp(n, -1.0f);
            std::vector<uint8_t> tmpValid(n, 0);
            for (int y = 0; y < w.h; ++y) {
                const int y0 = std::clamp(static_cast<int>(std::floor(y / w.ay)), 0, fh - 1);
                const int y1 = std::clamp(static_cast<int>(std::ceil((y + 1) / w.ay)), y0 + 1, fh);
                for (int x = 0; x < w.w; ++x) {
                    const int x0 = std::clamp(static_cast<int>(std::floor(x / w.ax)), 0, fw - 1);
                    const int x1 = std::clamp(static_cast<int>(std::ceil((x + 1) / w.ax)), x0 + 1, fw);
                    double acc = 0.0;
                    int cnt = 0;
                    for (int yy = y0; yy < y1; ++yy) {
                        const size_t base = static_cast<size_t>(yy) * fw;
                        for (int xx = x0; xx < x1; ++xx) {
                            const size_t fi = base + static_cast<size_t>(xx);
                            if (frame.depthValid[fi]) {
                                acc += frame.depth[fi];
                                ++cnt;
                            }
                        }
                    }
                    const size_t idx = static_cast<size_t>(y) * w.w + x;
                    if (cnt > 0) {
                        tmp[idx] = clampf(static_cast<float>((acc / cnt - frame.depthMin) / span), 0.0f, 1.0f);
                        tmpValid[idx] = 1;
                    }
                }
            }
            // 3x3 有效邻域均值平滑（抑制深度传感器噪声，不跨无效区）
            for (int y = 0; y < w.h; ++y) {
                for (int x = 0; x < w.w; ++x) {
                    const size_t idx = static_cast<size_t>(y) * w.w + x;
                    if (!tmpValid[idx]) continue;
                    float acc = 0.0f;
                    int cnt = 0;
                    for (int dy = -1; dy <= 1; ++dy) {
                        const int yy = y + dy;
                        if (yy < 0 || yy >= w.h) continue;
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int xx = x + dx;
                            if (xx < 0 || xx >= w.w) continue;
                            const size_t j = static_cast<size_t>(yy) * w.w + xx;
                            if (tmpValid[j]) {
                                acc += tmp[j];
                                ++cnt;
                            }
                        }
                    }
                    w.d[idx] = acc / static_cast<float>(std::max(1, cnt));
                }
            }
        }
    }
    return w;
}

bool pointInPolygon(const std::vector<std::pair<float, float>>& poly, float x, float y) {
    bool inside = false;
    const size_t n = poly.size();
    if (n < 3) return false;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const float xi = poly[i].first, yi = poly[i].second;
        const float xj = poly[j].first, yj = poly[j].second;
        const bool intersect = ((yi > y) != (yj > y)) &&
                               (x < (xj - xi) * (y - yi) / (yj - yi + 1e-12f) + xi);
        if (intersect) inside = !inside;
    }
    return inside;
}

bool regionHit(const PromptRegion& r, float fx, float fy) {
    switch (r.kind) {
        case RegionKind::Rect: {
            const float x0 = std::min(r.x, r.x + r.w), x1 = std::max(r.x, r.x + r.w);
            const float y0 = std::min(r.y, r.y + r.h), y1 = std::max(r.y, r.y + r.h);
            return fx >= x0 && fx < x1 && fy >= y0 && fy < y1;
        }
        case RegionKind::Circle: {
            const float dx = fx - r.cx, dy = fy - r.cy;
            return dx * dx + dy * dy <= r.r * r.r;
        }
        case RegionKind::Lasso:
            return pointInPolygon(r.polygon, fx, fy);
        default:
            return false;
    }
}

/** 返回每个像素到最近 target==1 像素的近似倒角距离（target 处为 0）。 */
std::vector<float> chamferDistTo(const std::vector<uint8_t>& target, int w, int h) {
    const float INF = 1e9f;
    const size_t n = static_cast<size_t>(w) * h;
    std::vector<float> dist(n, INF);
    for (size_t i = 0; i < n; ++i)
        if (target[i]) dist[i] = 0.0f;
    const float kDiag = 1.41421356f;
    const auto relax = [&](size_t i, size_t j, float cost) {
        if (dist[j] + cost < dist[i]) dist[i] = dist[j] + cost;
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            if (dist[i] == 0.0f) continue;
            if (x > 0) relax(i, i - 1, 1.0f);
            if (y > 0) {
                relax(i, i - w, 1.0f);
                if (x > 0) relax(i, i - w - 1, kDiag);
                if (x + 1 < w) relax(i, i - w + 1, kDiag);
            }
        }
    }
    for (int y = h - 1; y >= 0; --y) {
        for (int x = w - 1; x >= 0; --x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            if (dist[i] == 0.0f) continue;
            if (x + 1 < w) relax(i, i + 1, 1.0f);
            if (y + 1 < h) {
                relax(i, i + w, 1.0f);
                if (x + 1 < w) relax(i, i + w + 1, kDiag);
                if (x > 0) relax(i, i + w - 1, kDiag);
            }
        }
    }
    return dist;
}

void stampDisc(std::vector<uint8_t>& mask, int w, int h, float cx, float cy, float radius) {
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - radius)));
    const int x1 = std::min(w - 1, static_cast<int>(std::ceil(cx + radius)));
    const int y0 = std::max(0, static_cast<int>(std::floor(cy - radius)));
    const int y1 = std::min(h - 1, static_cast<int>(std::ceil(cy + radius)));
    const float r2 = radius * radius;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f) - cx,
                        dy = (static_cast<float>(y) + 0.5f) - cy;
            if (dx * dx + dy * dy <= r2) mask[static_cast<size_t>(y) * w + x] = 1;
        }
    }
}

/** 点提示的种子：以点击像素颜色为参照，在圆盘内只保留近色像素（抗边缘/噪声污染）。 */
void stampPointSeed(const WorkImage& wi, std::vector<uint8_t>& mask, float wx, float wy, float radius) {
    const int w = wi.w, h = wi.h;
    const int cx = std::clamp(static_cast<int>(wx), 0, w - 1);
    const int cy = std::clamp(static_cast<int>(wy), 0, h - 1);
    const Lab ref = wi.lab(cy * w + cx);
    const int x0 = std::max(0, static_cast<int>(std::floor(wx - radius)));
    const int x1 = std::min(w - 1, static_cast<int>(std::ceil(wx + radius)));
    const int y0 = std::max(0, static_cast<int>(std::floor(wy - radius)));
    const int y1 = std::min(h - 1, static_cast<int>(std::ceil(wy + radius)));
    const float r2 = radius * radius;
    const float thr = 19.0f * 19.0f;
    bool any = false;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f) - wx,
                        dy = (static_cast<float>(y) + 0.5f) - wy;
            if (dx * dx + dy * dy > r2) continue;
            const size_t i = static_cast<size_t>(y) * w + x;
            if (labDist2(wi.lab(static_cast<int>(i)), ref) <= thr) {
                mask[i] = 1;
                any = true;
            }
        }
    }
    if (!any) mask[static_cast<size_t>(cy) * w + cx] = 1;
}

struct Comps {
    std::vector<int> id;      // -1 = 背景
    std::vector<int> size;
    std::vector<int> bx, by, bw, bh;
    std::vector<uint8_t> border;
    int count = 0;
};

Comps labelComponents(const std::vector<uint8_t>& mask, int w, int h, bool eight) {
    const size_t n = static_cast<size_t>(w) * h;
    Comps out;
    out.id.assign(n, -1);
    std::vector<int> stack;
    stack.reserve(1024);
    for (size_t start = 0; start < n; ++start) {
        if (!mask[start] || out.id[start] >= 0) continue;
        const int cid = out.count++;
        out.size.push_back(0);
        int minx = w, miny = h, maxx = -1, maxy = -1;
        uint8_t touches = 0;
        stack.clear();
        stack.push_back(static_cast<int>(start));
        out.id[start] = cid;
        while (!stack.empty()) {
            const int cur = stack.back();
            stack.pop_back();
            const int x = cur % w, y = cur / w;
            ++out.size[static_cast<size_t>(cid)];
            minx = std::min(minx, x);
            maxx = std::max(maxx, x);
            miny = std::min(miny, y);
            maxy = std::max(maxy, y);
            if (x == 0 || y == 0 || x == w - 1 || y == h - 1) touches = 1;
            for (int dy = -1; dy <= 1; ++dy) {
                const int yy = y + dy;
                if (yy < 0 || yy >= h) continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    if (!eight && dx != 0 && dy != 0) continue;
                    const int xx = x + dx;
                    if (xx < 0 || xx >= w) continue;
                    const size_t ni = static_cast<size_t>(yy) * w + xx;
                    if (mask[ni] && out.id[ni] < 0) {
                        out.id[ni] = cid;
                        stack.push_back(static_cast<int>(ni));
                    }
                }
            }
        }
        out.bx.push_back(minx);
        out.by.push_back(miny);
        out.bw.push_back(maxx - minx + 1);
        out.bh.push_back(maxy - miny + 1);
        out.border.push_back(touches);
    }
    return out;
}

/** 减枝叶最大值近似：迭代 (2r+1) 方形邻域膨胀（r=2 时 2 轮 3x3 即可）。 */
std::vector<uint8_t> dilate(const std::vector<uint8_t>& src, int w, int h, int radius) {
    std::vector<uint8_t> cur = src;
    for (int it = 0; it < radius; ++it) {
        std::vector<uint8_t> nxt = cur;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (!cur[static_cast<size_t>(y) * w + x]) continue;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int yy = y + dy;
                    if (yy < 0 || yy >= h) continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int xx = x + dx;
                        if (xx < 0 || xx >= w) continue;
                        nxt[static_cast<size_t>(yy) * w + xx] = 1;
                    }
                }
            }
        }
        cur.swap(nxt);
    }
    return cur;
}

// ---------------- 最大流（Dinic，int64 容量） ----------------
class MaxFlow {
public:
    struct Edge {
        int to;
        int next;
        long long cap;
    };
    explicit MaxFlow(int nodes, size_t reserveArcs) : m_head(static_cast<size_t>(nodes), -1) {
        m_edges.reserve(reserveArcs);
    }
    void addEdge(int u, int v, long long cap) {
        m_edges.push_back({v, m_head[static_cast<size_t>(u)], cap});
        m_head[static_cast<size_t>(u)] = static_cast<int>(m_edges.size()) - 1;
        m_edges.push_back({u, m_head[static_cast<size_t>(v)], 0});
        m_head[static_cast<size_t>(v)] = static_cast<int>(m_edges.size()) - 1;
    }
    void addUndirected(int u, int v, long long cap) {
        m_edges.push_back({v, m_head[static_cast<size_t>(u)], cap});
        m_head[static_cast<size_t>(u)] = static_cast<int>(m_edges.size()) - 1;
        m_edges.push_back({u, m_head[static_cast<size_t>(v)], cap});
        m_head[static_cast<size_t>(v)] = static_cast<int>(m_edges.size()) - 1;
    }
    long long maxflow(int s, int t) {
        const int n = static_cast<int>(m_head.size());
        m_level.assign(static_cast<size_t>(n), -1);
        m_cur.assign(static_cast<size_t>(n), -1);
        m_path.reserve(static_cast<size_t>(n));
        long long flow = 0;
        const long long INF = std::numeric_limits<long long>::max() / 4;
        while (bfs(s, t, n)) {
            m_cur = m_head;
            while (true) {
                const long long f = dfs(s, t, INF);
                if (f <= 0) break;
                flow += f;
            }
        }
        return flow;
    }
    /** 残量图中从 s 可达的节点（source 侧 = 前景）。 */
    std::vector<uint8_t> sourceSide(int s) const {
        const int n = static_cast<int>(m_head.size());
        std::vector<uint8_t> seen(static_cast<size_t>(n), 0);
        std::vector<int> q;
        q.reserve(static_cast<size_t>(n));
        q.push_back(s);
        seen[static_cast<size_t>(s)] = 1;
        for (size_t qi = 0; qi < q.size(); ++qi) {
            const int u = q[qi];
            for (int e = m_head[static_cast<size_t>(u)]; e >= 0; e = m_edges[static_cast<size_t>(e)].next) {
                const Edge& ed = m_edges[static_cast<size_t>(e)];
                if (ed.cap > 0 && !seen[static_cast<size_t>(ed.to)]) {
                    seen[static_cast<size_t>(ed.to)] = 1;
                    q.push_back(ed.to);
                }
            }
        }
        return seen;
    }

private:
    bool bfs(int s, int t, int n) {
        std::fill(m_level.begin(), m_level.end(), -1);
        std::vector<int> q;
        q.reserve(static_cast<size_t>(n));
        q.push_back(s);
        m_level[static_cast<size_t>(s)] = 0;
        for (size_t qi = 0; qi < q.size(); ++qi) {
            const int u = q[qi];
            for (int e = m_head[static_cast<size_t>(u)]; e >= 0; e = m_edges[static_cast<size_t>(e)].next) {
                const Edge& ed = m_edges[static_cast<size_t>(e)];
                if (ed.cap > 0 && m_level[static_cast<size_t>(ed.to)] < 0) {
                    m_level[static_cast<size_t>(ed.to)] = m_level[static_cast<size_t>(u)] + 1;
                    q.push_back(ed.to);
                }
            }
        }
        return m_level[static_cast<size_t>(t)] >= 0;
    }
    /** 沿 level 图找一条增广路（单路径返回）；显式栈实现，最大深度等于 level 层数，
        不受线程栈大小限制（审计 P2：原递归版在超长增广路上有栈溢出风险）。 */
    long long dfs(int s, int t, long long f) {
        m_path.clear();
        m_path.push_back({s, m_cur[static_cast<size_t>(s)], f});
        while (!m_path.empty()) {
            Frame& fr = m_path.back();
            if (fr.u == t) {
                const long long d = fr.f;
                for (size_t k = 1; k < m_path.size(); ++k) {
                    const int pe = m_path[k - 1].edge;
                    m_edges[static_cast<size_t>(pe)].cap -= d;
                    m_edges[static_cast<size_t>(pe ^ 1)].cap += d;
                }
                return d;
            }
            int e = fr.edge;
            while (e >= 0) {
                const Edge& ed = m_edges[static_cast<size_t>(e)];
                if (ed.cap > 0 &&
                    m_level[static_cast<size_t>(ed.to)] ==
                        m_level[static_cast<size_t>(fr.u)] + 1)
                    break;
                e = ed.next;
            }
            fr.edge = e;
            m_cur[static_cast<size_t>(fr.u)] = e;
            if (e < 0) {
                m_path.pop_back();
                if (!m_path.empty()) {
                    Frame& par = m_path.back();
                    if (par.edge >= 0) par.edge = m_edges[static_cast<size_t>(par.edge)].next;
                    m_cur[static_cast<size_t>(par.u)] = par.edge;
                }
                continue;
            }
            const int v = m_edges[static_cast<size_t>(e)].to;
            const long long nf = std::min(fr.f, m_edges[static_cast<size_t>(e)].cap);
            m_path.push_back({v, m_cur[static_cast<size_t>(v)], nf});
        }
        return 0;
    }

    struct Frame {
        int u;
        int edge;
        long long f;
    };
    std::vector<int> m_head;
    std::vector<Edge> m_edges;
    std::vector<int> m_level;
    std::vector<int> m_cur;
    std::vector<Frame> m_path;
};

// ---------------- 全分辨率引导滤波（灰度引导） ----------------
struct GuideIntegral {
    int w = 0, h = 0;
    std::vector<float> lum;      // 0..1
    std::vector<double> ii;      // (w+1)*(h+1)
    std::vector<double> ii2;

    void build(const ImageFrame& frame) {
        w = frame.width;
        h = frame.height;
        const size_t n = static_cast<size_t>(w) * h;
        lum.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const uint8_t* p = frame.rgb.data() + i * 3;
            lum[i] = (0.299f * static_cast<float>(p[0]) + 0.587f * static_cast<float>(p[1]) +
                      0.114f * static_cast<float>(p[2])) /
                     255.0f;
        }
        const size_t stride = static_cast<size_t>(w) + 1;
        ii.assign(stride * (static_cast<size_t>(h) + 1), 0.0);
        ii2.assign(stride * (static_cast<size_t>(h) + 1), 0.0);
        for (int y = 0; y < h; ++y) {
            double rs = 0.0, rs2 = 0.0;
            for (int x = 0; x < w; ++x) {
                const double v = lum[static_cast<size_t>(y) * w + x];
                rs += v;
                rs2 += v * v;
                ii[static_cast<size_t>(y + 1) * stride + static_cast<size_t>(x + 1)] =
                    ii[static_cast<size_t>(y) * stride + static_cast<size_t>(x + 1)] + rs;
                ii2[static_cast<size_t>(y + 1) * stride + static_cast<size_t>(x + 1)] =
                    ii2[static_cast<size_t>(y) * stride + static_cast<size_t>(x + 1)] + rs2;
            }
        }
    }
    inline double boxSum(const std::vector<double>& integral, int x0, int y0, int x1, int y1) const {
        const size_t stride = static_cast<size_t>(w) + 1;
        return integral[static_cast<size_t>(y1 + 1) * stride + static_cast<size_t>(x1 + 1)] -
               integral[static_cast<size_t>(y0) * stride + static_cast<size_t>(x1 + 1)] -
               integral[static_cast<size_t>(y1 + 1) * stride + static_cast<size_t>(x0)] +
               integral[static_cast<size_t>(y0) * stride + static_cast<size_t>(x0)];
    }
};

void guidedFilterMask(const GuideIntegral& gi, const std::vector<float>& p, int r, float eps,
                      std::vector<float>& q) {
    const int w = gi.w, h = gi.h;
    const size_t n = static_cast<size_t>(w) * h;
    const size_t stride = static_cast<size_t>(w) + 1;
    std::vector<double> ip(stride * (static_cast<size_t>(h) + 1), 0.0);
    std::vector<double> pp(stride * (static_cast<size_t>(h) + 1), 0.0);
    for (int y = 0; y < h; ++y) {
        double rs = 0.0, rs2 = 0.0;
        for (int x = 0; x < w; ++x) {
            const double l = gi.lum[static_cast<size_t>(y) * w + x];
            const double pv = p[static_cast<size_t>(y) * w + x];
            rs += l * pv;
            rs2 += pv;
            ip[static_cast<size_t>(y + 1) * stride + static_cast<size_t>(x + 1)] =
                ip[static_cast<size_t>(y) * stride + static_cast<size_t>(x + 1)] + rs;
            pp[static_cast<size_t>(y + 1) * stride + static_cast<size_t>(x + 1)] =
                pp[static_cast<size_t>(y) * stride + static_cast<size_t>(x + 1)] + rs2;
        }
    }
    std::vector<float> a(n, 0.0f), b(n, 0.0f);
    for (int y = 0; y < h; ++y) {
        const int y0 = std::max(0, y - r), y1 = std::min(h - 1, y + r);
        for (int x = 0; x < w; ++x) {
            const int x0 = std::max(0, x - r), x1 = std::min(w - 1, x + r);
            const double cnt = static_cast<double>(x1 - x0 + 1) * static_cast<double>(y1 - y0 + 1);
            const double meanI = gi.boxSum(gi.ii, x0, y0, x1, y1) / cnt;
            const double meanI2 = gi.boxSum(gi.ii2, x0, y0, x1, y1) / cnt;
            const double meanP = gi.boxSum(pp, x0, y0, x1, y1) / cnt;
            const double meanIP = gi.boxSum(ip, x0, y0, x1, y1) / cnt;
            const double varI = meanI2 - meanI * meanI;
            const double covIP = meanIP - meanI * meanP;
            const double av = covIP / (varI + eps);
            const double bv = meanP - av * meanI;
            a[static_cast<size_t>(y) * w + x] = static_cast<float>(av);
            b[static_cast<size_t>(y) * w + x] = static_cast<float>(bv);
        }
    }
    // 对 a/b 做窗口均值
    std::vector<double> ia(stride * (static_cast<size_t>(h) + 1), 0.0);
    std::vector<double> ib(stride * (static_cast<size_t>(h) + 1), 0.0);
    for (int y = 0; y < h; ++y) {
        double rsA = 0.0, rsB = 0.0;
        for (int x = 0; x < w; ++x) {
            rsA += a[static_cast<size_t>(y) * w + x];
            rsB += b[static_cast<size_t>(y) * w + x];
            ia[static_cast<size_t>(y + 1) * stride + static_cast<size_t>(x + 1)] =
                ia[static_cast<size_t>(y) * stride + static_cast<size_t>(x + 1)] + rsA;
            ib[static_cast<size_t>(y + 1) * stride + static_cast<size_t>(x + 1)] =
                ib[static_cast<size_t>(y) * stride + static_cast<size_t>(x + 1)] + rsB;
        }
    }
    q.assign(n, 0.0f);
    for (int y = 0; y < h; ++y) {
        const int y0 = std::max(0, y - r), y1 = std::min(h - 1, y + r);
        for (int x = 0; x < w; ++x) {
            const int x0 = std::max(0, x - r), x1 = std::min(w - 1, x + r);
            const double cnt = static_cast<double>(x1 - x0 + 1) * static_cast<double>(y1 - y0 + 1);
            const double meanA = [&]() {
                const size_t s = static_cast<size_t>(w) + 1;
                return (ia[static_cast<size_t>(y1 + 1) * s + static_cast<size_t>(x1 + 1)] -
                        ia[static_cast<size_t>(y0) * s + static_cast<size_t>(x1 + 1)] -
                        ia[static_cast<size_t>(y1 + 1) * s + static_cast<size_t>(x0)] +
                        ia[static_cast<size_t>(y0) * s + static_cast<size_t>(x0)]) / cnt;
            }();
            const double meanB = [&]() {
                const size_t s = static_cast<size_t>(w) + 1;
                return (ib[static_cast<size_t>(y1 + 1) * s + static_cast<size_t>(x1 + 1)] -
                        ib[static_cast<size_t>(y0) * s + static_cast<size_t>(x1 + 1)] -
                        ib[static_cast<size_t>(y1 + 1) * s + static_cast<size_t>(x0)] +
                        ib[static_cast<size_t>(y0) * s + static_cast<size_t>(x0)]) / cnt;
            }();
            q[static_cast<size_t>(y) * w + x] =
                static_cast<float>(meanA * gi.lum[static_cast<size_t>(y) * w + x] + meanB);
        }
    }
}

std::vector<float> upsampleBilinear(const std::vector<float>& src, int sw, int sh, int dw, int dh) {
    std::vector<float> dst(static_cast<size_t>(dw) * dh, 0.0f);
    const double rx = static_cast<double>(sw) / dw;
    const double ry = static_cast<double>(sh) / dh;
    for (int y = 0; y < dh; ++y) {
        double fy = (y + 0.5) * ry - 0.5;
        fy = clampd(fy, 0.0, sh - 1.0);
        const int y0 = static_cast<int>(std::floor(fy));
        const int y1 = std::min(sh - 1, y0 + 1);
        const float ty = static_cast<float>(fy - y0);
        for (int x = 0; x < dw; ++x) {
            double fx = (x + 0.5) * rx - 0.5;
            fx = clampd(fx, 0.0, sw - 1.0);
            const int x0 = static_cast<int>(std::floor(fx));
            const int x1 = std::min(sw - 1, x0 + 1);
            const float tx = static_cast<float>(fx - x0);
            const float v00 = src[static_cast<size_t>(y0) * sw + x0];
            const float v10 = src[static_cast<size_t>(y0) * sw + x1];
            const float v01 = src[static_cast<size_t>(y1) * sw + x0];
            const float v11 = src[static_cast<size_t>(y1) * sw + x1];
            const float top = v00 + (v10 - v00) * tx;
            const float bot = v01 + (v11 - v01) * tx;
            dst[static_cast<size_t>(y) * dw + x] = top + (bot - top) * ty;
        }
    }
    return dst;
}

/** 全分辨率细化：双线性上采样 → 引导滤波 → 阈值 → 取与粗掩膜重叠的连通域。 */
std::vector<uint8_t> refineToFull(const std::vector<uint8_t>& workMask, int ww, int wh,
                                  const ImageFrame& frame, const GuideIntegral& gi, bool refine) {
    const int fw = frame.width, fh = frame.height;
    const size_t fn = static_cast<size_t>(fw) * fh;
    std::vector<float> src(static_cast<size_t>(ww) * wh, 0.0f);
    for (int i = 0; i < ww * wh; ++i) src[static_cast<size_t>(i)] = workMask[static_cast<size_t>(i)] ? 1.0f : 0.0f;

    // 最近邻上采样（作为兜底与重叠判据）
    std::vector<uint8_t> nn(fn, 0);
    const double rx = static_cast<double>(ww) / fw, ry = static_cast<double>(wh) / fh;
    size_t nnArea = 0;
    for (int y = 0; y < fh; ++y) {
        const int sy = std::min(wh - 1, static_cast<int>((y + 0.5) * ry));
        for (int x = 0; x < fw; ++x) {
            const int sx = std::min(ww - 1, static_cast<int>((x + 0.5) * rx));
            if (workMask[static_cast<size_t>(sy) * ww + sx]) {
                nn[static_cast<size_t>(y) * fw + x] = 1;
                ++nnArea;
            }
        }
    }
    if (!refine || nnArea == 0) return nn;

    std::vector<float> up = upsampleBilinear(src, ww, wh, fw, fh);
    const int r = std::clamp(static_cast<int>(std::lround(std::max(fw, fh) / 160.0)), 3, 8);
    std::vector<float> q;
    guidedFilterMask(gi, up, r, 0.0025f, q);
    std::vector<uint8_t> hard(fn, 0);
    size_t area = 0;
    for (size_t i = 0; i < fn; ++i) {
        if (q[i] >= 0.5f) {
            hard[i] = 1;
            ++area;
        }
    }
    if (area == 0 || area * 4 < nnArea) return nn;
    // 仅保留与粗掩膜重叠的连通域，去掉滤波散斑
    const Comps comps = labelComponents(hard, fw, fh, true);
    std::vector<uint8_t> keep(static_cast<size_t>(comps.count), 0);
    for (size_t i = 0; i < fn; ++i) {
        if (hard[i] && nn[i]) keep[static_cast<size_t>(comps.id[i])] = 1;
    }
    std::vector<uint8_t> out(fn, 0);
    size_t kept = 0;
    for (size_t i = 0; i < fn; ++i) {
        if (hard[i] && keep[static_cast<size_t>(comps.id[i])]) {
            out[i] = 1;
            ++kept;
        }
    }
    if (kept * 4 < nnArea) return nn;
    return out;
}

// ---------------- 传统方法辅助：梯度 / 分水岭 / 区域生长 ----------------

std::vector<uint8_t> erodeMask(const std::vector<uint8_t>& mask, int w, int h, int r) {
    if (r <= 0) return mask;
    const size_t N = static_cast<size_t>(w) * h;
    std::vector<uint8_t> inv(N, 0);
    for (size_t i = 0; i < N; ++i) inv[i] = mask[i] ? 0 : 1;
    const std::vector<uint8_t> d = dilate(inv, w, h, r);
    std::vector<uint8_t> out(N, 0);
    for (size_t i = 0; i < N; ++i) out[i] = d[i] ? 0 : 1;
    return out;
}

/** 梯度幅值图（Lab 颜色距离 + 深度跳变），按 95 分位归一化。边界越强值越大。 */
std::vector<float> computeGradientMap(const WorkImage& wi, bool usedDepth, double wd) {
    const int w = wi.w, h = wi.h;
    const size_t N = static_cast<size_t>(w) * h;
    std::vector<float> g(N, 0.0f);
    const auto addPair = [&](size_t i, size_t j) {
        const double dc = std::sqrt(static_cast<double>(labDist2(wi.lab(static_cast<int>(i)),
                                                                  wi.lab(static_cast<int>(j))))) / 100.0;
        double val = dc;
        if (usedDepth && wi.d[i] >= 0.0f && wi.d[j] >= 0.0f) {
            const double dd = std::fabs(static_cast<double>(wi.d[i] - wi.d[j]));
            val = std::sqrt(dc * dc + wd * 6.0 * dd * dd);
        }
        if (val > g[i]) g[i] = static_cast<float>(val);
        if (val > g[j]) g[j] = static_cast<float>(val);
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            if (x + 1 < w) addPair(i, i + 1);
            if (y + 1 < h) addPair(i, i + w);
        }
    }
    std::vector<float> tmp = g;
    const size_t k = std::min(tmp.size() - 1,
                              static_cast<size_t>(static_cast<double>(tmp.size()) * 0.95));
    if (k > 0) {
        std::nth_element(tmp.begin(), tmp.begin() + static_cast<long long>(k), tmp.end());
        const float ref = std::max(tmp[k], 0.04f);
        for (float& v : g) v = std::clamp(v / ref, 0.0f, 1.5f);
    }
    return g;
}

/** Meyer 标记控制分水岭：按梯度值由低到高淹没，未标记像素被先到达的标记占据。 */
void watershedFlood(const std::vector<float>& g, std::vector<int>& labels, int w, int h) {
    struct Item {
        float cost;
        int idx;
    };
    struct Cmp {
        bool operator()(const Item& a, const Item& b) const { return a.cost > b.cost; }
    };
    std::priority_queue<Item, std::vector<Item>, Cmp> pq;
    const size_t N = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < N; ++i)
        if (labels[i] != 0) pq.push({0.0f, static_cast<int>(i)});
    const int dx4[4] = {1, -1, 0, 0};
    const int dy4[4] = {0, 0, 1, -1};
    while (!pq.empty()) {
        const Item it = pq.top();
        pq.pop();
        const int i = it.idx;
        const int lbl = labels[static_cast<size_t>(i)];
        if (lbl == 0) continue;
        const int x = i % w, y = i / w;
        for (int k = 0; k < 4; ++k) {
            const int nx = x + dx4[k], ny = y + dy4[k];
            if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
            const size_t j = static_cast<size_t>(ny) * w + nx;
            if (labels[j] != 0) continue;
            labels[j] = lbl;
            pq.push({std::max(it.cost, g[j]), static_cast<int>(j)});
        }
    }
}

/** 逐像素前景/背景对数似然比（Lab 颜色直方图 + 深度直方图）。 */
std::vector<float> likelihoodScore(const WorkImage& wi, const Hist& fg, const Hist& bg,
                                   bool usedDepth, double wd) {
    const size_t N = static_cast<size_t>(wi.w) * wi.h;
    std::vector<float> score(N, 0.0f);
    for (size_t i = 0; i < N; ++i) {
        const Lab c = wi.lab(static_cast<int>(i));
        const size_t cb = static_cast<size_t>(colorBin(c));
        double s = std::log(static_cast<double>(fg.pc[cb])) - std::log(static_cast<double>(bg.pc[cb]));
        if (usedDepth && wi.d[i] >= 0.0f) {
            const size_t db = static_cast<size_t>(depthBin(wi.d[i]));
            s += wd * (std::log(static_cast<double>(fg.pd[db])) - std::log(static_cast<double>(bg.pd[db])));
        }
        score[i] = static_cast<float>(s);
    }
    return score;
}

/** 区域生长主算法：从前景种子出发，按“似然比 + 种子颜色邻近奖励”最优优先扩张，遇背景种子/区域外停止。 */
std::vector<uint8_t> regionGrowMain(const WorkImage& wi, const std::vector<uint8_t>& seedFg,
                                    const std::vector<uint8_t>& block, const std::vector<float>& score) {
    const int w = wi.w, h = wi.h;
    const size_t N = static_cast<size_t>(w) * h;
    double sL = 0.0, sA = 0.0, sB = 0.0;
    int sn = 0;
    for (size_t i = 0; i < N; ++i) {
        if (!seedFg[i]) continue;
        const Lab c = wi.lab(static_cast<int>(i));
        sL += c.L;
        sA += c.a;
        sB += c.b;
        ++sn;
    }
    const Lab mean{static_cast<float>(sL / std::max(1, sn)), static_cast<float>(sA / std::max(1, sn)),
                   static_cast<float>(sB / std::max(1, sn))};
    const auto adjusted = [&](size_t i) {
        const float d2 = labDist2(wi.lab(static_cast<int>(i)), mean);
        return score[i] + 2.2f * std::exp(-d2 / (2.0f * 22.0f * 22.0f));
    };
    struct Item {
        float s;
        int idx;
    };
    struct Cmp {
        bool operator()(const Item& a, const Item& b) const { return a.s < b.s; }
    };
    std::priority_queue<Item, std::vector<Item>, Cmp> pq;
    std::vector<uint8_t> out(N, 0), seen(N, 0);
    for (size_t i = 0; i < N; ++i) {
        if (seedFg[i] && !block[i]) {
            out[i] = 1;
            seen[i] = 1;
            pq.push({adjusted(i), static_cast<int>(i)});
        }
    }
    const int dx4[4] = {1, -1, 0, 0};
    const int dy4[4] = {0, 0, 1, -1};
    while (!pq.empty()) {
        const Item it = pq.top();
        pq.pop();
        const int x = it.idx % w, y = it.idx / w;
        for (int k = 0; k < 4; ++k) {
            const int nx = x + dx4[k], ny = y + dy4[k];
            if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
            const size_t j = static_cast<size_t>(ny) * w + nx;
            if (seen[j] || block[j]) continue;
            const float s = adjusted(j);
            if (s < 0.0f) continue;
            seen[j] = 1;
            out[j] = 1;
            pq.push({s, static_cast<int>(j)});
        }
    }
    return out;
}

/** 带内区域生长精修：以粗掩膜内缩核心为种子，在膨胀/内缩之间的边界带内按似然比 > 0 重新生长。 */
std::vector<uint8_t> regionGrowRefine(const std::vector<uint8_t>& mask, const WorkImage& wi,
                                      const Hist& fg, const Hist& bg, bool usedDepth, double wd) {
    const int w = wi.w, h = wi.h;
    const size_t N = static_cast<size_t>(w) * h;
    const std::vector<float> score = likelihoodScore(wi, fg, bg, usedDepth, wd);
    std::vector<uint8_t> core = erodeMask(mask, w, h, 2);
    size_t cc = 0;
    for (size_t i = 0; i < N; ++i)
        if (core[i]) ++cc;
    if (cc == 0) core = erodeMask(mask, w, h, 1);
    cc = 0;
    for (size_t i = 0; i < N; ++i)
        if (core[i]) ++cc;
    if (cc == 0) return mask;   // 太薄，无法精修
    const std::vector<uint8_t> dil = dilate(mask, w, h, 2);
    std::vector<uint8_t> out = core;
    std::vector<uint8_t> seen = core;
    struct Item {
        float s;
        int idx;
    };
    struct Cmp {
        bool operator()(const Item& a, const Item& b) const { return a.s < b.s; }
    };
    std::priority_queue<Item, std::vector<Item>, Cmp> pq;
    const int dx4[4] = {1, -1, 0, 0};
    const int dy4[4] = {0, 0, 1, -1};
    for (size_t i = 0; i < N; ++i) {
        if (!core[i]) continue;
        const int x = static_cast<int>(i % w), y = static_cast<int>(i / w);
        for (int k = 0; k < 4; ++k) {
            const int nx = x + dx4[k], ny = y + dy4[k];
            if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
            const size_t j = static_cast<size_t>(ny) * w + nx;
            if (seen[j] || !dil[j]) continue;
            if (score[j] > 0.0f) pq.push({score[j], static_cast<int>(j)});
        }
    }
    while (!pq.empty()) {
        const Item it = pq.top();
        pq.pop();
        const int i = it.idx;
        if (seen[static_cast<size_t>(i)]) continue;
        seen[static_cast<size_t>(i)] = 1;
        out[static_cast<size_t>(i)] = 1;
        const int x = i % w, y = i / w;
        for (int k = 0; k < 4; ++k) {
            const int nx = x + dx4[k], ny = y + dy4[k];
            if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
            const size_t j = static_cast<size_t>(ny) * w + nx;
            if (seen[j] || !dil[j]) continue;
            if (score[j] > 0.0f) pq.push({score[j], static_cast<int>(j)});
        }
    }
    return out;
}

/** 分水岭修边：由概率图（或粗掩膜腐蚀/膨胀）生成前景/背景标记，在梯度图上重划边界。 */
std::vector<uint8_t> watershedRefineMask(const std::vector<uint8_t>& mask, const std::vector<float>* prob,
                                         const std::vector<float>& g, int w, int h) {
    const size_t N = static_cast<size_t>(w) * h;
    std::vector<int> labels(N, 0);
    bool usedProb = false;
    if (prob && prob->size() == N) {
        int fc = 0, bc = 0;
        for (size_t i = 0; i < N; ++i) {
            if ((*prob)[i] >= 0.85f) {
                labels[i] = 1;
                ++fc;
            } else if ((*prob)[i] <= 0.15f) {
                labels[i] = 2;
                ++bc;
            }
        }
        if (fc >= 4 && bc >= 4) usedProb = true;
        else labels.assign(N, 0);
    }
    if (!usedProb) {
        std::vector<uint8_t> core = erodeMask(mask, w, h, 2);
        size_t cc = 0;
        for (size_t i = 0; i < N; ++i)
            if (core[i]) ++cc;
        if (cc == 0) core = erodeMask(mask, w, h, 1);
        const std::vector<uint8_t> dil = dilate(mask, w, h, 2);
        int fc = 0, bc = 0;
        for (size_t i = 0; i < N; ++i) {
            if (core[i]) {
                labels[i] = 1;
                ++fc;
            } else if (!dil[i]) {
                labels[i] = 2;
                ++bc;
            }
        }
        if (fc == 0) {
            for (size_t i = 0; i < N; ++i)
                if (mask[i]) {
                    labels[i] = 1;
                    ++fc;
                }
        }
        if (bc == 0) {
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    if (x == 0 || y == 0 || x == w - 1 || y == h - 1) {
                        const size_t i = static_cast<size_t>(y) * w + x;
                        if (labels[i] == 0) {
                            labels[i] = 2;
                            ++bc;
                        }
                    }
        }
        if (fc == 0 || bc == 0) return mask;
    }
    watershedFlood(g, labels, w, h);
    std::vector<uint8_t> out(N, 0);
    for (size_t i = 0; i < N; ++i) out[i] = labels[i] == 1 ? 1 : 0;
    return out;
}


}  // namespace

// ---------------- 公有接口 ----------------

std::string PromptRegion::kindText() const {
    switch (kind) {
        case RegionKind::Rect: return "矩形";
        case RegionKind::Circle: return "圆形";
        case RegionKind::Lasso: return "套索";
        default: return "无";
    }
}

bool PromptRegion::valid() const {
    switch (kind) {
        case RegionKind::Rect:
            return std::fabs(w) >= 1.0f && std::fabs(h) >= 1.0f;
        case RegionKind::Circle:
            return r >= 1.0f && std::isfinite(cx) && std::isfinite(cy);
        case RegionKind::Lasso: {
            if (polygon.size() < 3) return false;
            double area = 0.0;
            for (size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
                area += static_cast<double>(polygon[j].first) * polygon[i].second -
                        static_cast<double>(polygon[i].first) * polygon[j].second;
            }
            return std::fabs(area) * 0.5 >= 1.0;
        }
        default:
            return false;
    }
}

int PromptSet::positiveCount() const {
    int n = 0;
    for (const auto& p : points)
        if (p.positive) ++n;
    return n;
}
int PromptSet::negativeCount() const {
    int n = 0;
    for (const auto& p : points)
        if (!p.positive) ++n;
    return n;
}

void instanceColor(int label, uint8_t rgb[3]) {
    // 12 色定性调色板（深底/叠加层均保持可分辨；与 UI/导出共用）
    static const uint8_t kPalette[12][3] = {
        {0, 120, 215},    // 1 主目标：accent 蓝
        {229, 168, 59},   // 2 琥珀
        {76, 175, 109},   // 3 绿
        {229, 96, 79},    // 4 红
        {155, 107, 214},  // 5 紫
        {53, 178, 196},   // 6 青
        {240, 138, 60},   // 7 橙
        {214, 93, 170},   // 8 品红
        {156, 204, 74},   // 9 黄绿
        {127, 152, 194},  // 10 钢蓝
        {201, 168, 120},  // 11 卡其
        {110, 200, 160},  // 12 薄荷
    };
    const int idx = ((std::max(1, label) - 1) % 12 + 12) % 12;
    rgb[0] = kPalette[idx][0];
    rgb[1] = kPalette[idx][1];
    rgb[2] = kPalette[idx][2];
}

const SegInstance* SegResult::primary() const {
    for (const auto& in : instances)
        if (in.primary) return &in;
    return nullptr;
}

const SegInstance* SegResult::find(int label) const {
    for (const auto& in : instances)
        if (in.label == label) return &in;
    return nullptr;
}

std::vector<uint8_t> SegResult::maskOf(int label) const {
    std::vector<uint8_t> out(labelMap.size(), 0);
    if (label <= 0) return out;
    for (size_t i = 0; i < labelMap.size(); ++i)
        if (labelMap[i] == label) out[i] = 255;
    return out;
}

std::vector<uint8_t> SegResult::primaryMask() const {
    return maskOf(1);
}

std::string mainModelId(SegMainModel m) {
    switch (m) {
        case SegMainModel::PromptUnet: return "prompt_unet";
        case SegMainModel::PromptAspp: return "prompt_aspp";
        case SegMainModel::SaliencyNet: return "saliency_net";
        case SegMainModel::ClassicGraphCut: return "classic_graphcut";
        case SegMainModel::ClassicRegionGrow: return "classic_regiongrow";
        case SegMainModel::ClassicWatershed: return "classic_watershed";
        case SegMainModel::SlimSam: return "slimsam";
        case SegMainModel::MobileSam: return "mobilesam";
        case SegMainModel::Sam2Tiny: return "sam2_tiny";
        case SegMainModel::DinoV3Proto: return "dinov3_proto";
        case SegMainModel::PicoSam3: return "picosam3";
    }
    return "classic_graphcut";
}

std::string mainModelName(SegMainModel m) {
    switch (m) {
        case SegMainModel::PromptUnet: return "PromptUNet";
        case SegMainModel::PromptAspp: return "PromptASPP";
        case SegMainModel::SaliencyNet: return "SaliencyNet";
        case SegMainModel::ClassicGraphCut: return "图割 GraphCut";
        case SegMainModel::ClassicRegionGrow: return "区域生长 RegionGrow";
        case SegMainModel::ClassicWatershed: return "分水岭 Watershed";
        case SegMainModel::SlimSam: return "SlimSAM";
        case SegMainModel::MobileSam: return "MobileSAM";
        case SegMainModel::Sam2Tiny: return "SAM 2.1 Tiny";
        case SegMainModel::DinoV3Proto: return "DINOv3-Proto";
        case SegMainModel::PicoSam3: return "PicoSAM3";
    }
    return "图割 GraphCut";
}

std::string assistId(SegAssist a) {
    switch (a) {
        case SegAssist::None: return "none";
        case SegAssist::GuidedFilter: return "guided";
        case SegAssist::RegionGrow: return "regiongrow";
        case SegAssist::Watershed: return "watershed";
        case SegAssist::GraphCut: return "graphcut";
        case SegAssist::DeepRefine: return "deeprefine";
    }
    return "guided";
}

std::string assistName(SegAssist a) {
    switch (a) {
        case SegAssist::None: return "无";
        case SegAssist::GuidedFilter: return "引导滤波细化";
        case SegAssist::RegionGrow: return "区域生长精修";
        case SegAssist::Watershed: return "分水岭修边";
        case SegAssist::GraphCut: return "图割融合";
        case SegAssist::DeepRefine: return "DeepRefine 边界细化";
    }
    return "引导滤波细化";
}

SegResult segmentImage(const ImageFrame& frame, const PromptSet& prompts, const SegOptions& options,
                       const SegDlProvider* dl) {
    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();

    SegResult res;
    res.width = frame.width;
    res.height = frame.height;
    res.sourceKind = frame.kindText();
    res.prompts = prompts;
    res.findSimilar = options.findSimilar;

    const auto failWith = [&](const std::string& msg) {
        res.ok = false;
        res.error = msg;
        res.elapsedMs = static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count());
        return res;
    };
    if (!frame.valid()) return failWith("未载入图像或图像数据不完整");

    SegOptions opt = options;
    opt.similarityThreshold = clampd(opt.similarityThreshold, 0.3, 0.99);
    opt.depthWeight = clampd(opt.depthWeight, 0.0, 1.0);
    opt.minAreaRatio = clampd(opt.minAreaRatio, 0.01, 1.0);
    opt.maxAreaRatio = clampd(opt.maxAreaRatio, 1.0, 50.0);
    opt.edgeSensitivity = clampd(opt.edgeSensitivity, 0.0, 1.0);
    opt.maxInstances = std::clamp(opt.maxInstances, 1, 32);
    opt.maxWorkingDim = std::clamp(opt.maxWorkingDim, 128, 1024);
    opt.iterations = std::clamp(opt.iterations, 1, 3);
    if (static_cast<int>(opt.model) < 0 ||
        static_cast<int>(opt.model) > static_cast<int>(SegMainModel::PicoSam3))
        opt.model = SegMainModel::ClassicGraphCut;
    if (static_cast<int>(opt.assist) < 0 || static_cast<int>(opt.assist) > 5)
        opt.assist = SegAssist::GuidedFilter;
    res.options = opt;

    const bool dlMain = isDlModel(opt.model);
    const bool saliency = opt.model == SegMainModel::SaliencyNet;
    const bool autoMode = saliency && prompts.empty();
    res.autoSegmented = autoMode;
    res.engine = (dlMain ? "dl:" : "classic:") + mainModelId(opt.model);
    res.assist = assistId(opt.assist);
    res.findSimilar = opt.findSimilar;

    if (prompts.empty() && !saliency)
        return failWith("尚无提示：请先点击目标或绘制矩形/圆形/套索区域");
    const bool hasRegion = prompts.region.kind != RegionKind::None;
    if (hasRegion && !prompts.region.valid())
        return failWith("提示区域无效（矩形/圆尺寸过小，或套索少于 3 个顶点）");

    if (dlMain) {
        std::string why;
        if (!dl)
            return failWith("深度学习模型不可用：未配置推理运行时（请切换传统算法或检查 ONNX Runtime）");
        if (!dl->available(mainModelId(opt.model), &why))
            return failWith("深度学习模型不可用：" + (why.empty() ? mainModelId(opt.model) : why));
    }

    const int fw = frame.width, fh = frame.height;
    const double wdOpt = opt.depthWeight;
    WorkImage wi = buildWorkImage(frame, opt.maxWorkingDim, wdOpt);
    const int w = wi.w, h = wi.h;
    const size_t N = static_cast<size_t>(w) * h;
    const bool usedDepth = wi.hasDepth && wdOpt > 0.01;
    const double wd = usedDepth ? wdOpt : 0.0;
    res.usedDepth = usedDepth;

    // ---- 区域栅格化 ----
    std::vector<uint8_t> roi(N, 0);
    size_t roiCount = 0;
    if (hasRegion) {
        for (int y = 0; y < h; ++y) {
            const float fy = static_cast<float>((y + 0.5) / wi.ay);
            for (int x = 0; x < w; ++x) {
                const float fx = static_cast<float>((x + 0.5) / wi.ax);
                if (regionHit(prompts.region, fx, fy)) {
                    roi[static_cast<size_t>(y) * w + x] = 1;
                    ++roiCount;
                }
            }
        }
        if (roiCount == 0) return failWith("提示区域未覆盖图像内任何像素");
    }

    // ---- 提示点栅格化 ----
    const float rPos = clampf(static_cast<float>(std::min(w, h)) * 0.010f, 2.0f, 8.0f);
    std::vector<uint8_t> pickMask(N, 0), seedFg(N, 0), seedBg(N, 0), hardBg(N, 0), negUser(N, 0);
    std::vector<uint8_t> histBgMask(N, 0);
    size_t posCount = 0, negCount = 0;
    for (const auto& pt : prompts.points) {
        const float wx = static_cast<float>(pt.x * wi.ax);
        const float wy = static_cast<float>(pt.y * wi.ay);
        if (wx < 0.0f || wy < 0.0f || wx >= static_cast<float>(w) || wy >= static_cast<float>(h)) continue;
        if (pt.positive) {
            ++posCount;
            stampPointSeed(wi, seedFg, wx, wy, rPos);
            stampDisc(pickMask, w, h, wx, wy, rPos + 0.5f);
        } else {
            ++negCount;
            stampPointSeed(wi, seedBg, wx, wy, rPos);
            stampDisc(negUser, w, h, wx, wy, rPos * 1.8f + 1.0f);
        }
    }
    for (size_t i = 0; i < N; ++i)
        if (seedBg[i]) histBgMask[i] = 1;

    if (hasRegion) {
        for (size_t i = 0; i < N; ++i) hardBg[i] = roi[i] ? 0 : 1;
        const std::vector<float> outDist = chamferDistTo(roi, w, h);
        float band = clampf(static_cast<float>(std::min(w, h)) * 0.03f, 2.0f, 6.0f);
        size_t bgBand = 0;
        for (size_t i = 0; i < N; ++i) {
            if (!roi[i] && outDist[i] <= band) {
                seedBg[i] = 1;
                histBgMask[i] = 1;
                ++bgBand;
            }
        }
        if (bgBand < 16) {
            band *= 2.4f;
            for (size_t i = 0; i < N; ++i) {
                if (!roi[i] && outDist[i] <= band) {
                    seedBg[i] = 1;
                    histBgMask[i] = 1;
                }
            }
        }
        if (posCount == 0) {
            // 无前景点：用区域外背景模型挑出区域内“最不像背景”的像素作为前景种子
            Hist bgTmp;
            for (size_t i = 0; i < N; ++i)
                if (histBgMask[i] && !seedFg[i]) bgTmp.add(wi.lab(static_cast<int>(i)), wi.d[i]);
            if (bgTmp.cn <= 0.0) {
                for (size_t i = 0; i < N; ++i)
                    if (hardBg[i]) bgTmp.add(wi.lab(static_cast<int>(i)), wi.d[i]);
            }
            bgTmp.finalize();
            std::vector<std::pair<float, int>> anom;
            anom.reserve(roiCount);
            for (size_t i = 0; i < N; ++i) {
                if (!roi[i] || seedBg[i]) continue;
                const Lab c = wi.lab(static_cast<int>(i));
                float score = -std::log(bgTmp.pc[static_cast<size_t>(colorBin(c))]);
                if (usedDepth && wi.d[i] >= 0.0f)
                    score -= static_cast<float>(wd) * std::log(bgTmp.pd[static_cast<size_t>(depthBin(wi.d[i]))]);
                anom.emplace_back(score, static_cast<int>(i));
            }
            const size_t want = std::clamp<size_t>(
                static_cast<size_t>(static_cast<double>(roiCount) * 0.25),
                                                   std::min<size_t>(roiCount, 8), 6000);
            if (anom.size() > want) {
                std::nth_element(anom.begin(), anom.begin() + static_cast<long long>(want), anom.end(),
                                 [](const auto& a, const auto& b) { return a.first > b.first; });
                anom.resize(want);
            }
            for (const auto& pr : anom) seedFg[static_cast<size_t>(pr.second)] = 1;
        }
    } else {
        if (posCount == 0 && !saliency) return failWith("至少需要一个前景提示：点击目标（或使用矩形/圆形/套索）");
        if (posCount > 0) {
            // 仅点提示：先用点击局部颜色建临时前景模型，再挑全图中“最不像前景”的像素作背景采样
            Hist fgTmp;
            for (size_t i = 0; i < N; ++i)
                if (seedFg[i]) fgTmp.add(wi.lab(static_cast<int>(i)), wi.d[i]);
            fgTmp.finalize();
            if (fgTmp.cn <= 0.0) return failWith("前景提示无效");
            std::vector<std::pair<float, int>> ranked;
            ranked.reserve(N);
            for (size_t i = 0; i < N; ++i) {
                if (seedFg[i] || seedBg[i]) continue;
                const Lab c = wi.lab(static_cast<int>(i));
                float score = fgTmp.pc[static_cast<size_t>(colorBin(c))];
                if (usedDepth && wi.d[i] >= 0.0f)
                    score += static_cast<float>(wd) * fgTmp.pd[static_cast<size_t>(depthBin(wi.d[i]))];
                ranked.emplace_back(score, static_cast<int>(i));
            }
            if (!ranked.empty()) {
                const size_t want = std::clamp<size_t>(ranked.size() * 3 / 5, 1, ranked.size());
                std::nth_element(ranked.begin(), ranked.begin() + static_cast<long long>(want - 1),
                                 ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
                const float thr = ranked[want - 1].first;
                for (const auto& pr : ranked)
                    if (pr.first <= thr * 1.0001f + 1e-12f) histBgMask[static_cast<size_t>(pr.second)] = 1;
            }
            // 硬约束背景种子只放图像边界带（2px）与负点，避免把稀疏颜色箱误判的像素钉死为背景
            const int bw = 2;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    if (x >= bw && x < w - bw && y >= bw && y < h - bw) continue;
                    const size_t i = static_cast<size_t>(y) * w + x;
                    if (!seedFg[i]) {
                        seedBg[i] = 1;
                        histBgMask[i] = 1;
                    }
                }
            }
        }
    }

    // 负点/背景优先
    for (size_t i = 0; i < N; ++i) {
        if (seedBg[i]) seedFg[i] = 0;
        if (seedFg[i]) histBgMask[i] = 0;
    }
    size_t fgSeedCount = 0, bgSeedCount = 0;
    for (size_t i = 0; i < N; ++i) {
        if (seedFg[i]) ++fgSeedCount;
        if (histBgMask[i]) ++bgSeedCount;
    }
    if (!dlMain && fgSeedCount == 0)
        return failWith("前景提示全部落在背景/负点上，请重新点击目标");
    if (bgSeedCount == 0 && !autoMode) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (x < 2 || y < 2 || x >= w - 2 || y >= h - 2) {
                    const size_t i = static_cast<size_t>(y) * w + x;
                    if (!seedFg[i]) {
                        seedBg[i] = 1;
                        histBgMask[i] = 1;
                    }
                }
        for (size_t i = 0; i < N; ++i)
            if (histBgMask[i]) ++bgSeedCount;
    }
    if (!dlMain && bgSeedCount == 0)
        return failWith("无法估计背景模型：请缩小提示区域或添加背景点");

    // ---- 直方图 ----
    Hist histFg, histBg;
    bool haveHist = false;
    if (fgSeedCount > 0 && bgSeedCount > 0) {
        for (size_t i = 0; i < N; ++i) {
            if (seedFg[i]) histFg.add(wi.lab(static_cast<int>(i)), wi.d[i]);
            else if (histBgMask[i]) histBg.add(wi.lab(static_cast<int>(i)), wi.d[i]);
        }
        if (histBg.cn <= 0.0) {
            for (size_t i = 0; i < N; ++i)
                if (!seedFg[i]) histBg.add(wi.lab(static_cast<int>(i)), wi.d[i]);
        }
        histFg.finalize();
        histBg.finalize();
        haveHist = histFg.cn > 0.0 && histBg.cn > 0.0;
    }

    // ---- 平滑项自适应 β ----
    double sumC = 1.0, sumD = 0.0004;
    size_t cntC = 0, cntD = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            const Lab ci = wi.lab(static_cast<int>(i));
            if (x + 1 < w) {
                const size_t j = i + 1;
                sumC += labDist2(ci, wi.lab(static_cast<int>(j)));
                ++cntC;
                if (usedDepth && wi.d[i] >= 0.0f && wi.d[j] >= 0.0f) {
                    const double dd = wi.d[i] - wi.d[j];
                    sumD += dd * dd;
                    ++cntD;
                }
            }
            if (y + 1 < h) {
                const size_t j = i + w;
                sumC += labDist2(ci, wi.lab(static_cast<int>(j)));
                ++cntC;
                if (usedDepth && wi.d[i] >= 0.0f && wi.d[j] >= 0.0f) {
                    const double dd = wi.d[i] - wi.d[j];
                    sumD += dd * dd;
                    ++cntD;
                }
            }
        }
    }
    const double betaC =
        1.0 / (2.0 * std::max(cntC ? sumC / static_cast<double>(cntC) : 1.0, 1.0));
    const double betaD =
        1.0 / (2.0 * std::max(cntD ? sumD / static_cast<double>(cntD) : 0.0004, 0.0004));
    const double lambda = 1.2 + 2.6 * opt.edgeSensitivity;

    // ---- 梯度（懒计算） ----
    std::vector<float> gradCache;
    const auto ensureGrad = [&]() -> const std::vector<float>& {
        if (gradCache.empty()) gradCache = computeGradientMap(wi, usedDepth, wd);
        return gradCache;
    };

    // ---- 图割（可选直方图一元项 + 可选概率先验融合） ----
    const auto runCut = [&](const Hist& hfg, const Hist& hbg, bool useHist, const std::vector<float>* probPrior,
                            double probW) -> std::vector<uint8_t> {
        const int S = static_cast<int>(N), T = static_cast<int>(N) + 1;
        MaxFlow mf(static_cast<int>(N) + 2, N * 14 + 64);
        const double SCALE = 100.0;
        const long long INF = 100000000LL;
        for (size_t i = 0; i < N; ++i) {
            double uf = 0.0, ub = 0.0;
            if (useHist) {
                const Lab c = wi.lab(static_cast<int>(i));
                const size_t cb = static_cast<size_t>(colorBin(c));
                uf += -std::log(static_cast<double>(hfg.pc[cb]));
                ub += -std::log(static_cast<double>(hbg.pc[cb]));
                if (usedDepth && wi.d[i] >= 0.0f) {
                    const size_t db = static_cast<size_t>(depthBin(wi.d[i]));
                    uf -= wd * std::log(static_cast<double>(hfg.pd[db]));
                    ub -= wd * std::log(static_cast<double>(hbg.pd[db]));
                }
            }
            if (probPrior && probPrior->size() == N) {
                const double p = std::clamp(static_cast<double>((*probPrior)[i]), 0.03, 0.97);
                uf += -probW * std::log(p);
                ub += -probW * std::log(1.0 - p);
            }
            long long capS = std::clamp<long long>(std::llround(ub * SCALE), 1, INF);  // 判为背景的代价
            long long capT = std::clamp<long long>(std::llround(uf * SCALE), 1, INF);  // 判为前景的代价
            if (seedFg[i]) capS = INF;
            if (seedBg[i] || hardBg[i]) capT = INF;
            mf.addEdge(S, static_cast<int>(i), capS);
            mf.addEdge(static_cast<int>(i), T, capT);
        }
        const auto addPair = [&](size_t i, size_t j, double diag) {
            const Lab ci = wi.lab(static_cast<int>(i));
            const Lab cj = wi.lab(static_cast<int>(j));
            const double dc = static_cast<double>(labDist2(ci, cj));
            double dd = 0.0;
            bool ddOk = false;
            if (usedDepth && wi.d[i] >= 0.0f && wi.d[j] >= 0.0f) {
                const double t = static_cast<double>(wi.d[i] - wi.d[j]);
                dd = t * t;
                ddOk = true;
            }
            const double e = std::exp(-betaC * dc - (ddOk ? wd * betaD * dd : 0.0));
            const double val = lambda * diag * e;
            if (val < 0.02) return;
            const long long cap = std::clamp<long long>(std::llround(val * SCALE), 1, 100000LL);
            mf.addUndirected(static_cast<int>(i), static_cast<int>(j), cap);
        };
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * w + x;
                if (x + 1 < w) addPair(i, i + 1, 1.0);
                if (y + 1 < h) {
                    addPair(i, i + w, 1.0);
                    if (x + 1 < w) addPair(i, i + w + 1, 0.70710678);
                    if (x > 0) addPair(i, i + w - 1, 0.70710678);
                }
            }
        }
        mf.maxflow(S, T);
        const std::vector<uint8_t> side = mf.sourceSide(S);
        std::vector<uint8_t> fgMask(N, 0);
        for (size_t i = 0; i < N; ++i) fgMask[i] = side[i] ? 1 : 0;
        return fgMask;
    };

    const auto fillSmallHoles = [&](std::vector<uint8_t>& m) {
        std::vector<uint8_t> inv(N, 0);
        for (size_t i = 0; i < N; ++i) inv[i] = m[i] ? 0 : 1;
        const Comps bg = labelComponents(inv, w, h, true);
        const int holeMax = std::max(4, static_cast<int>(static_cast<double>(N) * 0.0004));
        std::vector<uint8_t> fill(static_cast<size_t>(bg.count), 0);
        for (int c = 0; c < bg.count; ++c)
            if (!bg.border[static_cast<size_t>(c)] && bg.size[static_cast<size_t>(c)] <= holeMax)
                fill[static_cast<size_t>(c)] = 1;
        for (size_t i = 0; i < N; ++i)
            if (inv[i] && bg.id[i] >= 0 && fill[static_cast<size_t>(bg.id[i])]) m[i] = 1;
    };

    // 连通域选择：优先包含正点/区域最大重叠/自动模式最大概率和，最后兜底最大域
    const auto selectPrimary = [&](const std::vector<uint8_t>& cand, const std::vector<float>* probMap,
                                   bool autoSel) -> std::vector<uint8_t> {
        const Comps cc = labelComponents(cand, w, h, true);
        if (cc.count == 0) return {};
        std::vector<int> ovPick(static_cast<size_t>(cc.count), 0), ovSeed(static_cast<size_t>(cc.count), 0),
            ovRoi(static_cast<size_t>(cc.count), 0);
        std::vector<double> probSum(static_cast<size_t>(cc.count), 0.0);
        for (size_t i = 0; i < N; ++i) {
            const int cid = cc.id[i];
            if (cid < 0) continue;
            if (pickMask[i]) ++ovPick[static_cast<size_t>(cid)];
            if (seedFg[i]) ++ovSeed[static_cast<size_t>(cid)];
            if (roi[i]) ++ovRoi[static_cast<size_t>(cid)];
            if (probMap && probMap->size() == N && (*probMap)[i] > 0.5f)
                probSum[static_cast<size_t>(cid)] += (*probMap)[i];
        }
        std::vector<uint8_t> take(static_cast<size_t>(cc.count), 0);
        bool any = false;
        for (int c = 0; c < cc.count; ++c)
            if (ovPick[static_cast<size_t>(c)] > 0) {
                take[static_cast<size_t>(c)] = 1;
                any = true;
            }
        if (!any && hasRegion) {
            int best = -1;
            int bestOv = 0;
            for (int c = 0; c < cc.count; ++c)
                if (ovRoi[static_cast<size_t>(c)] > bestOv) {
                    bestOv = ovRoi[static_cast<size_t>(c)];
                    best = c;
                }
            if (best >= 0) {
                take[static_cast<size_t>(best)] = 1;
                any = true;
            }
        }
        if (!any && autoSel && probMap) {
            int best = -1;
            double bs = -1.0;
            for (int c = 0; c < cc.count; ++c)
                if (probSum[static_cast<size_t>(c)] > bs) {
                    bs = probSum[static_cast<size_t>(c)];
                    best = c;
                }
            if (best >= 0) {
                take[static_cast<size_t>(best)] = 1;
                any = true;
            }
        }
        if (!any) {
            for (int c = 0; c < cc.count; ++c)
                if (ovSeed[static_cast<size_t>(c)] > 0) {
                    take[static_cast<size_t>(c)] = 1;
                    any = true;
                }
        }
        if (!any) {
            int best = 0;
            for (int c = 1; c < cc.count; ++c)
                if (cc.size[static_cast<size_t>(c)] > cc.size[static_cast<size_t>(best)]) best = c;
            take[static_cast<size_t>(best)] = 1;
        }
        std::vector<uint8_t> out(N, 0);
        for (size_t i = 0; i < N; ++i)
            if (cand[i] && cc.id[i] >= 0 && take[static_cast<size_t>(cc.id[i])]) out[i] = 1;
        fillSmallHoles(out);
        return out;
    };

    // ---- 主分割 ----
    std::vector<uint8_t> primaryWork;
    std::vector<float> probMap;   // 仅 DL 主模型
    std::string dlErr;
    if (dlMain) {
        if (!dl->predict(mainModelId(opt.model), frame, prompts, w, h, probMap, dlErr))
            return failWith("深度学习推理失败：" + (dlErr.empty() ? "未知错误" : dlErr));
        if (probMap.size() != N) return failWith("深度学习输出尺寸与图像不符");
        res.dlUsed = true;
        std::vector<uint8_t> binMask(N, 0);
        for (size_t i = 0; i < N; ++i) {
            if (hardBg[i]) continue;
            if (negUser[i] && probMap[i] < 0.75f) continue;
            if (seedBg[i] && !autoMode && negCount > 0 && negUser[i]) continue;
            if (probMap[i] >= 0.5f) binMask[i] = 1;
        }
        primaryWork = selectPrimary(binMask, &probMap, autoMode);
    } else if (opt.model == SegMainModel::ClassicGraphCut) {
        std::vector<uint8_t> fgMask = runCut(histFg, histBg, true, nullptr, 0.0);
        const int iters = hasRegion ? 1 : opt.iterations;
        for (int it = 1; it < iters; ++it) {
            Hist f2, b2;
            for (size_t i = 0; i < N; ++i) {
                if (fgMask[i]) f2.add(wi.lab(static_cast<int>(i)), wi.d[i]);
                else b2.add(wi.lab(static_cast<int>(i)), wi.d[i]);
            }
            if (f2.cn < 20.0 || b2.cn < 20.0) break;
            f2.finalize();
            b2.finalize();
            std::vector<uint8_t> m2 = runCut(f2, b2, true, nullptr, 0.0);
            size_t overlap = 0;
            for (size_t i = 0; i < N; ++i)
                if (m2[i] && (pickMask[i] || seedFg[i])) ++overlap;
            if (overlap > 0) fgMask.swap(m2);
            else break;
        }
        primaryWork = selectPrimary(fgMask, nullptr, false);
    } else if (opt.model == SegMainModel::ClassicRegionGrow) {
        const std::vector<float> score = likelihoodScore(wi, histFg, histBg, usedDepth, wd);
        std::vector<uint8_t> block(N, 0);
        for (size_t i = 0; i < N; ++i) block[i] = (seedBg[i] || hardBg[i]) ? 1 : 0;
        const std::vector<uint8_t> fgMask = regionGrowMain(wi, seedFg, block, score);
        primaryWork = selectPrimary(fgMask, nullptr, false);
    } else {  // ClassicWatershed
        const std::vector<float>& g = ensureGrad();
        const std::vector<float> score = likelihoodScore(wi, histFg, histBg, usedDepth, wd);
        std::vector<int> labels(N, 0);
        for (size_t i = 0; i < N; ++i) {
            if (seedFg[i]) labels[i] = 1;
            else if (seedBg[i] || hardBg[i]) labels[i] = 2;
        }
        for (int y = 0; y < h; y += 8)
            for (int x = 0; x < w; x += 8) {
                const size_t i = static_cast<size_t>(y) * w + x;
                if (labels[i] == 0 && !seedFg[i] && !hardBg[i] && score[i] < -1.2f) labels[i] = 2;
            }
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (x == 0 || y == 0 || x == w - 1 || y == h - 1) {
                    const size_t i = static_cast<size_t>(y) * w + x;
                    if (labels[i] == 0) labels[i] = 2;
                }
        watershedFlood(g, labels, w, h);
        std::vector<uint8_t> fgMask(N, 0);
        for (size_t i = 0; i < N; ++i) fgMask[i] = labels[i] == 1 ? 1 : 0;
        primaryWork = selectPrimary(fgMask, nullptr, false);
    }
    if (primaryWork.empty())
        return failWith("未分割出前景区域：请调整提示位置、增大区域或切换分割模型");

    // ---- 辅助/后处理 ----
    bool refineDl = false;
    if (opt.assist == SegAssist::DeepRefine) {
        std::string why;
        if (!dl || !dl->available("boundary_refiner", &why)) {
            res.note = "DeepRefine 边界细化模型不可用，已退回引导滤波";
        } else {
            refineDl = true;
        }
    } else if (opt.assist == SegAssist::Watershed) {
        const std::vector<float>& g = ensureGrad();
        const std::vector<uint8_t> refined =
            watershedRefineMask(primaryWork, dlMain ? &probMap : nullptr, g, w, h);
        std::vector<uint8_t> cleaned = selectPrimary(refined, dlMain ? &probMap : nullptr, autoMode);
        if (!cleaned.empty()) primaryWork.swap(cleaned);
    } else if (opt.assist == SegAssist::RegionGrow) {
        Hist afg, abg;
        for (size_t i = 0; i < N; ++i) {
            if (primaryWork[i]) afg.add(wi.lab(static_cast<int>(i)), wi.d[i]);
            else abg.add(wi.lab(static_cast<int>(i)), wi.d[i]);
        }
        afg.finalize();
        abg.finalize();
        const std::vector<uint8_t> refined = regionGrowRefine(primaryWork, wi, afg, abg, usedDepth, wd);
        std::vector<uint8_t> cleaned = selectPrimary(refined, dlMain ? &probMap : nullptr, autoMode);
        if (!cleaned.empty()) primaryWork.swap(cleaned);
    } else if (opt.assist == SegAssist::GraphCut) {
        if (opt.model != SegMainModel::ClassicGraphCut) {
            Hist afg, abg;
            bool useHist = haveHist;
            if (haveHist) {
                afg = histFg;
                abg = histBg;
            } else {
                for (size_t i = 0; i < N; ++i) {
                    if (primaryWork[i]) afg.add(wi.lab(static_cast<int>(i)), wi.d[i]);
                    else abg.add(wi.lab(static_cast<int>(i)), wi.d[i]);
                }
                afg.finalize();
                abg.finalize();
                useHist = afg.cn > 0.0 && abg.cn > 0.0;
            }
            const std::vector<uint8_t> ref =
                dlMain ? runCut(afg, abg, useHist, &probMap, 6.0) : runCut(afg, abg, useHist, nullptr, 0.0);
            std::vector<uint8_t> cleaned = selectPrimary(ref, dlMain ? &probMap : nullptr, autoMode);
            if (!cleaned.empty()) primaryWork.swap(cleaned);
        }
    }

    size_t primaryAreaW = 0;
    for (size_t i = 0; i < N; ++i)
        if (primaryWork[i]) ++primaryAreaW;
    if (primaryAreaW == 0) return failWith("辅修后主目标为空：请调整提示或切换辅助方法");

    // ---- 相似目标 ----
    std::vector<uint8_t> labelWork(N, 0);
    struct Pending {
        std::vector<uint8_t> mask;
        SegInstance inst;
    };
    std::vector<Pending> extra;

    if (opt.findSimilar && opt.maxInstances > 1) {
        Hist pHist, bHist;
        for (size_t i = 0; i < N; ++i) {
            if (primaryWork[i]) pHist.add(wi.lab(static_cast<int>(i)), wi.d[i]);
            else bHist.add(wi.lab(static_cast<int>(i)), wi.d[i]);
        }
        pHist.finalize();
        bHist.finalize();
        std::vector<float> pHC(kColorHistN, 0.0f), pHD(kDepthBins, 0.0f);
        {
            double sum = 0.0;
            for (float v : pHist.c) sum += v;
            for (int b = 0; b < kColorHistN; ++b)
                pHC[static_cast<size_t>(b)] = sum > 0.0 ? static_cast<float>(pHist.c[static_cast<size_t>(b)] / sum) : 0.0f;
            double sd = 0.0;
            for (float v : pHist.d) sd += v;
            for (int b = 0; b < kDepthBins; ++b)
                pHD[static_cast<size_t>(b)] = sd > 0.0 ? static_cast<float>(pHist.d[static_cast<size_t>(b)] / sd) : 0.0f;
        }
        std::vector<float> prob(N, 0.0f);
        for (size_t i = 0; i < N; ++i) {
            const Lab c = wi.lab(static_cast<int>(i));
            const size_t cb = static_cast<size_t>(colorBin(c));
            double s = std::log(static_cast<double>(pHist.pc[cb])) -
                       std::log(static_cast<double>(bHist.pc[cb]));
            if (usedDepth && wi.d[i] >= 0.0f) {
                const size_t db = static_cast<size_t>(depthBin(wi.d[i]));
                s += wd * (std::log(static_cast<double>(pHist.pd[db])) -
                           std::log(static_cast<double>(bHist.pd[db])));
            }
            prob[i] = static_cast<float>(1.0 / (1.0 + std::exp(-0.8 * s)));
        }
        std::vector<float> smooth(N, 0.0f);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float acc = 0.0f;
                int cnt = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int yy = y + dy;
                    if (yy < 0 || yy >= h) continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int xx = x + dx;
                        if (xx < 0 || xx >= w) continue;
                        acc += prob[static_cast<size_t>(yy) * w + xx];
                        ++cnt;
                    }
                }
                smooth[static_cast<size_t>(y) * w + x] = acc / static_cast<float>(std::max(1, cnt));
            }
        }
        const std::vector<uint8_t> pDil = dilate(primaryWork, w, h, 2);
        const float candThr = static_cast<float>(clampd(0.30 + 0.30 * opt.similarityThreshold, 0.35, 0.65));
        std::vector<uint8_t> candMask(N, 0);
        for (size_t i = 0; i < N; ++i)
            if (!pDil[i] && smooth[i] >= candThr) candMask[i] = 1;
        const Comps cc = labelComponents(candMask, w, h, true);
        const double minAreaW = std::max(12.0, opt.minAreaRatio * static_cast<double>(primaryAreaW));
        const double maxAreaW = opt.maxAreaRatio * static_cast<double>(primaryAreaW);
        struct Score {
            int comp;
            double score;
        };
        std::vector<Score> scores;
        int pbx0 = w, pby0 = h, pbx1 = -1, pby1 = -1;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (primaryWork[static_cast<size_t>(y) * w + x]) {
                    pbx0 = std::min(pbx0, x);
                    pbx1 = std::max(pbx1, x);
                    pby0 = std::min(pby0, y);
                    pby1 = std::max(pby1, y);
                }
        const double pAsp = static_cast<double>(pbx1 - pbx0 + 1) / std::max(1, pby1 - pby0 + 1);
        const double pExt = static_cast<double>(primaryAreaW) /
                            std::max(1.0, static_cast<double>((pbx1 - pbx0 + 1) * (pby1 - pby0 + 1)));
        for (int c = 0; c < cc.count; ++c) {
            const double area = static_cast<double>(cc.size[static_cast<size_t>(c)]);
            if (area < minAreaW || area > maxAreaW) continue;
            std::array<float, kColorHistN> hc{};
            std::array<float, kDepthBins> hd{};
            double cn = 0.0, dn = 0.0;
            bool blocked = false;
            for (int y = cc.by[static_cast<size_t>(c)];
                 y < cc.by[static_cast<size_t>(c)] + cc.bh[static_cast<size_t>(c)]; ++y) {
                for (int x = cc.bx[static_cast<size_t>(c)];
                     x < cc.bx[static_cast<size_t>(c)] + cc.bw[static_cast<size_t>(c)]; ++x) {
                    const size_t i = static_cast<size_t>(y) * w + x;
                    if (cc.id[i] != c) continue;
                    if (negUser[i]) blocked = true;
                    const Lab lab = wi.lab(static_cast<int>(i));
                    hc[static_cast<size_t>(colorBin(lab))] += 1.0f;
                    cn += 1.0;
                    if (wi.d[i] >= 0.0f) {
                        hd[static_cast<size_t>(depthBin(wi.d[i]))] += 1.0f;
                        dn += 1.0;
                    }
                }
            }
            if (blocked) continue;
            double bcC = 0.0;
            if (cn > 0.0) {
                for (int b = 0; b < kColorHistN; ++b) {
                    const double q = static_cast<double>(hc[static_cast<size_t>(b)]) / cn;
                    bcC += std::sqrt(std::max(0.0, q * static_cast<double>(pHC[static_cast<size_t>(b)])));
                }
            }
            double bcD = 0.0;
            if (usedDepth && dn > 0.0 && pHist.dn > 0.0) {
                for (int b = 0; b < kDepthBins; ++b) {
                    const double q = static_cast<double>(hd[static_cast<size_t>(b)]) / dn;
                    bcD += std::sqrt(std::max(0.0, q * static_cast<double>(pHD[static_cast<size_t>(b)])));
                }
            }
            const double asp = static_cast<double>(cc.bw[static_cast<size_t>(c)]) /
                               std::max(1, cc.bh[static_cast<size_t>(c)]);
            const double ext = area /
                               std::max(1.0, static_cast<double>(cc.bw[static_cast<size_t>(c)] * cc.bh[static_cast<size_t>(c)]));
            const double shape = 0.5 * std::min(asp, pAsp) / std::max(asp, pAsp) +
                                 0.5 * std::min(ext, pExt) / std::max(ext, pExt);
            double score = 0.0;
            if (usedDepth) {
                score = (1.0 - wd) * (0.68 * bcC + 0.32 * shape) +
                        wd * (0.55 * bcD + 0.27 * bcC + 0.18 * shape);
            } else {
                score = 0.70 * bcC + 0.30 * shape;
            }
            if (score >= opt.similarityThreshold) scores.push_back({c, score});
        }
        std::sort(scores.begin(), scores.end(), [](const Score& a, const Score& b) { return a.score > b.score; });
        const int takeMax = std::min<int>(static_cast<int>(scores.size()), opt.maxInstances - 1);
        for (int k = 0; k < takeMax; ++k) {
            const Score& sc = scores[static_cast<size_t>(k)];
            Pending pd;
            pd.mask.assign(N, 0);
            for (size_t i = 0; i < N; ++i)
                if (cc.id[i] == sc.comp) pd.mask[i] = 1;
            pd.inst.label = 2 + k;
            pd.inst.primary = false;
            pd.inst.similarity = sc.score;
            extra.push_back(std::move(pd));
        }
    }
    (void)labelWork;

    // ---- 全分辨率细化 + 统计 ----
    const bool guided = opt.refineBoundary && opt.assist != SegAssist::None && !refineDl;
    GuideIntegral gi;
    if (guided) gi.build(frame);

    const size_t fn = static_cast<size_t>(fw) * fh;
    res.labelMap.assign(fn, 0);
    res.instances.clear();

    const auto finishInstance = [&](int label, bool primary, double similarity,
                                    const std::vector<uint8_t>& workMask) {
        std::vector<uint8_t> full = refineToFull(workMask, w, h, frame, gi, guided);
        if (refineDl && dl && !full.empty()) {
            std::vector<float> coarse(full.size(), 0.0f);
            for (size_t i = 0; i < full.size(); ++i) coarse[i] = full[i] ? 1.0f : 0.0f;
            std::vector<float> refined;
            std::string rerr;
            if (dl->predictRefine("boundary_refiner", frame, coarse, fw, fh, refined, rerr) &&
                refined.size() == full.size()) {
                res.dlUsed = true;
                std::vector<uint8_t> hard(full.size(), 0);
                for (size_t i = 0; i < full.size(); ++i)
                    if (refined[i] >= 0.5f) hard[i] = 1;
                const Comps rc = labelComponents(hard, fw, fh, true);
                std::vector<uint8_t> keep(static_cast<size_t>(rc.count), 0);
                for (size_t i = 0; i < full.size(); ++i)
                    if (hard[i] && full[i]) keep[static_cast<size_t>(rc.id[i])] = 1;
                std::vector<uint8_t> outF(full.size(), 0);
                size_t kept = 0, origArea = 0;
                for (size_t i = 0; i < full.size(); ++i) {
                    if (full[i]) ++origArea;
                    if (hard[i] && keep[static_cast<size_t>(rc.id[i])]) {
                        outF[i] = 1;
                        ++kept;
                    }
                }
                if (kept > 0 && kept * 4 >= origArea) full.swap(outF);
            } else if (!rerr.empty() && res.note.empty()) {
                res.note = "DeepRefine 推理失败，保留原掩膜：" + rerr;
            }
        }
        SegInstance inst;
        inst.label = label;
        inst.primary = primary;
        inst.similarity = similarity;
        int minx = fw, miny = fh, maxx = -1, maxy = -1;
        double sx = 0.0, sy = 0.0, sr = 0.0, sg = 0.0, sb = 0.0, sd = 0.0;
        int dn = 0;
        for (int y = 0; y < fh; ++y) {
            for (int x = 0; x < fw; ++x) {
                const size_t i = static_cast<size_t>(y) * fw + x;
                if (!full[i]) continue;
                if (res.labelMap[i] != 0) continue;  // 主目标优先，避免边界重叠
                res.labelMap[i] = static_cast<uint8_t>(label);
                ++inst.area;
                sx += x + 0.5;
                sy += y + 0.5;
                minx = std::min(minx, x);
                maxx = std::max(maxx, x);
                miny = std::min(miny, y);
                maxy = std::max(maxy, y);
                const uint8_t* p = frame.rgb.data() + i * 3;
                sr += p[0];
                sg += p[1];
                sb += p[2];
                if (frame.hasDepth() && frame.depthValid[i]) {
                    sd += frame.depthValue(frame.depth[i]);
                    ++dn;
                }
            }
        }
        if (inst.area <= 0) return false;
        inst.areaRatio = static_cast<double>(inst.area) / static_cast<double>(fn);
        inst.bx = minx;
        inst.by = miny;
        inst.bw = maxx - minx + 1;
        inst.bh = maxy - miny + 1;
        inst.cx = sx / inst.area;
        inst.cy = sy / inst.area;
        inst.meanRgb[0] = sr / inst.area;
        inst.meanRgb[1] = sg / inst.area;
        inst.meanRgb[2] = sb / inst.area;
        inst.hasDepth = dn > 0;
        inst.meanDepth = dn > 0 ? sd / dn : 0.0;
        res.instances.push_back(inst);
        return true;
    };

    if (!finishInstance(1, true, 1.0, primaryWork)) return failWith("主目标细化后为空");
    for (auto& pd : extra) {
        if (res.instances.size() >= static_cast<size_t>(opt.maxInstances)) break;
        finishInstance(pd.inst.label, false, pd.inst.similarity, pd.mask);
    }
    {
        bool contig = true;
        for (size_t i = 0; i < res.instances.size(); ++i)
            if (res.instances[i].label != static_cast<int>(i) + 1) contig = false;
        if (!contig) {
            std::vector<uint8_t> remap(256, 0);
            for (size_t i = 0; i < res.instances.size(); ++i) {
                remap[static_cast<size_t>(res.instances[i].label)] = static_cast<uint8_t>(i + 1);
                res.instances[i].label = static_cast<int>(i) + 1;
            }
            for (size_t i = 0; i < fn; ++i) res.labelMap[i] = remap[res.labelMap[i]];
        }
    }

    res.ok = true;
    res.elapsedMs = static_cast<int>(
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count());
    return res;
}

}  // namespace pcdv::seg
