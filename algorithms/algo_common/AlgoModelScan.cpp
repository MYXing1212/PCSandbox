/** AlgoModelScan.cpp — DLL 侧 ModelRegistry 扫描实现（见 AlgoModelScan.h 背景说明）。 */

#include "AlgoModelScan.h"

#include "../../inference/ModelRegistry.h"

#include <mutex>
#include <string>

namespace pcdv::algo {

namespace {

// 函数内 static：本 helper 编入 pcdv_algo_common STATIC 库，三 DLL 各链接一份，
// 故这份 scannedRoot / mutex 在进程与三个 DLL 中彼此独立 —— 正是单例分裂修复所需。
std::string g_scannedRoot;
std::mutex g_scanMutex;

void scanIfNeeded(const char* modelDir) {
    if (!modelDir || modelDir[0] == '\0') return;
    std::lock_guard<std::mutex> lk(g_scanMutex);
    const std::string root(modelDir);
    if (root == g_scannedRoot) return;  // 幂等：同一 root 只扫一次
    ModelRegistry::instance().scan(root);  // scan 内部 clear + 重建
    g_scannedRoot = root;
}

}  // namespace

void ensureModelsScanned(const PcdvAlgoRequest* req) {
    if (!req) return;
    scanIfNeeded(req->ctx.model_dir);
}

void ensureModelsScanned(const char* modelDir) {
    scanIfNeeded(modelDir);
}

}  // namespace pcdv::algo
