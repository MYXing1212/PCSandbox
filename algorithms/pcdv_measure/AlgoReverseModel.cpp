/**
 * AlgoReverseModel.cpp — 特征参数 → OCCT BRep 拓扑 → STEP 导出 + 重建曲面预览采样。
 */

#include "AlgoReverseModel.h"

#include "../algo_common/AlgoOutput.h"
#include "../algo_common/AlgoValidate.h"

#include <Eigen/Core>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#ifdef PCDV_WITH_OCCT
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_SphericalSurface.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <Interface_Static.hxx>
#include <Poly_Triangulation.hxx>
#include <Precision.hxx>
#include <Standard_Failure.hxx>
#include <Standard_Version.hxx>
#include <STEPControl_StepModelType.hxx>
#include <STEPControl_Writer.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#endif

namespace pcdv::algo {

namespace {

std::string fmt(double v, int dec = 3) {
    char buf[64];
    const int n = std::snprintf(buf, sizeof(buf), "%.*f", dec, v);
    if (n <= 0) return std::string();
    return buf;
}

#ifdef PCDV_WITH_OCCT

/** 用特征包围盒 8 个角点在平面内投影的极值构造矩形平面面片。 */
bool addPlaneFace(const FeatureInstance& f, std::vector<TopoDS_Face>& faces, std::string& why) {
    Eigen::Vector3d n(f.axis[0], f.axis[1], f.axis[2]);
    if (!(n.norm() > 1e-9)) {
        why = "平面法向退化";
        return false;
    }
    n.normalize();
    const Eigen::Vector3d c = n * static_cast<double>(f.offset);  // 平面上距原点最近点
    const gp_Pnt origin(c.x(), c.y(), c.z());
    const gp_Dir dir(n.x(), n.y(), n.z());
    const gp_Pln pln(origin, dir);
    const gp_Ax3 ax3 = pln.Position();
    const gp_Dir ux = ax3.XDirection();
    const gp_Dir vy = ax3.YDirection();
    const Eigen::Vector3d u(ux.X(), ux.Y(), ux.Z());
    const Eigen::Vector3d v(vy.X(), vy.Y(), vy.Z());
    double umin = 1e300, umax = -1e300, vmin = 1e300, vmax = -1e300;
    for (int ix = 0; ix < 2; ++ix) {
        for (int iy = 0; iy < 2; ++iy) {
            for (int iz = 0; iz < 2; ++iz) {
                const Eigen::Vector3d p(ix ? f.bboxMax[0] : f.bboxMin[0],
                                        iy ? f.bboxMax[1] : f.bboxMin[1],
                                        iz ? f.bboxMax[2] : f.bboxMin[2]);
                const Eigen::Vector3d d = p - c;
                const double du = d.dot(u);
                const double dv = d.dot(v);
                umin = std::min(umin, du);
                umax = std::max(umax, du);
                vmin = std::min(vmin, dv);
                vmax = std::max(vmax, dv);
            }
        }
    }
    if (!(umax - umin > 1e-4) || !(vmax - vmin > 1e-4)) {
        why = "平面范围退化";
        return false;
    }
    BRepBuilderAPI_MakeFace mf(pln, umin, umax, vmin, vmax);
    if (!mf.IsDone()) {
        why = "平面面片构造失败";
        return false;
    }
    faces.push_back(mf.Face());
    return true;
}

/** 圆柱/圆孔侧面片：轴心 + 轴向，V 向范围由特征包围盒沿轴向投影求得（与轴向符号无关）。 */
bool addCylinderFace(const FeatureInstance& f, std::vector<TopoDS_Face>& faces, std::string& why) {
    Eigen::Vector3d a(f.axis[0], f.axis[1], f.axis[2]);
    if (!(a.norm() > 1e-9) || !(f.radius > 1e-6)) {
        why = "圆柱参数退化";
        return false;
    }
    a.normalize();
    const Eigen::Vector3d c(f.center[0], f.center[1], f.center[2]);
    double vmin = 1e300, vmax = -1e300;
    for (int ix = 0; ix < 2; ++ix) {
        for (int iy = 0; iy < 2; ++iy) {
            for (int iz = 0; iz < 2; ++iz) {
                const Eigen::Vector3d p(ix ? f.bboxMax[0] : f.bboxMin[0],
                                        iy ? f.bboxMax[1] : f.bboxMin[1],
                                        iz ? f.bboxMax[2] : f.bboxMin[2]);
                const double t = (p - c).dot(a);
                vmin = std::min(vmin, t);
                vmax = std::max(vmax, t);
            }
        }
    }
    if (!(vmax - vmin > 1e-4)) {
        why = "圆柱轴向范围退化";
        return false;
    }
    const gp_Ax2 ax(gp_Pnt(c.x(), c.y(), c.z()), gp_Dir(a.x(), a.y(), a.z()));
    Handle(Geom_CylindricalSurface) surf = new Geom_CylindricalSurface(ax, static_cast<double>(f.radius));
    BRepBuilderAPI_MakeFace mf(surf, 0.0, 2.0 * M_PI, vmin, vmax, Precision::Confusion());
    if (!mf.IsDone()) {
        why = "圆柱面片构造失败";
        return false;
    }
    faces.push_back(mf.Face());
    return true;
}

bool addSphereFace(const FeatureInstance& f, std::vector<TopoDS_Face>& faces, std::string& why) {
    if (!(f.radius > 1e-6)) {
        why = "球面半径退化";
        return false;
    }
    const gp_Ax2 ax(gp_Pnt(f.center[0], f.center[1], f.center[2]), gp_Dir(0.0, 0.0, 1.0));
    BRepPrimAPI_MakeSphere mk(ax, static_cast<double>(f.radius));
    if (!mk.IsDone()) {
        why = "球面构造失败";
        return false;
    }
    faces.push_back(mk.Face());
    return true;
}

int countTopology(const TopoDS_Shape& shape, TopAbs_ShapeEnum type) {
    int n = 0;
    for (TopExp_Explorer ex(shape, type); ex.More(); ex.Next()) ++n;
    return n;
}

/** 三角化重建形状并做面积加权随机采样，返回 xyz 交错点列（确定性种子）。 */
std::vector<float> sampleShape(const TopoDS_Shape& shape, double deflection, int want) {
    std::vector<float> out;
    if (want <= 0 || shape.IsNull()) return out;
    try {
        BRepMesh_IncrementalMesh mesher(shape, deflection, Standard_False, 0.4, Standard_True);
        if (!mesher.IsDone()) {
            // IsDone 不可用时仍尝试读取已有三角化
        }
    } catch (...) {
        return out;
    }
    struct Tri {
        gp_Pnt a, b, c;
        double cum = 0.0;
    };
    std::vector<Tri> tris;
    double total = 0.0;
    for (TopExp_Explorer ex(shape, TopAbs_FACE); ex.More(); ex.Next()) {
        const TopoDS_Face& face = TopoDS::Face(ex.Current());
        TopLoc_Location loc;
        Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(face, loc);
        if (tri.IsNull()) continue;
        const gp_Trsf tr = loc.Transformation();
        const int nb = tri->NbTriangles();
        for (int t = 1; t <= nb; ++t) {
            const Poly_Triangle pt = tri->Triangle(t);
            const gp_Pnt p1 = tri->Node(pt.Value(1)).Transformed(tr);
            const gp_Pnt p2 = tri->Node(pt.Value(2)).Transformed(tr);
            const gp_Pnt p3 = tri->Node(pt.Value(3)).Transformed(tr);
            const gp_Vec v1(p1, p2);
            const gp_Vec v2(p1, p3);
            const double area = 0.5 * v1.Crossed(v2).Magnitude();
            if (!(area > 1e-12)) continue;
            total += area;
            Tri tt;
            tt.a = p1;
            tt.b = p2;
            tt.c = p3;
            tt.cum = total;
            tris.push_back(tt);
        }
    }
    if (tris.empty() || !(total > 0.0)) return out;
    out.reserve(static_cast<size_t>(want) * 3);
    // 面积加权采样是离线重建的演示路径：固定种子保证同一输入逐字节可复现（非安全用途）。
    // NOLINTNEXTLINE(cert-msc32-c, cert-msc51-cpp)
    std::mt19937 rng(20261225u);
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    for (int i = 0; i < want; ++i) {
        const double target = uni(rng) * total;
        const auto it = std::lower_bound(
            tris.begin(), tris.end(), target,
            [](const Tri& t, double v) { return t.cum < v; });
        const Tri& tt = (it == tris.end()) ? tris.back() : *it;
        double r1 = std::sqrt(uni(rng));
        double r2 = uni(rng);
        const double w1 = 1.0 - r1;
        const double w2 = r1 * (1.0 - r2);
        const double w3 = r1 * r2;
        out.push_back(static_cast<float>(w1 * tt.a.X() + w2 * tt.b.X() + w3 * tt.c.X()));
        out.push_back(static_cast<float>(w1 * tt.a.Y() + w2 * tt.b.Y() + w3 * tt.c.Y()));
        out.push_back(static_cast<float>(w1 * tt.a.Z() + w2 * tt.b.Z() + w3 * tt.c.Z()));
    }
    return out;
}

#endif  // PCDV_WITH_OCCT

}  // namespace

PcdvStatus runReverseModel(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                           const ReverseModelOptions& opts, ReverseModelInfo* info) {
    ReverseModelInfo localInfo;
#ifdef PCDV_WITH_OCCT
    localInfo.occtAvailable = true;
    localInfo.occtVersion = OCC_VERSION_COMPLETE;
#endif

    // 1) 特征识别（经典 RANSAC + DL 形状先验融合），中间结果写入临时输出后即释放
    PcdvAlgoOutput ftmp{};
    initOutput(ftmp);
    FeatureExtractInfo fe;
    const PcdvStatus st0 = runFeatureExtract(req, ftmp, opts.fe, nullptr, &fe);
    freeOutput(ftmp);
    localInfo.features = static_cast<int>(fe.features.size());
    localInfo.planes = fe.planes;
    localInfo.cylinders = fe.cylinders;
    localInfo.holes = fe.holes;
    localInfo.spheres = fe.spheres;
    localInfo.coverage = fe.coverage;
    localInfo.meanConfidence = fe.meanConfidence;
    localInfo.rootRms = fe.rootRms;
    localInfo.dlMeanSupport = fe.dlMeanSupport;
    localInfo.dlUsed = fe.dlUsed;
    localInfo.dlCompletedPoints = fe.dlCompletedPoints;
    localInfo.source = fe.source;
    localInfo.deviceBackend = fe.deviceBackend;
    localInfo.deviceName = fe.deviceName;
    localInfo.featureList = fe.features;
    localInfo.logText = fe.logText;
    if (st0 != PCDV_OK) {
        if (info) *info = localInfo;
        return st0;
    }
    if (fe.features.empty()) {
        localInfo.logText += "\n逆向建模失败：未识别到可建模的几何特征";
        if (info) *info = localInfo;
        return PCDV_ERR_EXEC_FAILED;
    }

#ifndef PCDV_WITH_OCCT
    localInfo.logText += "\n逆向建模不可用：构建时未找到 OpenCascade（OCCT）库，回退为仅特征识别";
    if (info) *info = localInfo;
    return PCDV_ERR_BACKEND_UNAVAILABLE;
#else
    reportProgress(req, 0.85, "reverse-brep");
    try {
        // 2) 每个特征构造解析面片
        std::vector<TopoDS_Face> faces;
        int skipped = 0;
        std::string why;
        for (const FeatureInstance& f : fe.features) {
            bool ok = false;
            if (f.type == "plane") ok = addPlaneFace(f, faces, why);
            else if (f.type == "cylinder" || f.type == "hole") ok = addCylinderFace(f, faces, why);
            else if (f.type == "sphere") ok = addSphereFace(f, faces, why);
            if (!ok) {
                ++skipped;
                localInfo.logText += "\n跳过特征 " + f.name + "：" + why;
            }
        }
        if (faces.empty()) {
            localInfo.logText += "\n逆向建模失败：所有特征均未能构造面片";
            if (info) *info = localInfo;
            return PCDV_ERR_EXEC_FAILED;
        }

        // 3) 装配：按需缝合 + 闭合壳转实体，否则直接输出面片复合体
        TopoDS_Shape shape;
        BRep_Builder builder;
        if (opts.makeSolid) {
            BRepBuilderAPI_Sewing sew(std::max(1e-4, opts.sewTolerance));
            for (const TopoDS_Face& f : faces) sew.Add(f);
            sew.Perform();
            const TopoDS_Shape sewn = sew.SewedShape();
            TopoDS_Compound comp;
            builder.MakeCompound(comp);
            int nbSolid = 0;
            for (TopExp_Explorer ex(sewn, TopAbs_SHELL); ex.More(); ex.Next()) {
                const TopoDS_Shell sh = TopoDS::Shell(ex.Current());
                if (!sh.Closed()) continue;
                BRepBuilderAPI_MakeSolid ms(sh);
                if (!ms.IsDone()) continue;
                builder.Add(comp, ms.Solid());
                ++nbSolid;
            }
            if (nbSolid > 0) {
                shape = comp;
                localInfo.solid = true;
            } else {
                shape = sewn;
            }
        } else {
            TopoDS_Compound comp;
            builder.MakeCompound(comp);
            for (const TopoDS_Face& f : faces) builder.Add(comp, f);
            shape = comp;
        }
        if (shape.IsNull()) {
            localInfo.logText += "\n逆向建模失败：BRep 装配结果为空";
            if (info) *info = localInfo;
            return PCDV_ERR_EXEC_FAILED;
        }

        // 4) 拓扑统计
        localInfo.faces = countTopology(shape, TopAbs_FACE);
        localInfo.edges = countTopology(shape, TopAbs_EDGE);
        localInfo.wires = countTopology(shape, TopAbs_WIRE);
        localInfo.shells = countTopology(shape, TopAbs_SHELL);
        localInfo.solids = countTopology(shape, TopAbs_SOLID);
        localInfo.closed = localInfo.solids > 0;
        if (!localInfo.closed) {
            for (TopExp_Explorer ex(shape, TopAbs_SHELL); ex.More(); ex.Next()) {
                if (ex.Current().Closed()) {
                    localInfo.closed = true;
                    break;
                }
            }
        }

        // 5) STEP 导出（写到 job_dir/reverse_model.step）
        reportProgress(req, 0.92, "reverse-step");
        if (opts.exportStep) {
            std::string jobDir = (req->ctx.job_dir && *req->ctx.job_dir) ? req->ctx.job_dir : "out/jobs";
            std::error_code ec;
            std::filesystem::create_directories(jobDir, ec);
            const std::filesystem::path path = std::filesystem::path(jobDir) / localInfo.stepFile;
            Interface_Static::SetCVal("write.step.unit", "MM");
            Interface_Static::SetCVal("write.step.schema", "AP214IS");
            // OCCT 的 STEP 写手会往 std::cout 打 Transfer/Write 统计，重定向掉以免污染
            // pcdv_cli --json 的输出（CLI 的 JSON 是纯 stdout 协议）。
            std::ostringstream sink;
            std::streambuf* oldCout = std::cout.rdbuf(sink.rdbuf());
            std::streambuf* oldCerr = std::cerr.rdbuf(sink.rdbuf());
            STEPControl_Writer writer;
            const IFSelect_ReturnStatus tst = writer.Transfer(shape, STEPControl_AsIs);
            bool wrote = false;
            if (tst == IFSelect_RetDone) {
                wrote = (writer.Write(path.string().c_str()) == IFSelect_RetDone);
            }
            std::cout.rdbuf(oldCout);
            std::cerr.rdbuf(oldCerr);
            if (wrote) {
                localInfo.stepWritten = true;
                const auto sz = std::filesystem::file_size(path, ec);
                localInfo.stepBytes = ec ? 0 : static_cast<long long>(sz);
                localInfo.logText += "\nSTEP 已写出：" + path.string() + "（" +
                                     std::to_string(localInfo.stepBytes) + " 字节，OCCT " +
                                     localInfo.occtVersion + "）";
            } else {
                localInfo.logText += "\nSTEP 写出失败（OCCT Transfer/Write 返回非 RetDone）";
            }
        }

        // 6) 重建曲面三角化采样 → 预览点云
        reportProgress(req, 0.96, "reverse-preview");
        const int want = std::clamp(opts.previewPoints, 0, 200000);
        const std::vector<float> preview = sampleShape(shape, std::max(1e-3, opts.meshDeflection), want);
        if (!preview.empty()) {
            const uint64_t cnt = static_cast<uint64_t>(preview.size() / 3);
            if (!allocXyz(out, cnt)) {
                if (info) *info = localInfo;
                return PCDV_ERR_EXEC_FAILED;
            }
            std::memcpy(out.out_xyz, preview.data(), preview.size() * sizeof(float));
            out.out_count = cnt;
            localInfo.previewPoints = static_cast<int>(cnt);
        }
        localInfo.logText += "\n逆向建模完成：特征 " + std::to_string(localInfo.features) +
                             "（面 " + std::to_string(localInfo.faces) + " / 边 " +
                             std::to_string(localInfo.edges) + " / 壳 " +
                             std::to_string(localInfo.shells) + " / 实体 " +
                             std::to_string(localInfo.solids) + "），预览点 " +
                             std::to_string(localInfo.previewPoints) +
                             (skipped > 0 ? "，跳过特征 " + std::to_string(skipped) : "");
    } catch (const Standard_Failure& e) {
        localInfo.logText += std::string("\n逆向建模异常：") + e.GetMessageString();
        if (info) *info = localInfo;
        return PCDV_ERR_EXEC_FAILED;
    } catch (...) {
        localInfo.logText += "\n逆向建模异常：未知错误";
        if (info) *info = localInfo;
        return PCDV_ERR_EXEC_FAILED;
    }

    reportProgress(req, 1.0, "reverse-model-done");
    if (info) *info = localInfo;
    return PCDV_OK;
#endif
}

}  // namespace pcdv::algo
