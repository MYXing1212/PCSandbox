#pragma once

/**
 * PrimitiveFit.h — 几何基元拟合（RANSAC 平面 + 法向引导 3 点圆柱/圆孔 RANSAC + Kasa 最小二乘球）。
 * 共享给 pcdv_measure（measure.primitive-seg）与 pcdv_defect（defect.surface-residual）。
 * 纯 CPU、Qt-free；进度/取消经回调注入，不依赖 DLL 请求结构。
 */

#include <Eigen/Core>

#include <cstdint>
#include <functional>
#include <vector>

namespace pcdv::algo {

struct PrimitiveFitOptions {
    int maxPlanes = 3;
    int maxCylinders = 0;              // 0 = 不做圆柱/圆孔拟合
    int maxSpheres = 1;
    double distanceThreshold = 0.05;   // 内点距离阈值（mm）
    int minInliers = 50;
    int iterations = 200;
    int normalK = 16;                  // 圆柱假设使用的 PCA 法向 kNN 点数
    double minRadius = 0.2;            // 圆柱/球半径下限
    double maxRadius = 1e5;
};

struct PlaneModel {
    Eigen::Vector3f n = Eigen::Vector3f::Zero();  // 单位法向
    float d = 0.0f;                               // n·p = d
};

struct SphereModel {
    Eigen::Vector3f c = Eigen::Vector3f::Zero();
    float radius = 0.0f;
};

struct CylinderModel {
    Eigen::Vector3f axis = Eigen::Vector3f::UnitZ();  // 单位轴向
    Eigen::Vector3f center = Eigen::Vector3f::Zero(); // 轴线上距原点最近的点
    float radius = 0.0f;
    int inliers = 0;
    bool hole = false;  // 孔/内孔特征：无实体点落在柱内且外部材料周向包围（≥70% 扇区）
};

struct PrimitiveFitResult {
    std::vector<PlaneModel> planes;
    bool hasSphere = false;
    SphereModel sphere;
    std::vector<CylinderModel> cylinders;
    // 标签约定：0=未归属；1..P=平面；P+1=球面（若有）；其后依次为圆柱面。
    std::vector<uint8_t> labels;
    std::vector<float> residual;  // 点到所属基元的无符号距离（未归属=0）
    int planeCount() const { return static_cast<int>(planes.size()); }
    int cylinderLabelBase() const {
        return static_cast<int>(planes.size()) + 1 + (hasSphere ? 1 : 0);
    }
};

using FitProgressFn = std::function<void(double fraction, const char* stage)>;
using FitCancelFn = std::function<bool()>;

/** 全点 PCA 法向（kNN 协方差最小特征向量，符号未定向，按 |n|=1）。 */
std::vector<Eigen::Vector3f> estimatePcaNormals(const std::vector<Eigen::Vector3f>& pts,
                                                int k = 16);

/** 顺序拟合：平面 → 圆柱/圆孔 → 球面；标签与残差写入结果。 */
PrimitiveFitResult fitPrimitives(const std::vector<Eigen::Vector3f>& pts,
                                 const PrimitiveFitOptions& opts,
                                 const FitProgressFn& progress = {},
                                 const FitCancelFn& cancelled = {});

}  // namespace pcdv::algo
