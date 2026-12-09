#pragma once

/**
 * ChunkedRunner.h — 大点云分块推理（Spec §5.4 / AC-10 / AC-14，50M 点不 OOM）。
 *
 *   for chunk (<= BLOCK, 空间连续 Morton 序):
 *     buildInputs → bind → runAsync → wait → consumeOutputs → progress
 *     if cancel_flag: return PCDV_ERR_ABORTED（分块边界 ≤2s 生效）
 *   显存剩余 < 2GB → 自动减半 BLOCK（下限 32768 点）
 */

#include "IInferenceBackend.h"
#include "InferenceManager.h"

#include "../common/PcdvTypes.h"

#include <algorithm>

namespace pcdv {

struct ChunkProgress {
    const volatile int32_t* cancelFlag = nullptr;
    void (*progress)(void* user, double ratio, const char* stage) = nullptr;
    void* progressUser = nullptr;
    const char* stage = "infer";
    uint64_t memFloorBytes = 2ull * 1024 * 1024 * 1024;  ///< AC-14：剩余 < 2GB 减半
};

/**
 * 分块执行主循环。
 *   total        : 输入点数
 *   chunkSize0   : 初始块大小（0 → kDefaultChunkPoints = 250000）
 *   buildIo(begin, n, in, out)       : 组装该块输入/输出张量（in/out.data 均需非 NULL）
 *   consumeOutputs(begin, outputs)   : 消费该块输出；返回 false 请求中止
 */
template <typename BuildIo, typename ConsumeOutputs>
PcdvStatus runChunked(IInferenceBackend& backend, uint64_t total, uint64_t chunkSize0,
                      const ChunkProgress& cp, BuildIo buildIo,
                      ConsumeOutputs consumeOutputs) {
    if (total == 0) return PCDV_OK;
    uint64_t chunkSize = chunkSize0 > 0 ? chunkSize0 : kDefaultChunkPoints;
    uint64_t done = 0;

    while (done < total) {
        // 分块边界轮询中止（AC-10：≤2s 生效）
        if (cp.cancelFlag && *cp.cancelFlag != 0) return PCDV_ERR_ABORTED;

        // 显存水位自适应（AC-14）：剩余 < 2GB 自动减半 BLOCK
        GpuInfo gi;
        if (InferenceManager::instance().queryGpuMemory(gi) && gi.available &&
            gi.freeMemBytes < cp.memFloorBytes && chunkSize > 32768) {
            chunkSize = std::max<uint64_t>(chunkSize / 2, 32768);
        }

        const uint64_t n = std::min<uint64_t>(chunkSize, total - done);
        TensorView in, out;
        buildIo(done, n, in, out);
        if (in.data == nullptr || out.data == nullptr) return PCDV_ERR_INVALID_ARG;

        const PcdvStream stream = InferenceManager::instance().mainStream();
        PcdvStatus st = backend.bind(stream, in, out);
        if (st != PCDV_OK) return st;
        st = backend.runAsync();
        if (st != PCDV_OK) return st;
        st = backend.wait();
        if (st != PCDV_OK) return st;

        if (!consumeOutputs(done, out)) return PCDV_ERR_ABORTED;

        done += n;
        if (cp.progress)
            cp.progress(cp.progressUser, static_cast<double>(done) / static_cast<double>(total),
                        cp.stage);
    }
    return PCDV_OK;
}

}  // namespace pcdv
