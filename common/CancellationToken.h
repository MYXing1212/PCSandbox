#pragma once

/**
 * CancellationToken.h — 协作式中止令牌（P0-G-02）。
 *
 * 语义：
 *   - cancel() 由 UI 线程调用（Esc / 中止按钮）；
 *   - 工作线程（算法 DLL / 八叉树构建）在分块边界轮询 isCancelled()，
 *     生效时延 ≤ 2s（P0-G-02 验收：分块 ≤ 250k 点，单块推理通常 < 1s）；
 *   - generation() 世代号：同一 runner 复用时区分新旧任务，
 *     迟到的进度回调按世代号丢弃，防止旧任务进度污染新任务状态栏。
 */

#include <atomic>
#include <cstdint>

namespace pcdv {

class CancellationToken {
public:
    CancellationToken() = default;

    void cancel() {
        m_cancel.store(1, std::memory_order_release);
        m_generation.fetch_add(1, std::memory_order_acq_rel);
    }

    bool isCancelled() const { return m_cancel.load(std::memory_order_acquire) != 0; }

    /** 显式复位（复用令牌开新任务时调用；新任务建议新开令牌）。 */
    void reset() { m_cancel.store(0, std::memory_order_release); }

    uint64_t generation() const { return m_generation.load(std::memory_order_acquire); }

    /** 契约侧视图：PcdvJobContext.cancel_flag 是 const volatile int32_t*，
        本函数返回可被 DLL 轮询的稳定地址。

        为何可 reinterpret_cast：MSVC x64 / C++20 下 std::atomic<int32_t> 与 int32_t
        同尺寸、同对齐且 lock-free（下方 static_assert 编译期锁定），底层即对齐的
        32 位存储；volatile 保证 DLL 侧每次轮询真正访存、不被优化掉。写入仍走
        store(release)，读取端 volatile 只读，x64 对齐 32 位读写天然原子，
        分块边界 ≤2s 中止语义成立。契约类型是 C ABI 冻结的 const volatile int32_t*，
        不可更改，故仅在边界处暴露这一只读视图。 */
    const volatile int32_t* flagPtr() const {
        return reinterpret_cast<const volatile int32_t*>(&m_cancel);
    }

private:
    // C ABI 只读视图的编译期前置条件：布局与原子性必须与 int32_t 完全一致。
    static_assert(std::atomic<int32_t>::is_always_lock_free,
                  "CancellationToken: atomic<int32_t> must be lock-free");
    static_assert(sizeof(std::atomic<int32_t>) == sizeof(int32_t),
                  "CancellationToken: atomic<int32_t> size mismatch");
    static_assert(alignof(std::atomic<int32_t>) == alignof(int32_t),
                  "CancellationToken: atomic<int32_t> alignment mismatch");

    /** mutable 之辩：flagPtr() 在 const 上下文仍需返回稳定地址（DLL 侧只读轮询）。 */
    mutable std::atomic<int32_t> m_cancel{0};
    std::atomic<uint64_t> m_generation{0};
};

}  // namespace pcdv
