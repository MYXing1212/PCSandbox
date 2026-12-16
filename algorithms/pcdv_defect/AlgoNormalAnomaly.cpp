/** AlgoNormalAnomaly.cpp — 局部 PCA 法向 + 邻域一致性偏差，分块轮询 cancel。 */

#include "AlgoNormalAnomaly.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"
#include "../../common/KdTree.h"

#include <Eigen/Core>
#include <Eigen/Eigenvalues>

#include <cmath>
#include <vector>

namespace pcdv::algo {

PcdvStatus runNormalAnomaly(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                            double threshold, uint64_t chunkPoints) {
    const uint64_t n = req->input.count;
    std::vector<Eigen::Vector3f> pts;
    pts.reserve(static_cast<size_t>(n));
    for (uint64_t i = 0; i < n; ++i)
        pts.emplace_back(req->input.xyz[3 * i], req->input.xyz[3 * i + 1], req->input.xyz[3 * i + 2]);
    KdTree tree;
    tree.build(&pts);

    if (!allocLabels(out, n) || !allocScalar(out, n) || !allocXyz(out, n))
        return PCDV_ERR_EXEC_FAILED;
    for (uint64_t i = 0; i < 3 * n; ++i) out.out_xyz[i] = req->input.xyz[i];
    std::vector<int> idx;
    const int k = 16;

    for (uint64_t i = 0; i < n; ++i) {
        if ((i % chunkPoints) == 0) {
            if (cancelled(req)) return PCDV_ERR_ABORTED;
            reportProgress(req, static_cast<double>(i) / static_cast<double>(n), "normal-anomaly");
        }
        tree.knn(pts[static_cast<size_t>(i)], k, idx);
        if (static_cast<int>(idx.size()) < 3) {
            out.out_labels[i] = 0; out.out_scalar[i] = 0.0f; continue;
        }
        Eigen::Vector3f c = Eigen::Vector3f::Zero();
        for (int j : idx) c += pts[static_cast<size_t>(j)];
        c /= static_cast<float>(idx.size());
        Eigen::Matrix3f cov = Eigen::Matrix3f::Zero();
        for (int j : idx) {
            const Eigen::Vector3f d = pts[static_cast<size_t>(j)] - c;
            cov += d * d.transpose();
        }
        Eigen::SelfAdjointEigenSolver<Eigen::Matrix3f> es(cov);
        const Eigen::Vector3f nrm = es.eigenvectors().col(0);  // 最小特征向量 = 法向
        // 曲率 = 最小特征值 / 迹；高曲率 = 局部不平整 = 异常候选
        const float trace = static_cast<float>(es.eigenvalues().sum());
        const float curv = trace > 1e-9f ? es.eigenvalues()(0) / trace : 0.0f;
        out.out_scalar[i] = curv;
        out.out_labels[i] = (curv > static_cast<float>(threshold)) ? 1 : 0;
    }
    reportProgress(req, 1.0, "normal-anomaly-done");
    return PCDV_OK;
}

}  // namespace pcdv::algo
