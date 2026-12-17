#pragma once

/**
 * Se3.h — SE(3) 小工具：指数映射 / 对数映射 / 刚体求逆 / 旋转正交化。
 * 移植自 TubeInspectSimu PointCloud/Se3.h（namespace pc → pcdv，实现不变）。
 *
 * 为什么单独一个头：ICP 的 Gauss-Newton、位姿图的 LM 都按 ξ = [ω; v] ∈ se(3)
 * 做增量，指数映射的左右雅可比写错一个系数，收敛速度就会从二次掉到线性，
 * 而且外行看不出来（照样能收敛，只是慢十倍）。集中在这里，单点验证。
 *
 * 约定：ξ 前三维是旋转（轴 × 角，弧度），后三维是平移。指数映射用
 * **左乘**形式 T ← exp(ξ) · T，雅可比也按左乘写（J = [-[Rp+t]× , I]）。
 *
 * 平台约定（§11.4）：对外（契约/UI）一律 4x4 行主序，目标 = source × T。
 */

#include <Eigen/Core>
#include <Eigen/Geometry>
#include <Eigen/SVD>

#include <algorithm>
#include <cmath>

namespace pcdv {

using Mat4f = Eigen::Matrix4f;
using Mat4d = Eigen::Matrix4d;
using Vec6f = Eigen::Matrix<float, 6, 1>;
using Vec6d = Eigen::Matrix<double, 6, 1>;

/** 反对称矩阵：skew(a) · b == a × b。 */
inline Eigen::Matrix3f skew(const Eigen::Vector3f& v) {
    Eigen::Matrix3f m;
    m << 0.0f, -v.z(), v.y(), v.z(), 0.0f, -v.x(), -v.y(), v.x(), 0.0f;
    return m;
}

inline Eigen::Matrix3d skewd(const Eigen::Vector3d& v) {
    Eigen::Matrix3d m;
    m << 0.0, -v.z(), v.y(), v.z(), 0.0, -v.x(), -v.y(), v.x(), 0.0;
    return m;
}

/**
 * SO(3) 指数映射 + se(3) 左雅可比 V（float）。
 *
 *   R = exp([w]×)
 *   V = I + (1-cosθ)/θ · K + (θ-sinθ)/θ · K²,  K = [w/θ]×
 *
 * 供指数映射与对数映射共用同一份实现：对数映射里直接对 V 求逆即可得到
 * v = V⁻¹ t，不必再手写闭式逆（那套公式少一个 1/θ² 就会静默失准）。
 */
inline void so3ExpAndV(const Eigen::Vector3f& w, Eigen::Matrix3f& R, Eigen::Matrix3f& V) {
    const float th = w.norm();
    R = Eigen::Matrix3f::Identity();
    V = Eigen::Matrix3f::Identity();
    if (th < 1.0e-7f) {
        /* 小角度用级数：sinθ/θ 直接算会丢精度 */
        const Eigen::Matrix3f K = skew(w);
        R += K;
        V += 0.5f * K;
        return;
    }
    const Eigen::Matrix3f K = skew(w / th);
    const float s = std::sin(th);
    const float c = std::cos(th);
    R += s * K + (1.0f - c) * K * K;
    V += ((1.0f - c) / th) * K + ((th - s) / th) * K * K;
}

inline void so3ExpAndVD(const Eigen::Vector3d& w, Eigen::Matrix3d& R, Eigen::Matrix3d& V) {
    const double th = w.norm();
    R = Eigen::Matrix3d::Identity();
    V = Eigen::Matrix3d::Identity();
    if (th < 1.0e-9) {
        const Eigen::Matrix3d K = skewd(w);
        R += K;
        V += 0.5 * K;
        return;
    }
    const Eigen::Matrix3d K = skewd(w / th);
    const double s = std::sin(th);
    const double c = std::cos(th);
    R += s * K + (1.0 - c) * K * K;
    V += ((1.0 - c) / th) * K + ((th - s) / th) * K * K;
}

/** 指数映射（float 版，逐点配准用）。 */
inline Mat4f se3Exp(const Vec6f& xi) {
    Eigen::Matrix3f R, V;
    so3ExpAndV(xi.head<3>(), R, V);
    Mat4f T = Mat4f::Identity();
    T.block<3, 3>(0, 0) = R;
    T.block<3, 1>(0, 3) = V * xi.tail<3>();
    return T;
}

/** 指数映射（double 版）。 */
inline Mat4d se3ExpD(const Vec6d& xi) {
    Eigen::Matrix3d R, V;
    so3ExpAndVD(xi.head<3>(), R, V);
    Mat4d T = Mat4d::Identity();
    T.block<3, 3>(0, 0) = R;
    T.block<3, 1>(0, 3) = V * xi.tail<3>();
    return T;
}

/** 旋转矩阵 → 旋转向量（含 ±π 附近的特殊处理）。 */
inline Eigen::Vector3f so3Log(const Eigen::Matrix3f& R) {
    const float cosTh = std::clamp((R.trace() - 1.0f) * 0.5f, -1.0f, 1.0f);
    const float th = std::acos(cosTh);
    Eigen::Vector3f w;
    if (th < 1.0e-6f) {
        w = 0.5f * Eigen::Vector3f(R(2, 1) - R(1, 2), R(0, 2) - R(2, 0), R(1, 0) - R(0, 1));
    } else if (th > 3.14159265f - 1.0e-4f) {
        /* 接近 ±π：R - Rᵀ 退化，改用最大对角元所在列重构轴。 */
        Eigen::Vector3f axis;
        const int i = (R(0, 0) > R(1, 1)) ? ((R(0, 0) > R(2, 2)) ? 0 : 2)
                                          : ((R(1, 1) > R(2, 2)) ? 1 : 2);
        axis = R.col(i);
        axis(i) += 1.0f;
        if (axis.squaredNorm() < 1.0e-12f) return Eigen::Vector3f(0.0f, 0.0f, 0.0f);
        axis.normalize();
        w = axis * th;
    } else {
        w = (th / (2.0f * std::sin(th))) *
            Eigen::Vector3f(R(2, 1) - R(1, 2), R(0, 2) - R(2, 0), R(1, 0) - R(0, 1));
    }
    return w;
}

inline Eigen::Vector3d so3LogD(const Eigen::Matrix3d& R) {
    const double cosTh = std::clamp((R.trace() - 1.0) * 0.5, -1.0, 1.0);
    const double th = std::acos(cosTh);
    Eigen::Vector3d w;
    if (th < 1.0e-8) {
        w = 0.5 * Eigen::Vector3d(R(2, 1) - R(1, 2), R(0, 2) - R(2, 0), R(1, 0) - R(0, 1));
    } else if (th > 3.14159265358979 - 1.0e-6) {
        Eigen::Vector3d axis;
        const int i = (R(0, 0) > R(1, 1)) ? ((R(0, 0) > R(2, 2)) ? 0 : 2)
                                          : ((R(1, 1) > R(2, 2)) ? 1 : 2);
        axis = R.col(i);
        axis(i) += 1.0;
        if (axis.squaredNorm() < 1.0e-18) return Eigen::Vector3d(0.0, 0.0, 0.0);
        axis.normalize();
        w = axis * th;
    } else {
        w = (th / (2.0 * std::sin(th))) * Eigen::Vector3d(R(2, 1) - R(1, 2), R(0, 2) - R(2, 0),
                                                          R(1, 0) - R(0, 1));
    }
    return w;
}

/** 对数映射（float 版）。用 V 的数值逆，保证与 se3Exp 严格互逆。 */
inline Vec6f se3Log(const Mat4f& T) {
    const Eigen::Vector3f w = so3Log(T.block<3, 3>(0, 0));
    Eigen::Matrix3f R, V;
    so3ExpAndV(w, R, V);
    Vec6f xi;
    xi.head<3>() = w;
    xi.tail<3>() = V.inverse() * T.block<3, 1>(0, 3);
    return xi;
}

/** 对数映射（double 版）。 */
inline Vec6d se3LogD(const Mat4d& T) {
    const Eigen::Vector3d w = so3LogD(T.block<3, 3>(0, 0));
    Eigen::Matrix3d R, V;
    so3ExpAndVD(w, R, V);
    Vec6d xi;
    xi.head<3>() = w;
    xi.tail<3>() = V.inverse() * T.block<3, 1>(0, 3);
    return xi;
}

/** 刚体逆：[R|t]⁻¹ = [Rᵀ | -Rᵀt]。 */
inline Mat4f rigidInverse(const Mat4f& T) {
    Mat4f out = Mat4f::Identity();
    const Eigen::Matrix3f Rt = T.block<3, 3>(0, 0).transpose();
    out.block<3, 3>(0, 0) = Rt;
    out.block<3, 1>(0, 3) = -Rt * T.block<3, 1>(0, 3);
    return out;
}

inline Mat4d rigidInverseD(const Mat4d& T) {
    Mat4d out = Mat4d::Identity();
    const Eigen::Matrix3d Rt = T.block<3, 3>(0, 0).transpose();
    out.block<3, 3>(0, 0) = Rt;
    out.block<3, 1>(0, 3) = -Rt * T.block<3, 1>(0, 3);
    return out;
}

/**
 * 把旋转块重新正交化（SVD 取最近的旋转矩阵）。
 * ICP 迭代几百次后 R 会累积出 μ 级的非正交误差，每次迭代后洗一次最省心。
 */
inline void orthonormalize(Mat4f& T) {
    Eigen::JacobiSVD<Eigen::Matrix3f> svd(T.block<3, 3>(0, 0),
                                          Eigen::ComputeFullU | Eigen::ComputeFullV);
    Eigen::Matrix3f R = svd.matrixU() * svd.matrixV().transpose();
    if (R.determinant() < 0.0f) {
        Eigen::Matrix3f V = svd.matrixV();
        V.col(2) *= -1.0f;
        R = svd.matrixU() * V.transpose();
    }
    T.block<3, 3>(0, 0) = R;
    T.row(3) = Eigen::Vector4f(0.0f, 0.0f, 0.0f, 1.0f);
}

/** 绕任意轴旋转：轴过 origin，方向 dir（内部归一化），角度 rad。 */
inline Mat4f rotationAboutAxis(const Eigen::Vector3f& origin, const Eigen::Vector3f& dir, float rad) {
    const Eigen::Vector3f a = dir.normalized();
    const Eigen::AngleAxisf aa(rad, a);
    Mat4f T = Mat4f::Identity();
    T.block<3, 3>(0, 0) = aa.toRotationMatrix();
    T.block<3, 1>(0, 3) = origin - aa.toRotationMatrix() * origin;
    return T;
}

/** 旋转误差（度）：R_est 与 R_gt 的相对旋转角。配准指标 rotation_error 口径（§5.2）。 */
inline double rotationErrorDeg(const Mat4f& T_est, const Mat4f& T_gt) {
    const Eigen::Matrix3f Rrel = T_gt.block<3, 3>(0, 0).transpose() * T_est.block<3, 3>(0, 0);
    // 先投影回 SO(3) 再取对数：矩阵若有数值漂移/非正交，trace 可能越界被 clamp 成 1，
    // 于是落进"小角度"分支用 (R-Rᵀ)/2 线性化，算出 5497° 这种 >360° 的假值。
    // 投影后 Rrel 严格正交，误差天然落在 [0°, 180°]。
    Eigen::JacobiSVD<Eigen::Matrix3f> svd(Rrel, Eigen::ComputeFullU | Eigen::ComputeFullV);
    Eigen::Matrix3f R = svd.matrixU() * svd.matrixV().transpose();
    if (R.determinant() < 0.0f) {
        Eigen::Matrix3f V = svd.matrixV();
        V.col(2) *= -1.0f;
        R = svd.matrixU() * V.transpose();
    }
    const Eigen::Vector3f w = so3Log(R);
    return w.norm() * 180.0 / EIGEN_PI;
}

/** 平移误差（mm）：|t_est - t_gt|。 */
inline double translationErrorMm(const Mat4f& T_est, const Mat4f& T_gt) {
    return (T_est.block<3, 1>(0, 3) - T_gt.block<3, 1>(0, 3)).norm();
}

}  // namespace pcdv
