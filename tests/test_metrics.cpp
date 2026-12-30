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

TEST(Metrics, RegisterNullEstimateWithGtDoesNotCrash) {
    // 审计 P0 回归：T == nullptr 且 Tgt != nullptr 时曾把 nullptr 传入 toMat 崩溃。
    // 正确行为：RMSE/overlap 用单位阵占位继续算，RRE/RTE 不输出（无估计位姿可比较）。
    const float src[] = {0,0,0, 1,0,0};
    const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const auto r = pcdv::algo::computeRegisterMetrics(src, 2, src, 2, nullptr, identity, 0.1);
    const auto* rmse = find(r.entries, "rmse");
    const auto* ov = find(r.entries, "overlap");
    ASSERT_NE(rmse, nullptr);
    ASSERT_NE(ov, nullptr);
    EXPECT_NEAR(rmse->value, 0.0, 1e-5);
    EXPECT_NEAR(ov->value, 1.0, 1e-6);
    EXPECT_EQ(find(r.entries, "rre"), nullptr) << "无估计位姿时不应给 RRE";
    EXPECT_EQ(find(r.entries, "rte"), nullptr) << "无估计位姿时不应给 RTE";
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

TEST(Metrics, DefectBinaryInstanceAndPerClassWithGtCount) {
    // 8 点：0..3 为平面小凹坑簇 (c1)，4..5 为远处划痕簇 (c2)，6..7 为 OK。
    const float xyz[] = {0,0,0, 1,0,0, 0,1,0, 1,1,0,  10,0,0, 11,0,0,  20,0,0, 20,1,0};
    const uint8_t pred[] = {1,1,1,1, 2,2, 0,0};
    const uint8_t gt[]   = {1,1,1,0, 2,2, 0,0};
    const float scores[] = {0.9f,0.9f,0.8f,0.3f, 0.7f,0.6f, 0.1f,0.1f};
    const auto r = pcdv::algo::computeDefectMetrics(pred, gt, scores, 8, 6, 8, xyz, xyz);
    ASSERT_TRUE(r.hasGt);
    // 二值：tp=5, fp=1, fn=0 → P=5/6, R=1, F1=10/11, IoU=5/6
    const auto* p = find(r.entries, "precision");
    const auto* rc = find(r.entries, "recall");
    const auto* f1 = find(r.entries, "f1");
    const auto* iou = find(r.entries, "iou");
    ASSERT_NE(p, nullptr); ASSERT_NE(rc, nullptr); ASSERT_NE(f1, nullptr); ASSERT_NE(iou, nullptr);
    EXPECT_NEAR(p->value, 5.0 / 6.0, 1e-6);
    EXPECT_NEAR(rc->value, 1.0, 1e-6);
    EXPECT_NEAR(f1->value, 10.0 / 11.0, 1e-6);
    EXPECT_NEAR(iou->value, 5.0 / 6.0, 1e-6);
    EXPECT_TRUE(p->hasThreshold); EXPECT_TRUE(p->hasPass);
    // 每类：GT 只含 c1/c2 → 仅输出 recall_c1/recall_c2，不输出 recall_c3
    const auto* rc1 = find(r.entries, "recall_c1");
    const auto* rc2 = find(r.entries, "recall_c2");
    ASSERT_NE(rc1, nullptr); ASSERT_NE(rc2, nullptr);
    EXPECT_NEAR(rc1->value, 1.0, 1e-6);
    EXPECT_NEAR(rc2->value, 1.0, 1e-6);
    EXPECT_EQ(find(r.entries, "recall_c3"), nullptr) << "GT 无此类不应输出低召回误报";
    // 实例级：GT 两簇，预测两簇；小簇 IoU=3/4、划痕 1.0 → 平均 0.875，实例召回 1.0
    const auto* iiou = find(r.entries, "instance_iou");
    const auto* irec = find(r.entries, "instance_recall");
    const auto* gti = find(r.entries, "gt_instances");
    ASSERT_NE(iiou, nullptr); ASSERT_NE(irec, nullptr); ASSERT_NE(gti, nullptr);
    EXPECT_NEAR(iiou->value, 0.875, 1e-6);
    EXPECT_NEAR(irec->value, 1.0, 1e-6);
    EXPECT_NEAR(gti->value, 2.0, 1e-6);
    const auto* auc = find(r.entries, "auc");
    ASSERT_NE(auc, nullptr);
    EXPECT_NEAR(auc->value, 1.0, 1e-6);

    // gtCount 与 pred 点数不一致 → 不启用 GT 指标
    const auto bad = pcdv::algo::computeDefectMetrics(pred, gt, nullptr, 8, 6, 5);
    EXPECT_FALSE(bad.hasGt);
    EXPECT_EQ(find(bad.entries, "precision"), nullptr);
}

TEST(Metrics, DenoiseOutlierGtPrecisionRecallAndCleanChamfer) {
    const float in[]  = {0,0,0, 1,0,0, 0,1,0, 100,0,0};
    const float out[] = {0,0,0, 1,0,0, 0,1,0};
    const uint8_t gtLabels[] = {0,0,0,1};  // 第 3 点为离群/噪声
    const auto r = pcdv::algo::computeDenoiseMetrics(out, 3, in, 4, 4, in, 4, gtLabels);
    ASSERT_TRUE(r.hasGt);
    ASSERT_TRUE(r.hasOutlierGt);
    const auto* op = find(r.entries, "outlier_precision");
    const auto* orc = find(r.entries, "outlier_recall");
    const auto* of1 = find(r.entries, "outlier_f1");
    ASSERT_NE(op, nullptr); ASSERT_NE(orc, nullptr); ASSERT_NE(of1, nullptr);
    EXPECT_NEAR(op->value, 1.0, 1e-6);
    EXPECT_NEAR(orc->value, 1.0, 1e-6);
    EXPECT_NEAR(of1->value, 1.0, 1e-6);
    // 干净 GT 子集 = 前 3 点，输出与之一致 → Chamfer 0
    const auto* ch = find(r.entries, "chamfer");
    ASSERT_NE(ch, nullptr);
    EXPECT_NEAR(ch->value, 0.0, 1e-5);
    const auto* ratio = find(r.entries, "point_ratio");
    ASSERT_NE(ratio, nullptr);
    EXPECT_NEAR(ratio->value, 0.75, 1e-6);

    // 未去除离群点 → 召回为 0
    const float outKeep[] = {0,0,0, 1,0,0, 0,1,0, 100,0,0};
    const auto r2 = pcdv::algo::computeDenoiseMetrics(outKeep, 4, in, 4, 4, in, 4, gtLabels);
    const auto* orc2 = find(r2.entries, "outlier_recall");
    ASSERT_NE(orc2, nullptr);
    EXPECT_NEAR(orc2->value, 0.0, 1e-6);

    // 无 GT 标签 → 不输出离群指标
    const auto r3 = pcdv::algo::computeDenoiseMetrics(out, 3, in, 4, 4);
    EXPECT_FALSE(r3.hasOutlierGt);
    EXPECT_EQ(find(r3.entries, "outlier_precision"), nullptr);
}
