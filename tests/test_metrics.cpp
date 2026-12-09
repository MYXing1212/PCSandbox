/**
 * test_metrics.cpp — 指标口径合成 GT 用例（Spec §12 验证 / AC-04/05/07）。
 * 直接调用三 DLL 同源的指标实现，验证：
 *   - 去噪 Chamfer/P2P：相同点云 → 0；偏移点云 → 正值；点数变化率
 *   - 配准 RMSE/RRE/RTE/overlap：单位阵对相同点云 → RMSE≈0/RRE=RTE=0/overlap=1
 *   - 缺陷 每类召回/误检 + AUROC：完美预测 → recall=1/AUROC=1
 */

#include <gtest/gtest.h>

#include "../algorithms/pcdv_denoise/DenoiseMetrics.h"
#include "../algorithms/pcdv_register/RegistrationMetrics.h"
#include "../algorithms/pcdv_defect/DefectMetrics.h"

#include <cmath>
#include <vector>

namespace {

const pcdv::algo::MetricEntry* find(const std::vector<pcdv::algo::MetricEntry>& v,
                                    const std::string& key) {
    for (const auto& m : v) if (m.key == key) return &m;
    return nullptr;
}

}  // namespace

TEST(Metrics, DenoiseIdenticalCloudsChamferZero) {
    const float cloud[] = {0,0,0, 1,0,0, 0,1,0, 1,1,0};
    const auto r = pcdv::algo::computeDenoiseMetrics(cloud, 4, cloud, 4, 4);
    const auto* c = find(r.entries, "chamfer");
    const auto* p = find(r.entries, "p2p_mse");
    ASSERT_NE(c, nullptr);
    ASSERT_NE(p, nullptr);
    EXPECT_NEAR(c->value, 0.0, 1e-5);
    EXPECT_NEAR(p->value, 0.0, 1e-5);
    const auto* ratio = find(r.entries, "point_ratio");
    ASSERT_NE(ratio, nullptr);
    EXPECT_NEAR(ratio->value, 1.0, 1e-6);
}

TEST(Metrics, DenoiseShiftedCloudChamferPositive) {
    const float clean[] = {0,0,0, 1,0,0, 0,1,0};
    const float denoised[] = {0.5f,0,0, 1.5f,0,0, 0.5f,1,0};
    const auto r = pcdv::algo::computeDenoiseMetrics(denoised, 3, clean, 3, 5);
    const auto* c = find(r.entries, "chamfer");
    ASSERT_NE(c, nullptr);
    EXPECT_GT(c->value, 0.0);
    const auto* ratio = find(r.entries, "point_ratio");
    ASSERT_NE(ratio, nullptr);
    EXPECT_NEAR(ratio->value, 3.0 / 5.0, 1e-6);
}

TEST(Metrics, RegisterIdentityGivesZeroErrorFullOverlap) {
    const float src[] = {0,0,0, 1,0,0, 2,0,0};
    const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const auto r = pcdv::algo::computeRegisterMetrics(src, 3, src, 3, identity, identity, 0.1);
    const auto* rmse = find(r.entries, "rmse");
    const auto* rre = find(r.entries, "rre");
    const auto* rte = find(r.entries, "rte");
    const auto* ov = find(r.entries, "overlap");
    ASSERT_NE(rmse, nullptr); ASSERT_NE(rre, nullptr);
    ASSERT_NE(rte, nullptr); ASSERT_NE(ov, nullptr);
    EXPECT_NEAR(rmse->value, 0.0, 1e-5);
    EXPECT_NEAR(rre->value, 0.0, 1e-4);
    EXPECT_NEAR(rte->value, 0.0, 1e-5);
    EXPECT_NEAR(ov->value, 1.0, 1e-6);
}

TEST(Metrics, RegisterTranslationIsDetected) {
    const float src[] = {0,0,0, 1,0,0};
    // T 沿 x 平移 10mm（行主序，平移在 m[3]/m[7]/m[11]）
    const float T[16] = {1,0,0,10, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const float tgt[] = {10,0,0, 11,0,0};
    const auto r = pcdv::algo::computeRegisterMetrics(src, 2, tgt, 2, T, nullptr, 0.1);
    const auto* rmse = find(r.entries, "rmse");
    ASSERT_NE(rmse, nullptr);
    EXPECT_NEAR(rmse->value, 0.0, 1e-5);  // 变换后与 tgt 完全重合
    EXPECT_EQ(find(r.entries, "rte"), nullptr) << "无 GT 时不应给 RTE";
}

TEST(Metrics, DefectPerfectPredictionRecallAndAucOne) {
    // 0=OK, 1=凹坑；6 点中 2 个缺陷
    const uint8_t pred[] = {0,0,1,0,1,0};
    const uint8_t gt[]   = {0,0,1,0,1,0};
    const float scores[] = {0.1f,0.2f,0.9f,0.1f,0.8f,0.2f};
    const auto r = pcdv::algo::computeDefectMetrics(pred, gt, scores, 6, 2);
    const auto* recall = find(r.entries, "recall_c1");
    const auto* auc = find(r.entries, "auc");
    ASSERT_NE(recall, nullptr);
    ASSERT_NE(auc, nullptr);
    EXPECT_NEAR(recall->value, 1.0, 1e-6);
    EXPECT_NEAR(auc->value, 1.0, 1e-6);
    const auto* fp = find(r.entries, "false_positive_c1");
    ASSERT_NE(fp, nullptr);
    EXPECT_NEAR(fp->value, 0.0, 1e-6);
}

TEST(Metrics, DefectMissedDefectLowersRecall) {
    const uint8_t pred[] = {0,0,0,0,1,0};  // 漏掉一个缺陷
    const uint8_t gt[]   = {0,0,1,0,1,0};
    const auto r = pcdv::algo::computeDefectMetrics(pred, gt, nullptr, 6, 2);
    const auto* recall = find(r.entries, "recall_c1");
    ASSERT_NE(recall, nullptr);
    EXPECT_NEAR(recall->value, 0.5, 1e-6);
    EXPECT_EQ(find(r.entries, "auc"), nullptr) << "无 scores 时不应给 AUROC";
}
