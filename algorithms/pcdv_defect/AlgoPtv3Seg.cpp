/** AlgoPtv3Seg.cpp — PointTransformer V3 风格分割推理（借助共享 patch 分类网络执行）。 */

#include "AlgoPtv3Seg.h"

#include "DefectAlgoCommon.h"

namespace pcdv::algo {

PcdvStatus runPtv3SegNet(const PcdvAlgoRequest* req, PcdvAlgoOutput& out,
                         std::string* usedBackend, std::string* usedDevice) {
    return runPatchSegNet(req, out, "defect.ptv3-seg", 6, "ptv3-seg", usedBackend, usedDevice);
}

}  // namespace pcdv::algo
