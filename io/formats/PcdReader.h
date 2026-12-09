#pragma once
#include "../../common/PointCloud.h"
#include <functional>
#include <string>
namespace pcdv {
using PcdProgress = std::function<void(double,const char*)>;
bool readPcdFile(const std::string& path, PointCloud& out, std::string& err, const PcdProgress& progress = nullptr);
}  // namespace pcdv
