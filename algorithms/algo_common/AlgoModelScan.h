#pragma once

/**
 * AlgoModelScan.h — DLL 侧模型注册表扫描（P0 单例分裂修复）。
 *
 * 背景：pcdv_inference 是 STATIC 库，app 与三个 DLL 各自静态链接一份，
 *       故 ModelRegistry::instance()（函数内 static）在进程与每个 DLL 中
 *       是彼此独立的对象。SOTA 入口在 DLL 内部查 latestModel，必须先在
 *       **本 DLL** 的注册表里 scan，否则恒 NO_MODEL、恒回退基线。
 *
 * 本 helper 编入 pcdv_algo_common（STATIC），三 DLL 各链接一份，
 * 其函数内 static 亦各一份 —— 正是所需语义。
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

namespace pcdv::algo {

/** 由请求上下文的 model_dir 确保本 DLL 的注册表已扫描（幂等：root 未变则跳过）。 */
void ensureModelsScanned(const PcdvAlgoRequest* req);

/** selftest 用：直接传 model_dir 路径，语义与上面的重载一致。 */
void ensureModelsScanned(const char* modelDir);

}  // namespace pcdv::algo
