#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace drakengard {
inline bool vuDecodeProfiling() noexcept {
    static const bool enabled = std::getenv("DRAKENGARD_VU_DECODE_PROFILE") != nullptr;
    return enabled;
}
inline bool vuFastBlockEnabled() noexcept {
#ifdef DRAKENGARD_VU_FAST_BLOCK_TEST
    return true;
#else
    static const bool enabled = [] {
        const char* value = std::getenv("DRAKENGARD_VU_FAST_BLOCK");
        return value && std::strcmp(value, "1") == 0;
    }();
    return enabled;
#endif
}
inline bool vuFastBlockFmacEnabled() noexcept {
#ifdef DRAKENGARD_VU_FAST_BLOCK_TEST
    return true;
#else
    static const bool enabled = [] {
        const char* value = std::getenv("DRAKENGARD_VU_FAST_BLOCK_FMAC");
        return !value || std::strcmp(value, "0") != 0;
    }();
    return enabled;
#endif
}
struct VuDecodeStats {
    // changed counts differences in comparable cached pairs. cold counts
    // pairs without a comparable cache. Time includes the comparisons and
    // profiling work performed during the rebuild.
    uint64_t rebuilds{}, pairs{}, changed{}, cold{}, nanoseconds{}, blocks{}, blockPairs{};
};
inline std::atomic<uint64_t> vuDecodeRebuilds{}, vuDecodePairs{}, vuDecodeChanged{},
    vuDecodeCold{}, vuDecodeNanoseconds{}, vuFastBlocks{}, vuFastBlockPairs{};
inline void recordVuFastBlock(uint32_t pairs) noexcept {
    vuFastBlocks.fetch_add(1, std::memory_order_relaxed);
    vuFastBlockPairs.fetch_add(pairs, std::memory_order_relaxed);
}
inline void recordVuDecodeRebuild(uint64_t pairs, uint64_t changed, uint64_t cold, uint64_t ns) noexcept {
    vuDecodeRebuilds.fetch_add(1, std::memory_order_relaxed);
    vuDecodePairs.fetch_add(pairs, std::memory_order_relaxed);
    vuDecodeChanged.fetch_add(changed, std::memory_order_relaxed);
    vuDecodeCold.fetch_add(cold, std::memory_order_relaxed);
    vuDecodeNanoseconds.fetch_add(ns, std::memory_order_relaxed);
}
inline VuDecodeStats vuDecodeSnapshot() noexcept {
    // Relaxed counters are sampled independently. A concurrent rebuild can
    // straddle this snapshot, so interval deltas are approximate.
    return {vuDecodeRebuilds.load(std::memory_order_relaxed), vuDecodePairs.load(std::memory_order_relaxed),
        vuDecodeChanged.load(std::memory_order_relaxed), vuDecodeCold.load(std::memory_order_relaxed),
        vuDecodeNanoseconds.load(std::memory_order_relaxed), vuFastBlocks.load(std::memory_order_relaxed),
        vuFastBlockPairs.load(std::memory_order_relaxed)};
}
inline bool vuPairChanged(const uint8_t* code, uint32_t lower, uint32_t upper) noexcept {
    uint32_t words[2];
    std::memcpy(words, code, sizeof(words));
    return words[0] != lower || words[1] != upper;
}
class VuDecodeRebuildScope {
    using Clock = std::chrono::steady_clock;
    Clock::time_point started;
    uint32_t pairs;
public:
    const bool enabled;
    uint32_t changed{}, cold{};
    VuDecodeRebuildScope(bool enabled, uint32_t pairs) noexcept
        : started(enabled ? Clock::now() : Clock::time_point{}), pairs(pairs), enabled(enabled) {}
    VuDecodeRebuildScope(const VuDecodeRebuildScope&) = delete;
    ~VuDecodeRebuildScope() {
        if (!enabled) return;
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-started).count();
        recordVuDecodeRebuild(pairs, changed, cold, static_cast<uint64_t>(ns));
    }
};
}
