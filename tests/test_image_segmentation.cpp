/** test_image_segmentation.cpp — 图像分割引擎 + 图像读入的单元测试（合成场景，不依赖外部文件）。 */

#include <gtest/gtest.h>

#include "common/ImageFrame.h"
#include "common/ImageSegmentation.h"
#include "io/ImageIO.h"
#include "io/SegmentationIO.h"
#include "inference/SegOnnxRunner.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <cstdint>
#include <string>
#include <vector>

using namespace pcdv;
using namespace pcdv::seg;

namespace {

struct Truth {
    int w = 0, h = 0;
    std::vector<uint8_t> mask;
    Truth(int w_, int h_) : w(w_), h(h_), mask(static_cast<size_t>(w_) * h_, 0) {}
    void disc(int cx, int cy, int r, int inner = 0) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const double dx = x + 0.5 - cx, dy = y + 0.5 - cy;
                const double d = std::sqrt(dx * dx + dy * dy);
                if (d <= r && d >= inner) mask[static_cast<size_t>(y) * w + x] = 1;
            }
    }
    void rect(int x0, int y0, int x1, int y1) {
        for (int y = std::max(0, y0); y < std::min(h, y1); ++y)
            for (int x = std::max(0, x0); x < std::min(w, x1); ++x)
                mask[static_cast<size_t>(y) * w + x] = 1;
    }
};

void setPx(ImageFrame& f, int x, int y, int r, int g, int b) {
    if (x < 0 || y < 0 || x >= f.width || y >= f.height) return;
    const size_t i = (static_cast<size_t>(y) * f.width + x) * 3;
    f.rgb[i] = static_cast<uint8_t>(std::clamp(r, 0, 255));
    f.rgb[i + 1] = static_cast<uint8_t>(std::clamp(g, 0, 255));
    f.rgb[i + 2] = static_cast<uint8_t>(std::clamp(b, 0, 255));
}

void fillRect(ImageFrame& f, int x0, int y0, int x1, int y1, int r, int g, int b) {
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) setPx(f, x, y, r, g, b);
}

void fillDisc(ImageFrame& f, double cx, double cy, double r, int rr, int gg, int bb, double inner = 0.0) {
    for (int y = 0; y < f.height; ++y) {
        for (int x = 0; x < f.width; ++x) {
            const double dx = x + 0.5 - cx, dy = y + 0.5 - cy;
            const double d = std::sqrt(dx * dx + dy * dy);
            if (d <= r && d >= inner) {
                // 轻微径向明暗（更接近实拍，不考验纯色假设）
                const double sh = 1.0 - 0.16 * std::clamp(d / std::max(1.0, r), 0.0, 1.0);
                setPx(f, x, y, static_cast<int>(rr * sh), static_cast<int>(gg * sh), static_cast<int>(bb * sh));
            }
        }
    }
}

void addNoise(ImageFrame& f, int amp, uint32_t seed) {
    uint32_t s = seed;
    for (size_t i = 0; i < f.rgb.size(); ++i) {
        s = s * 1664525u + 1013904223u;
        const int n = static_cast<int>((s >> 24) % static_cast<uint32_t>(2 * amp + 1)) - amp;
        f.rgb[i] = static_cast<uint8_t>(std::clamp(static_cast<int>(f.rgb[i]) + n, 0, 255));
    }
}

ImageFrame baseFrame(int w, int h, int r, int g, int b) {
    ImageFrame f;
    f.width = w;
    f.height = h;
    f.rgb.assign(static_cast<size_t>(w) * h * 3, 0);
    for (int y = 0; y < h; ++y) {
        const double t = static_cast<double>(y) / std::max(1, h - 1);
        for (int x = 0; x < w; ++x) {
            const int shade = static_cast<int>(10.0 * t);
            setPx(f, x, y, r - shade, g - shade, b - shade);
        }
    }
    return f;
}

double iou(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    EXPECT_EQ(a.size(), b.size());
    size_t inter = 0, uni = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        const bool pa = a[i] != 0, pb = b[i] != 0;
        if (pa && pb) ++inter;
        if (pa || pb) ++uni;
    }
    return uni == 0 ? 0.0 : static_cast<double>(inter) / static_cast<double>(uni);
}

std::vector<uint8_t> truthFull(const Truth& t) { return t.mask; }

std::vector<uint8_t> to255(const std::vector<uint8_t>& m) {
    std::vector<uint8_t> o(m.size());
    for (size_t i = 0; i < m.size(); ++i) o[i] = m[i] ? 255 : 0;
    return o;
}

/** 480x320 彩色场景：3 个红圆盘（相似）+ 1 个蓝圆盘 + 1 个绿色矩形。 */
ImageFrame makeDiscScene(Truth* truthRed0 = nullptr) {
    const int W = 480, H = 320;
    ImageFrame f = baseFrame(W, H, 42, 48, 58);
    const int reds[3][2] = {{90, 90}, {230, 100}, {370, 86}};
    for (const auto& c : reds) fillDisc(f, c[0], c[1], 32, 208, 96, 64);
    fillDisc(f, 110, 230, 30, 70, 110, 190);
    fillRect(f, 300, 210, 392, 268, 58, 140, 92);
    addNoise(f, 4, 12345);
    if (truthRed0) truthRed0->disc(reds[0][0], reds[0][1], 32);
    return f;
}

/** 480x320 灰度场景：4 个浅灰圆盘 + 1 个深灰矩形。 */
ImageFrame makeGrayScene() {
    const int W = 480, H = 320;
    ImageFrame f = baseFrame(W, H, 45, 45, 45);
    const int discs[4][2] = {{80, 80}, {200, 70}, {330, 82}, {120, 215}};
    for (const auto& c : discs) fillDisc(f, c[0], c[1], 30, 190, 190, 190);
    fillRect(f, 300, 200, 380, 260, 88, 88, 88);
    f.sourceGray = true;
    addNoise(f, 3, 77);
    return f;
}

/** 480x320 深度+RGB 场景：近景橙块 x3 + 远景橙块 x1 + 近景蓝块 x1。 */
ImageFrame makeDepthScene() {
    const int W = 480, H = 320;
    ImageFrame f = baseFrame(W, H, 120, 130, 146);
    struct B { int x0, y0, x1, y1, r, g, b; float mm; };
    const B blocks[] = {
        {40, 50, 130, 106, 224, 118, 48, 300.0f},
        {180, 44, 270, 100, 224, 118, 48, 302.0f},
        {320, 52, 410, 108, 224, 118, 48, 298.0f},
        {200, 220, 290, 276, 224, 118, 48, 486.0f},
        {380, 220, 470, 276, 62, 108, 186, 305.0f},
    };
    for (const auto& b : blocks) fillRect(f, b.x0, b.y0, b.x1, b.y1, b.r, b.g, b.b);
    addNoise(f, 3, 9);

    const size_t n = static_cast<size_t>(W) * H;
    f.depth.assign(n, 0.0f);
    f.depthValid.assign(n, 1);
    const float scale = 0.02f, offset = 200.0f;
    float mn = 1e9f, mx = -1e9f;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            float mm = 600.0f + 0.05f * (static_cast<float>(x) - static_cast<float>(W) / 2.0f) +
                       0.03f * (static_cast<float>(y) - static_cast<float>(H) / 2.0f);
            for (const auto& b : blocks)
                if (x >= b.x0 && x < b.x1 && y >= b.y0 && y < b.y1) { mm = b.mm; break; }
            const float raw = std::round((mm - offset) / scale);
            f.depth[static_cast<size_t>(y) * W + x] = raw;
            mn = std::min(mn, raw);
            mx = std::max(mx, raw);
        }
    }
    // 无效深度斑块
    for (int y = 280; y < 300; ++y)
        for (int x = 20; x < 60; ++x) {
            f.depth[static_cast<size_t>(y) * W + x] = 0.0f;
            f.depthValid[static_cast<size_t>(y) * W + x] = 0;
        }
    f.depthMin = mn;
    f.depthMax = mx;
    f.depthCalibrated = true;
    f.depthScale = scale;
    f.depthOffset = offset;
    f.depthPath = "synthetic_depth";
    f.validDepthCount = static_cast<int>(n) - 800;
    f.depthBitDepth = 16;
    return f;
}

Truth discPromptTruth(int cx, int cy, int r) {
    Truth t(480, 320);
    t.disc(cx, cy, r);
    return t;
}

}  // namespace

TEST(ImageSegmentation, PointPromptSegmentsPrimaryAndFindsSimilar) {
    Truth truth(480, 320);
    ImageFrame f = makeDiscScene(&truth);
    PromptSet ps;
    ps.points.push_back({90.0f, 90.0f, true});
    SegOptions opt;
    opt.findSimilar = true;
    const SegResult r = segmentImage(f, ps, opt);
    ASSERT_TRUE(r.ok) << r.error;
    ASSERT_EQ(r.instances.size(), 3u) << "主目标 + 2 个相似红圆盘";
    EXPECT_TRUE(r.instances[0].primary);
    EXPECT_EQ(r.instances[0].label, 1);
    EXPECT_EQ(r.width, 480);
    EXPECT_EQ(r.height, 320);
    const double v = iou(to255(r.primaryMask()), truthFull(truth));
    std::printf("[seg] point primary IoU=%.3f area=%d elapsed=%dms\n", v, r.instances[0].area, r.elapsedMs);
    EXPECT_GT(v, 0.88);
    EXPECT_GT(r.instances[0].area, 2800);
    EXPECT_LT(r.instances[0].area, 3600);
    // 相似目标覆盖另外两个红圆盘、不含蓝圆盘/绿矩形
    for (size_t i = 1; i < r.instances.size(); ++i) {
        const auto& inst = r.instances[i];
        EXPECT_FALSE(inst.primary);
        EXPECT_GE(inst.similarity, opt.similarityThreshold);
        const std::vector<uint8_t> m = to255(r.maskOf(inst.label));
        const double blueOverlap = [&] {
            double hit = 0;
            for (int y = 190; y < 270; ++y)
                for (int x = 70; x < 150; ++x) hit += m[static_cast<size_t>(y) * 480 + x] ? 1.0 : 0.0;
            return hit;
        }();
        EXPECT_LT(blueOverlap, 10.0);
    }
    // 每个相似目标与另外两个红圆盘真值之一高度重合
    Truth t2(480, 320);
    t2.disc(230, 100, 32);
    Truth t3(480, 320);
    t3.disc(370, 86, 32);
    double bestIoU[2] = {0, 0};
    for (size_t i = 1; i < r.instances.size(); ++i) {
        const std::vector<uint8_t> m = to255(r.maskOf(r.instances[i].label));
        const double a = std::max(iou(m, truthFull(t2)), iou(m, truthFull(t3)));
        bestIoU[i - 1] = a;
    }
    EXPECT_GT(std::min(bestIoU[0], bestIoU[1]), 0.85);
    EXPECT_EQ(r.similarCount(), 2);
    EXPECT_FALSE(r.usedDepth);
}

TEST(ImageSegmentation, RectCircleLassoPrompts) {
    Truth truth(480, 320);
    ImageFrame f = makeDiscScene(&truth);
    SegOptions opt;
    opt.findSimilar = false;
    {
        PromptSet ps;
        ps.region.kind = RegionKind::Rect;
        ps.region.x = 54.0f;
        ps.region.y = 54.0f;
        ps.region.w = 72.0f;
        ps.region.h = 72.0f;
        const SegResult r = segmentImage(f, ps, opt);
        ASSERT_TRUE(r.ok) << r.error;
        ASSERT_EQ(r.instances.size(), 1u);
        const double v = iou(to255(r.primaryMask()), truthFull(truth));
        std::printf("[seg] rect IoU=%.3f area=%d elapsed=%dms\n", v, r.instances[0].area, r.elapsedMs);
        EXPECT_GT(v, 0.88);
    }
    {
        PromptSet ps;
        ps.region.kind = RegionKind::Circle;
        ps.region.cx = 90.0f;
        ps.region.cy = 90.0f;
        ps.region.r = 42.0f;
        const SegResult r = segmentImage(f, ps, opt);
        ASSERT_TRUE(r.ok) << r.error;
        const double v = iou(to255(r.primaryMask()), truthFull(truth));
        std::printf("[seg] circle IoU=%.3f area=%d elapsed=%dms\n", v, r.instances[0].area, r.elapsedMs);
        EXPECT_GT(v, 0.88);
    }
    {
        PromptSet ps;
        ps.region.kind = RegionKind::Lasso;
        ps.region.polygon = {{50, 50}, {130, 50}, {132, 96}, {118, 130}, {62, 130}, {48, 98}};
        const SegResult r = segmentImage(f, ps, opt);
        ASSERT_TRUE(r.ok) << r.error;
        const double v = iou(to255(r.primaryMask()), truthFull(truth));
        std::printf("[seg] lasso IoU=%.3f area=%d elapsed=%dms\n", v, r.instances[0].area, r.elapsedMs);
        EXPECT_GT(v, 0.88);
    }
}

TEST(ImageSegmentation, MultiPointAndNegativePoints) {
    // 两个同心圆环：外红环 + 内蓝盘。点红环得圆环；再加负点在中心得更小区域？用圆环真值检验孔洞保留
    const int W = 400, H = 300;
    ImageFrame f = baseFrame(W, H, 40, 44, 52);
    fillDisc(f, 200, 150, 70, 204, 98, 62, 34);   // 红环
    fillDisc(f, 200, 150, 34, 66, 104, 184);      // 蓝芯
    addNoise(f, 3, 5);

    PromptSet ps;
    ps.points.push_back({200.0f, 92.0f, true});   // 点在红环上
    SegOptions opt;
    opt.findSimilar = false;
    SegResult r = segmentImage(f, ps, opt);
    ASSERT_TRUE(r.ok) << r.error;
    Truth ring(W, H);
    ring.disc(200, 150, 70, 34);
    const double v = iou(to255(r.primaryMask()), truthFull(ring));
    std::printf("[seg] ring point IoU=%.3f area=%d elapsed=%dms\n", v, r.instances[0].area, r.elapsedMs);
    EXPECT_GT(v, 0.88);
    EXPECT_EQ(static_cast<int>(r.labelMap[150 * 400 + 200]), 0) << "蓝色内孔应保持背景（不吞洞）";

    // 两个并列红盘：负点排除右侧目标后，相似搜索不再返回右侧盘
    Truth t(480, 320);
    ImageFrame g = makeDiscScene(&t);
    PromptSet ps2;
    ps2.points.push_back({90.0f, 90.0f, true});
    ps2.points.push_back({230.0f, 100.0f, false});
    SegOptions opt2;
    opt2.findSimilar = true;
    const SegResult r2 = segmentImage(g, ps2, opt2);
    ASSERT_TRUE(r2.ok) << r2.error;
    const double v2 = iou(to255(r2.primaryMask()), truthFull(t));
    std::printf("[seg] point+negative primary IoU=%.3f similar=%d\n", v2, r2.similarCount());
    EXPECT_GT(v2, 0.85);
    // 负点所在红盘不进入相似列表，只剩另一个红盘
    EXPECT_EQ(r2.similarCount(), 1);
}

TEST(ImageSegmentation, GrayImagePrompt) {
    ImageFrame f = makeGrayScene();
    PromptSet ps;
    ps.points.push_back({80.0f, 80.0f, true});
    SegResult r = segmentImage(f, ps, SegOptions{});
    ASSERT_TRUE(r.ok) << r.error;
    ASSERT_EQ(r.instances.size(), 4u) << "主目标 + 3 个相似浅灰圆盘";
    std::printf("[seg] gray elapsed=%dms instances=%zu\n", r.elapsedMs, r.instances.size());
    Truth truth(480, 320);
    truth.disc(80, 80, 30);
    EXPECT_GT(iou(to255(r.primaryMask()), truthFull(truth)), 0.85);
    for (size_t i = 1; i < r.instances.size(); ++i) {
        const auto* in = &r.instances[i];
        EXPECT_FALSE(in->primary);
        EXPECT_GT(in->area, 2200);
        EXPECT_LT(in->area, 3400);
    }
}

TEST(ImageSegmentation, DepthRgbSeparatesSimilarByDepth) {
    Truth primary(480, 320);
    primary.rect(40, 50, 130, 106);
    ImageFrame f = makeDepthScene();
    PromptSet ps;
    ps.points.push_back({70.0f, 76.0f, true});
    SegOptions opt;
    opt.findSimilar = true;
    opt.depthWeight = 0.65;
    const SegResult r = segmentImage(f, ps, opt);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_TRUE(r.usedDepth);
    const double v = iou(to255(r.primaryMask()), truthFull(primary));
    std::printf("[seg] depth primary IoU=%.3f instances=%zu elapsed=%dms\n", v, r.instances.size(), r.elapsedMs);
    EXPECT_GT(v, 0.86);
    // 近景橙块 3 个（含主目标），远景橙块因深度不同被排除
    EXPECT_EQ(r.instances.size(), 3u);
    for (const auto& in : r.instances) {
        const auto* m = &in;
        // 远景块 bbox (200,220)-(290,276) 不应被任何实例覆盖超过 5%
        int hit = 0, tot = 0;
        for (int y = 220; y < 276; ++y)
            for (int x = 200; x < 290; ++x) {
                ++tot;
                if (r.labelMap[static_cast<size_t>(y) * 480 + x] == m->label) ++hit;
            }
        EXPECT_LT(static_cast<double>(hit) / tot, 0.05);
    }
    // 关闭深度权重：远景同色橙块应被当作相似目标 → 共 4 个橙色实例
    SegOptions opt0 = opt;
    opt0.depthWeight = 0.0;
    const SegResult r0 = segmentImage(f, ps, opt0);
    ASSERT_TRUE(r0.ok) << r0.error;
    EXPECT_FALSE(r0.usedDepth);
    std::printf("[seg] depthWeight=0 instances=%zu elapsed=%dms\n", r0.instances.size(), r0.elapsedMs);
    EXPECT_EQ(r0.instances.size(), 4u);
    EXPECT_GT(iou(to255(r0.primaryMask()), truthFull(primary)), 0.86);
}

TEST(ImageSegmentation, EdgeCasesAndErrors) {
    ImageFrame empty;
    PromptSet ps;
    ps.points.push_back({10.0f, 10.0f, true});
    EXPECT_FALSE(segmentImage(empty, ps).ok);

    ImageFrame f = makeDiscScene();
    PromptSet none;
    const SegResult r1 = segmentImage(f, none);
    EXPECT_FALSE(r1.ok);
    EXPECT_NE(r1.error.find("尚无提示"), std::string::npos);

    PromptSet outside;
    outside.points.push_back({-50.0f, -50.0f, true});
    const SegResult r2 = segmentImage(f, outside);
    EXPECT_FALSE(r2.ok);

    PromptSet negOnly;
    negOnly.points.push_back({90.0f, 90.0f, false});
    const SegResult r3 = segmentImage(f, negOnly);
    EXPECT_FALSE(r3.ok);

    PromptSet badRect;
    badRect.region.kind = RegionKind::Rect;
    badRect.region.x = 10.0f;
    badRect.region.y = 10.0f;
    badRect.region.w = 0.4f;
    badRect.region.h = 0.0f;
    const SegResult r4 = segmentImage(f, badRect);
    EXPECT_FALSE(r4.ok);

    PromptSet badLasso;
    badLasso.region.kind = RegionKind::Lasso;
    badLasso.region.polygon = {{1, 1}, {5, 5}};
    const SegResult r5 = segmentImage(f, badLasso);
    EXPECT_FALSE(r5.ok);

    // 1x1 极小图：前景提示覆盖整图 → 明确报错而非崩溃
    ImageFrame tiny;
    tiny.width = 1;
    tiny.height = 1;
    tiny.rgb = {120, 60, 30};
    PromptSet tps;
    tps.points.push_back({0.5f, 0.5f, true});
    const SegResult r6 = segmentImage(tiny, tps);
    EXPECT_FALSE(r6.ok);

    // 不存在的提示点越界 + 一个正常点
    PromptSet mixed;
    mixed.points.push_back({5000.0f, 5000.0f, true});
    mixed.points.push_back({90.0f, 90.0f, true});
    SegOptions opt;
    opt.findSimilar = false;
    const SegResult r7 = segmentImage(f, mixed, opt);
    EXPECT_TRUE(r7.ok) << r7.error;
    EXPECT_EQ(r7.instances.size(), 1u);
}

TEST(ImageSegmentation, PerformanceOnLargeScene) {
    // 960x640 较大场景（接近样例 panel_rgb 尺寸），点提示 + 相似搜索应保持交互级耗时
    const int W = 960, H = 640;
    ImageFrame f = baseFrame(W, H, 44, 50, 60);
    for (int i = 0; i < 6; ++i) fillDisc(f, 170.0 + (i % 4) * 200.0, 160.0 + (i / 4.0) * 300.0, 42, 206, 128, 72);
    addNoise(f, 3, 31);
    PromptSet ps;
    ps.points.push_back({170.0f, 130.0f, true});
    SegOptions opt;
    const SegResult r = segmentImage(f, ps, opt);
    ASSERT_TRUE(r.ok) << r.error;
    std::printf("[seg] large 960x640 instances=%zu elapsed=%dms\n", r.instances.size(), r.elapsedMs);
    EXPECT_GE(r.instances.size(), 5u);
    EXPECT_LT(r.elapsedMs, 3000);
}

TEST(SegImageIO, ReadsRgbGrayDepthSamples) {
    if (!segImageSupported()) GTEST_SKIP() << "OpenCV 不可用，跳过图像读入测试";
    const std::string root = PCDV_REPO_ROOT;
    {
        ImageFrame f;
        std::string err;
        ASSERT_TRUE(readSegImage(root + "/samples/seg/panel_rgb.png", f, err)) << err;
        EXPECT_EQ(f.width, 960);
        EXPECT_EQ(f.height, 640);
        EXPECT_EQ(f.kindText(), std::string("RGB"));
        EXPECT_FALSE(f.hasDepth());
        EXPECT_FALSE(f.sourceGray);
        EXPECT_EQ(f.rgb.size(), static_cast<size_t>(960 * 640 * 3));
    }
    {
        ImageFrame f;
        std::string err;
        ASSERT_TRUE(readSegImage(root + "/samples/seg/panel_gray.png", f, err)) << err;
        EXPECT_EQ(f.width, 800);
        EXPECT_EQ(f.height, 600);
        EXPECT_TRUE(f.sourceGray);
        EXPECT_EQ(f.kindText(), std::string("灰度"));
        // 灰度扩展：R=G=B
        const size_t i = (static_cast<size_t>(100) * 800 + 100) * 3;
        EXPECT_EQ(f.rgb[i], f.rgb[i + 1]);
        EXPECT_EQ(f.rgb[i + 1], f.rgb[i + 2]);
    }
    {
        ImageFrame f;
        std::string err;
        ASSERT_TRUE(readSegImage(root + "/samples/seg/parts_rgb.png", f, err)) << err;
        EXPECT_TRUE(f.hasDepth()) << "应自动配对 parts_depth.png";
        EXPECT_EQ(f.kindText(), std::string("深度+RGB"));
        EXPECT_EQ(f.width, 800);
        EXPECT_EQ(f.height, 600);
        EXPECT_TRUE(f.depthCalibrated);
        EXPECT_FLOAT_EQ(f.depthOffset, 200.0f);
        EXPECT_FLOAT_EQ(f.depthScale, 0.02f);
        EXPECT_GT(f.depthMax, f.depthMin);
        EXPECT_LT(f.validDepthCount, 800 * 600 - 1500);   // 样例含矩形 + 圆形无效深度斑
        EXPECT_GT(f.validDepthCount, 800 * 600 - 3000);
    }
    {
        ImageFrame f;
        std::string err;
        ASSERT_TRUE(readSegImageWithDepth(root + "/samples/seg/panel_rgb.png",
                                          root + "/samples/seg/parts_depth.png", f, err) == false);
        EXPECT_NE(err.find("尺寸"), std::string::npos);
    }
    {
        ImageFrame f;
        std::string err;
        EXPECT_FALSE(readSegImage(root + "/samples/seg/not_exist.png", f, err));
        EXPECT_FALSE(err.empty());
        EXPECT_FALSE(readSegImage(root + "/README.md", f, err));
    }
    EXPECT_NE(findDepthSidecar(root + "/samples/seg/parts_rgb.png").find("parts_depth.png"), std::string::npos);
}


// ---------------- 深度学习模型 / 传统辅助方法 ----------------

namespace {
void setModelDirForTest() {
    SegOnnxRunner::instance().setModelDir(std::string(PCDV_REPO_ROOT) + "/models/segmentation");
}
SegOptions dlOpts(SegMainModel m, SegAssist a = SegAssist::None) {
    SegOptions o;
    o.model = m;
    o.assist = a;
    o.findSimilar = true;
    return o;
}
}  // namespace

TEST(SegDlModels, RegistryAndPromptUnet) {
    if (!segImageSupported()) GTEST_SKIP();
    setModelDirForTest();
    auto& runner = SegOnnxRunner::instance();
    const auto models = runner.models();
    // 注册表 = 4 个自训模型 + 4 个开源 SOTA 模型（v1.8 起）；这里校验 4 个自训权重与运行时就绪
    ASSERT_GE(models.size(), 4u);
    for (const char* id : {"prompt_unet", "prompt_aspp", "saliency_net", "boundary_refiner"}) {
        bool found = false;
        for (const auto& m : models) {
            if (m.id != id) continue;
            found = true;
            EXPECT_TRUE(m.fileExists) << m.id << " 缺失: " << m.path;
        }
        EXPECT_TRUE(found) << "注册表缺少 " << id;
        EXPECT_TRUE(runner.available(id)) << id;
    }
    Truth truth(480, 320);
    ImageFrame f = makeDiscScene(&truth);
    PromptSet ps;
    ps.points.push_back({90.0f, 90.0f, true});

    // PromptUNet 纯模型（无辅助）
    SegResult r = segmentImage(f, ps, dlOpts(SegMainModel::PromptUnet, SegAssist::None), &runner);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_TRUE(r.dlUsed);
    EXPECT_EQ(r.engine, "dl:prompt_unet");
    const double v = iou(to255(r.primaryMask()), truthFull(truth));
    std::printf("[dl] prompt_unet IoU=%.3f instances=%zu elapsed=%dms assist=%s\n", v, r.instances.size(),
                r.elapsedMs, r.assist.c_str());
    EXPECT_GT(v, 0.82);
    EXPECT_EQ(r.instances.size(), 3u) << "主目标 + 2 个相似红圆盘";

    // PromptUNet + 图割融合（DL 概率 + 颜色模型 + 平滑项联合优化）
    SegResult rg = segmentImage(f, ps, dlOpts(SegMainModel::PromptUnet, SegAssist::GraphCut), &runner);
    ASSERT_TRUE(rg.ok) << rg.error;
    EXPECT_TRUE(rg.dlUsed);
    const double vg = iou(to255(rg.primaryMask()), truthFull(truth));
    std::printf("[dl] prompt_unet+graphcut IoU=%.3f instances=%zu elapsed=%dms\n", vg, rg.instances.size(), rg.elapsedMs);
    EXPECT_GT(vg, 0.85);

    // PromptUNet + DeepRefine 边界细化
    SegResult rf = segmentImage(f, ps, dlOpts(SegMainModel::PromptUnet, SegAssist::DeepRefine), &runner);
    ASSERT_TRUE(rf.ok) << rf.error;
    EXPECT_TRUE(rf.dlUsed);
    const double vr = iou(to255(rf.primaryMask()), truthFull(truth));
    std::printf("[dl] prompt_unet+deeprefine IoU=%.3f elapsed=%dms\n", vr, rf.elapsedMs);
    EXPECT_GT(vr, 0.82);
}

TEST(SegDlModels, PromptAsppAndAssists) {
    if (!segImageSupported()) GTEST_SKIP();
    setModelDirForTest();
    auto& runner = SegOnnxRunner::instance();
    ImagineRestart:
    Truth truth(480, 320);
    ImageFrame f = makeDiscScene(&truth);
    PromptSet ps;
    ps.points.push_back({90.0f, 90.0f, true});
    if (runner.available("prompt_aspp")) {
        SegResult r = segmentImage(f, ps, dlOpts(SegMainModel::PromptAspp, SegAssist::Watershed), &runner);
        ASSERT_TRUE(r.ok) << r.error;
        EXPECT_TRUE(r.dlUsed);
        EXPECT_EQ(r.engine, "dl:prompt_aspp");
        const double v = iou(to255(r.primaryMask()), truthFull(truth));
        std::printf("[dl] prompt_aspp+watershed IoU=%.3f instances=%zu elapsed=%dms\n", v, r.instances.size(), r.elapsedMs);
        EXPECT_GT(v, 0.80);
    } else {
        std::printf("[dl] prompt_aspp 模型未就绪，跳过\n");
    }
    // 各种辅助后处理在同一场景下都应正常工作
    for (SegAssist a : {SegAssist::None, SegAssist::GuidedFilter, SegAssist::RegionGrow, SegAssist::Watershed,
                        SegAssist::GraphCut, SegAssist::DeepRefine}) {
        SegResult r = segmentImage(f, ps, dlOpts(SegMainModel::PromptUnet, a), &runner);
        ASSERT_TRUE(r.ok) << assistId(a) << ": " << r.error;
        const double v = iou(to255(r.primaryMask()), truthFull(truth));
        std::printf("[dl] unet+%s IoU=%.3f instances=%zu elapsed=%dms note=%s\n", assistId(a).c_str(), v,
                    r.instances.size(), r.elapsedMs, r.note.c_str());
        EXPECT_GT(v, 0.80) << assistId(a);
    }
}

TEST(SegDlModels, SaliencyAutoAndPrompted) {
    if (!segImageSupported()) GTEST_SKIP();
    setModelDirForTest();
    auto& runner = SegOnnxRunner::instance();
    if (!runner.available("saliency_net")) GTEST_SKIP();
    // 专用场景：一个大红盘（显著性主目标）+ 3 个小红盘（相似）+ 蓝色矩形干扰
    ImageFrame f = baseFrame(480, 320, 42, 48, 58);
    fillDisc(f, 180, 160, 48, 208, 96, 64);
    fillDisc(f, 372, 70, 25, 208, 96, 64);
    fillDisc(f, 404, 166, 25, 208, 96, 64);
    fillDisc(f, 366, 258, 25, 208, 96, 64);
    fillRect(f, 36, 40, 106, 96, 70, 110, 190);
    addNoise(f, 3, 13);
    Truth truth(480, 320);
    truth.disc(180, 160, 48);
    SegOptions o;
    o.model = SegMainModel::SaliencyNet;
    o.assist = SegAssist::GuidedFilter;
    o.findSimilar = true;
    SegResult r = segmentImage(f, PromptSet{}, o, &runner);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_TRUE(r.autoSegmented);
    EXPECT_TRUE(r.dlUsed);
    const double v = iou(to255(r.primaryMask()), truthFull(truth));
    std::printf("[dl] saliency auto IoU=%.3f instances=%zu elapsed=%dms\n", v, r.instances.size(), r.elapsedMs);
    EXPECT_GT(v, 0.70);
    EXPECT_GE(r.instances.size(), 2u);

    // 有提示：点蓝色矩形 → 选中蓝色矩形
    PromptSet ps;
    ps.points.push_back({70.0f, 68.0f, true});
    SegResult r2 = segmentImage(f, ps, o, &runner);
    ASSERT_TRUE(r2.ok) << r2.error;
    Truth blue(480, 320);
    blue.rect(36, 40, 106, 96);
    const double vb = iou(to255(r2.primaryMask()), truthFull(blue));
    std::printf("[dl] saliency prompted IoU=%.3f instances=%zu\n", vb, r2.instances.size());
    EXPECT_GT(vb, 0.75);
    EXPECT_FALSE(r2.autoSegmented);
}

TEST(SegClassicModels, RegionGrowAndWatershed) {
    Truth truth(480, 320);
    ImageFrame f = makeDiscScene(&truth);
    PromptSet ps;
    ps.points.push_back({90.0f, 90.0f, true});
    for (SegMainModel m : {SegMainModel::ClassicRegionGrow, SegMainModel::ClassicWatershed}) {
        SegOptions o;
        o.model = m;
        o.assist = SegAssist::GuidedFilter;
        o.findSimilar = true;
        SegResult r = segmentImage(f, ps, o);
        ASSERT_TRUE(r.ok) << mainModelId(m) << ": " << r.error;
        EXPECT_FALSE(r.dlUsed);
        const double v = iou(to255(r.primaryMask()), truthFull(truth));
        std::printf("[classic] %s IoU=%.3f instances=%zu elapsed=%dms\n", mainModelId(m).c_str(), v,
                    r.instances.size(), r.elapsedMs);
        EXPECT_GT(v, 0.80) << mainModelId(m);
        EXPECT_EQ(r.instances.size(), 3u) << mainModelId(m);
    }
    // 圆环图（带内孔）：两种传统方法都应保留内孔
    const int W = 400, H = 300;
    ImageFrame ring = baseFrame(W, H, 40, 44, 52);
    fillDisc(ring, 200, 150, 70, 204, 98, 62, 34);
    fillDisc(ring, 200, 150, 34, 66, 104, 184);
    addNoise(ring, 3, 5);
    Truth rt(W, H);
    rt.disc(200, 150, 70, 34);
    PromptSet rps;
    rps.points.push_back({200.0f, 92.0f, true});
    for (SegMainModel m : {SegMainModel::ClassicRegionGrow, SegMainModel::ClassicWatershed}) {
        SegOptions o;
        o.model = m;
        o.assist = SegAssist::GuidedFilter;
        o.findSimilar = false;
        SegResult r = segmentImage(ring, rps, o);
        ASSERT_TRUE(r.ok) << mainModelId(m) << ": " << r.error;
        const double v = iou(to255(r.primaryMask()), truthFull(rt));
        std::printf("[classic] %s ring IoU=%.3f elapsed=%dms\n", mainModelId(m).c_str(), v, r.elapsedMs);
        EXPECT_GT(v, 0.75) << mainModelId(m);
    }
}


TEST(SegSampleSmoke, RealSamplesRgbGrayDepth) {
    if (!segImageSupported()) GTEST_SKIP();
    setModelDirForTest();
    auto& runner = SegOnnxRunner::instance();
    const std::string root = PCDV_REPO_ROOT;
    ImageFrame rgb;
    std::string err;
    ASSERT_TRUE(readSegImage(root + "/samples/seg/panel_rgb.png", rgb, err)) << err;

    // 点提示：铜垫圈 (282,470) 环上 (282,441) → 6 个实例（1 主 + 5 相似）
    {
        PromptSet ps;
        ps.points.push_back({282.0f, 441.0f, true});
        SegOptions o = dlOpts(SegMainModel::PromptUnet, SegAssist::GraphCut);
        SegResult r = segmentImage(rgb, ps, o, &runner);
        ASSERT_TRUE(r.ok) << r.error;
        std::printf("[smoke] rgb point washer instances=%zu elapsed=%dms\n", r.instances.size(), r.elapsedMs);
        for (const auto& in : r.instances)
            std::printf("   #%d bbox=(%d,%d %dx%d) area=%d sim=%.2f\n", in.label, in.bx, in.by, in.bw, in.bh,
                        in.area, in.similarity);
        EXPECT_EQ(r.instances.size(), 6u);
        EXPECT_GE(r.instances[0].area, 4200);
    }
    // 套索提示（圆 16 边形，半径 54）围绕同一垫圈：与点提示面积/包围盒应一致
    {
        PromptRegion reg;
        reg.kind = RegionKind::Lasso;
        PromptSet ps;
        ps.region = reg;
        ps.region.polygon.clear();
        for (int i = 0; i < 16; ++i) {
            const double a = 2.0 * 3.14159265358979 * i / 16.0;
            ps.region.polygon.emplace_back(282.0f + 54.0f * static_cast<float>(std::cos(a)),
                                           470.0f + 54.0f * static_cast<float>(std::sin(a)));
        }
        for (SegAssist a : {SegAssist::None, SegAssist::GuidedFilter, SegAssist::Watershed, SegAssist::GraphCut}) {
            SegOptions o = dlOpts(SegMainModel::PromptUnet, a);
            SegResult r = segmentImage(rgb, ps, o, &runner);
            ASSERT_TRUE(r.ok) << assistId(a) << ": " << r.error;
            std::printf("[smoke] rgb lasso+%s: #1 bbox=(%d,%d %dx%d) area=%d instances=%zu\n", assistId(a).c_str(),
                        r.instances[0].bx, r.instances[0].by, r.instances[0].bw, r.instances[0].bh, r.instances[0].area,
                        r.instances.size());
        }
    }
    // 矩形提示：左侧蓝色六角螺栓 (58,302)-(132,378) 附近
    {
        PromptSet ps;
        ps.region.kind = RegionKind::Rect;
        ps.region.x = 44.0f;
        ps.region.y = 300.0f;
        ps.region.w = 96.0f;
        ps.region.h = 84.0f;
        for (SegAssist a : {SegAssist::None, SegAssist::GraphCut}) {
            SegOptions o = dlOpts(SegMainModel::PromptUnet, a);
            SegResult r = segmentImage(rgb, ps, o, &runner);
            ASSERT_TRUE(r.ok) << assistId(a) << ": " << r.error;
            std::printf("[smoke] rgb rect bolt+%s instances=%zu:/n", assistId(a).c_str(), r.instances.size());
            for (const auto& in : r.instances)
                std::printf("   #%d bbox=(%d,%d %dx%d) area=%d sim=%.2f\n", in.label, in.bx, in.by, in.bw, in.bh,
                            in.area, in.similarity);
        }
    }
    // 圆形提示：绿色 PCB
    {
        PromptSet ps;
        ps.region.kind = RegionKind::Circle;
        ps.region.cx = 505.0f;
        ps.region.cy = 464.0f;
        ps.region.r = 88.0f;
        SegOptions o = dlOpts(SegMainModel::PromptUnet, SegAssist::GraphCut);
        SegResult r = segmentImage(rgb, ps, o, &runner);
        ASSERT_TRUE(r.ok) << r.error;
        ASSERT_FALSE(r.instances.empty());
        std::printf("[smoke] rgb circle pcb: #1 bbox=(%d,%d %dx%d) area=%d instances=%zu\n", r.instances[0].bx,
                    r.instances[0].by, r.instances[0].bw, r.instances[0].bh, r.instances[0].area, r.instances.size());
        EXPECT_EQ(r.instances.size(), 1u);
        EXPECT_GT(r.instances[0].area, 7000);
    }
    // 灰度样例
    {
        ImageFrame gray;
        ASSERT_TRUE(readSegImage(root + "/samples/seg/panel_gray.png", gray, err)) << err;
        PromptSet ps;
        ps.points.push_back({150.0f, 124.0f, true});
        SegResult r = segmentImage(gray, ps, dlOpts(SegMainModel::PromptUnet, SegAssist::GraphCut), &runner);
        ASSERT_TRUE(r.ok) << r.error;
        std::printf("[smoke] gray point instances=%zu:/n", r.instances.size());
        for (const auto& in : r.instances)
            std::printf("   #%d bbox=(%d,%d %dx%d) area=%d sim=%.2f\n", in.label, in.bx, in.by, in.bw, in.bh,
                        in.area, in.similarity);
        EXPECT_EQ(r.instances.size(), 4u);
        EXPECT_FALSE(r.usedDepth);
    }
    // 深度+RGB 样例：近景橙块 (142,141) → 深度加权排除远景同色块
    {
        ImageFrame drgb;
        ASSERT_TRUE(readSegImage(root + "/samples/seg/parts_rgb.png", drgb, err)) << err;
        ASSERT_TRUE(drgb.hasDepth()) << "parts_rgb.png 应自动配对 parts_depth.png";
        PromptSet ps;
        ps.points.push_back({142.0f, 141.0f, true});
        SegOptions o = dlOpts(SegMainModel::PromptUnet, SegAssist::GraphCut);
        SegResult r = segmentImage(drgb, ps, o, &runner);
        ASSERT_TRUE(r.ok) << r.error;
        std::printf("[smoke] depth+rgb instances=%zu usedDepth=%d:/n", r.instances.size(), r.usedDepth ? 1 : 0);
        for (const auto& in : r.instances)
            std::printf("   #%d bbox=(%d,%d %dx%d) area=%d sim=%.2f depth=%.1f\n", in.label, in.bx, in.by, in.bw, in.bh,
                        in.area, in.similarity, in.meanDepth);
        EXPECT_TRUE(r.usedDepth);
        EXPECT_EQ(r.instances.size(), 3u);
        EXPECT_NEAR(r.instances[0].meanDepth, 300.0, 15.0);
    }
}



TEST(SegmentationExport, WritesMaskOverlayAndJson) {
    Truth truth(480, 320);
    ImageFrame f = makeDiscScene(&truth);
    PromptSet ps;
    ps.points.push_back({90.0f, 90.0f, true});
    SegOptions o;
    o.model = SegMainModel::ClassicGraphCut;
    o.findSimilar = true;
    const SegResult r = segmentImage(f, ps, o);
    ASSERT_TRUE(r.ok) << r.error;
    ASSERT_GE(r.instances.size(), 3u);
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "pcdv_seg_export_test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::string err;
    std::vector<std::string> written;
    ASSERT_TRUE(exportSegmentationPackage(r, f, dir.string(), err, &written)) << err;
    ASSERT_EQ(written.size(), 4u);
    for (const char* name : {"mask_primary.png", "mask_labels.png", "overlay.png", "result.json"}) {
        EXPECT_TRUE(std::filesystem::exists(dir / name)) << name;
        EXPECT_GT(std::filesystem::file_size(dir / name), 0u) << name;
    }
    std::ifstream jf(dir / "result.json");
    const std::string text((std::istreambuf_iterator<char>(jf)), std::istreambuf_iterator<char>());
    EXPECT_NE(text.find("\"schema\": \"pcdv.seg.result/1\""), std::string::npos);
    EXPECT_NE(text.find("\"engine\": \"classic:classic_graphcut\""), std::string::npos);
    EXPECT_NE(text.find("\"instances\""), std::string::npos);
    EXPECT_NE(text.find("mask_primary.png"), std::string::npos);

    // 单文件导出：主目标掩膜 / 标签图 / 叠加图
    std::string err2;
    // 仅校验函数在无结果时拒绝导出（错误路径）
    SegResult empty;
    EXPECT_FALSE(writeMaskPng(empty, 0, (dir / "bad.png").string(), err2));
    EXPECT_FALSE(err2.empty());
}


// ---------------- 开源 SOTA 分割模型（SlimSAM / MobileSAM / SAM 2.1 / DINOv3-Proto / PicoSAM3） ----------------

namespace {
bool sotaReady(const char* id) {
    std::string why;
    const bool ok = SegOnnxRunner::instance().available(id, &why);
    if (!ok) std::printf("[sota] %s 未就绪，跳过：%s\n", id, why.c_str());
    return ok;
}
}  // namespace

TEST(SegSotaModels, RegistryAndAvailability) {
    setModelDirForTest();
    auto& runner = SegOnnxRunner::instance();
    const auto models = runner.models();
    ASSERT_GE(models.size(), 8u);
    const auto findEntry = [&](const char* id) -> const SegModelEntry* {
        for (const auto& e : models)
            if (e.id == id) return &e;
        return nullptr;
    };
    const SegModelEntry* slim = findEntry("slimsam");
    ASSERT_NE(slim, nullptr);
    EXPECT_EQ(slim->kind, "sam1");
    EXPECT_EQ(slim->prep, "slimsam");
    EXPECT_FALSE(slim->decoderFile.empty());
    EXPECT_FALSE(slim->license.empty());
    EXPECT_FALSE(slim->origin.empty());
    const SegModelEntry* mob = findEntry("mobilesam");
    ASSERT_NE(mob, nullptr);
    EXPECT_EQ(mob->prep, "mobilesam");
    const SegModelEntry* s2 = findEntry("sam2_tiny");
    ASSERT_NE(s2, nullptr);
    EXPECT_EQ(s2->kind, "sam2");
    const SegModelEntry* dino = findEntry("dinov3_proto");
    ASSERT_NE(dino, nullptr);
    EXPECT_EQ(dino->kind, "dino_proto");
    EXPECT_EQ(dino->inputSize, 336);
    const SegModelEntry* pico = findEntry("picosam3");
    ASSERT_NE(pico, nullptr);
    EXPECT_EQ(pico->kind, "pico");
    EXPECT_EQ(pico->inputSize, 96);
    EXPECT_FALSE(pico->license.empty());
    EXPECT_FALSE(pico->origin.empty());
    // 入库的三个小权重（SlimSAM / DINOv3 / PicoSAM3）必须可就绪；大权重仅提示不失败
    std::string why;
    EXPECT_TRUE(runner.filesReady("slimsam", &why)) << why;
    EXPECT_TRUE(runner.filesReady("dinov3_proto", &why)) << why;
    EXPECT_TRUE(runner.filesReady("picosam3", &why)) << why;
    EXPECT_TRUE(runner.available("picosam3", &why)) << why;
    // 旧模型仍按注册表顺序在前
    EXPECT_EQ(models[0].id, "prompt_unet");
    EXPECT_EQ(models[1].id, "prompt_aspp");
    EXPECT_EQ(models[2].id, "saliency_net");
}

TEST(SegSotaModels, SlimSamPointAndRegion) {
    setModelDirForTest();
    if (!sotaReady("slimsam")) GTEST_SKIP();
    auto& runner = SegOnnxRunner::instance();
    Truth truth(480, 320);
    ImageFrame f = makeDiscScene(&truth);
    // 单点提示
    {
        PromptSet ps;
        ps.points.push_back({90.0f, 90.0f, true});
        SegOptions o;
        o.model = SegMainModel::SlimSam;
        o.assist = SegAssist::None;
        o.findSimilar = true;
        SegResult r = segmentImage(f, ps, o, &runner);
        ASSERT_TRUE(r.ok) << r.error;
        EXPECT_TRUE(r.dlUsed);
        EXPECT_EQ(r.engine, "dl:slimsam");
        const double v = iou(to255(r.primaryMask()), truthFull(truth));
        std::printf("[sota] slimsam point IoU=%.3f instances=%zu elapsed=%dms\n", v, r.instances.size(), r.elapsedMs);
        EXPECT_GT(v, 0.80);
        EXPECT_GE(r.instances.size(), 2u);
    }
    // 同一图像换提示（嵌入缓存路径）：矩形提示框选绿色矩形
    {
        PromptSet ps;
        ps.region.kind = RegionKind::Rect;
        ps.region.x = 300.0f; ps.region.y = 210.0f; ps.region.w = 92.0f; ps.region.h = 58.0f;
        SegOptions o;
        o.model = SegMainModel::SlimSam;
        o.assist = SegAssist::None;
        o.findSimilar = false;
        SegResult r = segmentImage(f, ps, o, &runner);
        ASSERT_TRUE(r.ok) << r.error;
        Truth rect(480, 320);
        rect.rect(300, 210, 392, 268);
        const double v = iou(to255(r.primaryMask()), truthFull(rect));
        std::printf("[sota] slimsam rect IoU=%.3f area=%d elapsed=%dms\n", v, r.instances.empty() ? -1 : r.instances[0].area,
                    r.elapsedMs);
        EXPECT_GT(v, 0.70);
    }
}

TEST(SegSotaModels, MobileSamPoint) {
    setModelDirForTest();
    if (!sotaReady("mobilesam")) GTEST_SKIP();
    auto& runner = SegOnnxRunner::instance();
    Truth truth(480, 320);
    ImageFrame f = makeDiscScene(&truth);
    PromptSet ps;
    ps.points.push_back({90.0f, 90.0f, true});
    SegOptions o;
    o.model = SegMainModel::MobileSam;
    o.assist = SegAssist::None;
    o.findSimilar = true;
    SegResult r = segmentImage(f, ps, o, &runner);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_TRUE(r.dlUsed);
    EXPECT_EQ(r.engine, "dl:mobilesam");
    const double v = iou(to255(r.primaryMask()), truthFull(truth));
    std::printf("[sota] mobilesam point IoU=%.3f instances=%zu elapsed=%dms\n", v, r.instances.size(), r.elapsedMs);
    EXPECT_GT(v, 0.80);
    EXPECT_GE(r.instances.size(), 2u);
}

TEST(SegSotaModels, Sam2PointAndRegion) {
    setModelDirForTest();
    if (!sotaReady("sam2_tiny")) GTEST_SKIP();
    auto& runner = SegOnnxRunner::instance();
    Truth truth(480, 320);
    ImageFrame f = makeDiscScene(&truth);
    {
        PromptSet ps;
        ps.points.push_back({90.0f, 90.0f, true});
        SegOptions o;
        o.model = SegMainModel::Sam2Tiny;
        o.assist = SegAssist::None;
        o.findSimilar = true;
        SegResult r = segmentImage(f, ps, o, &runner);
        ASSERT_TRUE(r.ok) << r.error;
        EXPECT_TRUE(r.dlUsed);
        EXPECT_EQ(r.engine, "dl:sam2_tiny");
        const double v = iou(to255(r.primaryMask()), truthFull(truth));
        std::printf("[sota] sam2 point IoU=%.3f instances=%zu elapsed=%dms\n", v, r.instances.size(), r.elapsedMs);
        EXPECT_GT(v, 0.80);
        EXPECT_GE(r.instances.size(), 2u);
    }
    // 矩形提示（走 input_boxes + 内点）
    {
        PromptSet ps;
        ps.region.kind = RegionKind::Rect;
        ps.region.x = 300.0f; ps.region.y = 210.0f; ps.region.w = 92.0f; ps.region.h = 58.0f;
        SegOptions o;
        o.model = SegMainModel::Sam2Tiny;
        o.assist = SegAssist::None;
        o.findSimilar = false;
        SegResult r = segmentImage(f, ps, o, &runner);
        ASSERT_TRUE(r.ok) << r.error;
        Truth rect(480, 320);
        rect.rect(300, 210, 392, 268);
        const double v = iou(to255(r.primaryMask()), truthFull(rect));
        std::printf("[sota] sam2 rect IoU=%.3f elapsed=%dms area=%d\n", v, r.elapsedMs,
                    r.instances.empty() ? -1 : r.instances[0].area);
        EXPECT_GT(v, 0.75);
    }
}

TEST(SegSotaModels, DinoV3ProtoPointAndRegion) {
    setModelDirForTest();
    if (!sotaReady("dinov3_proto")) GTEST_SKIP();
    auto& runner = SegOnnxRunner::instance();
    Truth truth(480, 320);
    ImageFrame f = makeDiscScene(&truth);
    {
        PromptSet ps;
        ps.points.push_back({90.0f, 90.0f, true});
        SegOptions o;
        o.model = SegMainModel::DinoV3Proto;
        o.assist = SegAssist::GraphCut;
        o.findSimilar = true;
        SegResult r = segmentImage(f, ps, o, &runner);
        ASSERT_TRUE(r.ok) << r.error;
        EXPECT_TRUE(r.dlUsed);
        EXPECT_EQ(r.engine, "dl:dinov3_proto");
        const double v = iou(to255(r.primaryMask()), truthFull(truth));
        std::printf("[sota] dinov3 point+graphcut IoU=%.3f instances=%zu elapsed=%dms\n", v, r.instances.size(),
                    r.elapsedMs);
        EXPECT_GT(v, 0.70);
        EXPECT_GE(r.instances.size(), 2u);
    }
    // 无提示：DINOv3-Proto 应明确报错（非自动分割模型）
    {
        PromptSet ps;
        SegOptions o;
        o.model = SegMainModel::DinoV3Proto;
        SegResult r = segmentImage(f, ps, o, &runner);
        EXPECT_FALSE(r.ok);
        EXPECT_NE(r.error.find("提示"), std::string::npos);
    }
    // 正点 + 负点：负点落在蓝圆盘，不应把蓝圆盘并进主目标
    {
        PromptSet ps;
        ps.points.push_back({90.0f, 90.0f, true});
        ps.points.push_back({110.0f, 230.0f, false});
        SegOptions o;
        o.model = SegMainModel::DinoV3Proto;
        o.assist = SegAssist::GraphCut;
        o.findSimilar = false;
        SegResult r = segmentImage(f, ps, o, &runner);
        ASSERT_TRUE(r.ok) << r.error;
        const double v = iou(to255(r.primaryMask()), truthFull(truth));
        std::printf("[sota] dinov3 point+neg IoU=%.3f elapsed=%dms\n", v, r.elapsedMs);
        EXPECT_GT(v, 0.70);
        // 蓝圆盘中心不应在主目标掩膜内
        const auto& mask = r.labelMap;
        EXPECT_EQ(static_cast<int>(mask[230 * 480 + 110]), 0) << "负点所在蓝圆盘被并入主目标";
    }
    // 区域提示（矩形框 S 绿色矩形）
    {
        PromptSet ps;
        ps.region.kind = RegionKind::Rect;
        ps.region.x = 300.0f; ps.region.y = 210.0f; ps.region.w = 92.0f; ps.region.h = 58.0f;
        SegOptions o;
        o.model = SegMainModel::DinoV3Proto;
        o.assist = SegAssist::GraphCut;
        o.findSimilar = false;
        SegResult r = segmentImage(f, ps, o, &runner);
        ASSERT_TRUE(r.ok) << r.error;
        Truth rect(480, 320);
        rect.rect(300, 210, 392, 268);
        const double v = iou(to255(r.primaryMask()), truthFull(rect));
        std::printf("[sota] dinov3 rect+graphcut IoU=%.3f elapsed=%dms\n", v, r.elapsedMs);
        EXPECT_GT(v, 0.60);
    }
}

TEST(SegSotaModels, PicoSam3BoxAndPoint) {
    setModelDirForTest();
    if (!sotaReady("picosam3")) GTEST_SKIP();
    auto& runner = SegOnnxRunner::instance();
    Truth truth(480, 320);
    ImageFrame f = makeDiscScene(&truth);
    // 矩形框提示（框住红圆盘 (90,90) r=32）：上游协议 ROI 外扩 10% → 96×96 → 回填
    {
        PromptSet ps;
        ps.region.kind = RegionKind::Rect;
        ps.region.x = 58.0f; ps.region.y = 58.0f; ps.region.w = 64.0f; ps.region.h = 64.0f;
        SegOptions o;
        o.model = SegMainModel::PicoSam3;
        o.assist = SegAssist::None;
        o.findSimilar = false;
        SegResult r = segmentImage(f, ps, o, &runner);
        ASSERT_TRUE(r.ok) << r.error;
        EXPECT_TRUE(r.dlUsed);
        EXPECT_EQ(r.engine, "dl:picosam3");
        const double v = iou(to255(r.primaryMask()), truthFull(truth));
        std::printf("[sota] picosam3 rect IoU=%.3f elapsed=%dms area=%d\n", v, r.elapsedMs,
                    r.instances.empty() ? -1 : r.instances[0].area);
        EXPECT_GT(v, 0.90);
        EXPECT_LT(r.elapsedMs, 200);  // 超轻模型：单框应为毫秒级
    }
    // 单点提示（点 → 0.2×短边首框 + 第二遍自收敛近似）→ 相似红圆盘
    {
        PromptSet ps;
        ps.points.push_back({90.0f, 90.0f, true});
        SegOptions o;
        o.model = SegMainModel::PicoSam3;
        o.assist = SegAssist::None;
        o.findSimilar = true;
        SegResult r = segmentImage(f, ps, o, &runner);
        ASSERT_TRUE(r.ok) << r.error;
        EXPECT_TRUE(r.dlUsed);
        EXPECT_EQ(r.engine, "dl:picosam3");
        const double v = iou(to255(r.primaryMask()), truthFull(truth));
        std::printf("[sota] picosam3 point IoU=%.3f instances=%zu elapsed=%dms\n", v, r.instances.size(),
                    r.elapsedMs);
        EXPECT_GT(v, 0.80);
        EXPECT_GE(r.instances.size(), 2u);
    }
    // 圆形提示 → 取包围盒（(90,90) r=32）
    {
        PromptSet ps;
        ps.region.kind = RegionKind::Circle;
        ps.region.cx = 90.0f; ps.region.cy = 90.0f; ps.region.r = 32.0f;
        SegOptions o;
        o.model = SegMainModel::PicoSam3;
        o.assist = SegAssist::None;
        o.findSimilar = false;
        SegResult r = segmentImage(f, ps, o, &runner);
        ASSERT_TRUE(r.ok) << r.error;
        const double v = iou(to255(r.primaryMask()), truthFull(truth));
        std::printf("[sota] picosam3 circle IoU=%.3f elapsed=%dms\n", v, r.elapsedMs);
        EXPECT_GT(v, 0.85);
    }
    // 无提示：明确报错（非自动分割模型）
    {
        PromptSet ps;
        SegOptions o;
        o.model = SegMainModel::PicoSam3;
        SegResult r = segmentImage(f, ps, o, &runner);
        EXPECT_FALSE(r.ok);
        EXPECT_NE(r.error.find("提示"), std::string::npos);
    }
    // 只有负点：不做无意义的 ROI，明确拒绝
    {
        PromptSet ps;
        ps.points.push_back({110.0f, 230.0f, false});
        SegOptions o;
        o.model = SegMainModel::PicoSam3;
        SegResult r = segmentImage(f, ps, o, &runner);
        EXPECT_FALSE(r.ok);
        EXPECT_NE(r.error.find("提示"), std::string::npos);
    }
}
