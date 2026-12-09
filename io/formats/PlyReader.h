#pragma once
#include "../../common/PointCloud.h"
#include <functional>
#include <string>
namespace pcdv {
using PlyProgress = std::function<void(double,const char*)>;
bool readPlyFile(const std::string& path, PointCloud& out, std::string& err, const PlyProgress& progress = nullptr);
}  // namespace pcdv
