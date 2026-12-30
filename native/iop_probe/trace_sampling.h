#pragma once

#include <atomic>
#include <cstdint>
#include <cstdlib>

// Diagnostic output is expensive on the hot DMA path. Keep early examples
// and exponentially spaced samples; opt in to every event for investigation.
inline bool traceSample(std::atomic<uint64_t>& count, bool full) noexcept {
    const auto n = count.fetch_add(1, std::memory_order_relaxed) + 1;
    return full || n <= 8 || (n & (n - 1)) == 0;
}

inline bool fullDmaTrace() noexcept {
    static const bool enabled = std::getenv("DRAKENGARD_FULL_DMA_TRACE") != nullptr;
    return enabled;
}
