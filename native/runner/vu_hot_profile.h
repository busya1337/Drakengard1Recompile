#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>

namespace drakengard {

// Sampling is deliberately opt-in. Counts and times describe samples only.
inline bool vuHotProfiling() noexcept {
    static const bool enabled = std::getenv("DRAKENGARD_PROFILE") &&
        std::getenv("DRAKENGARD_VU_DECODE_PROFILE");
    return enabled;
}
enum class VuHotPhase : unsigned { Commit, Ready, Upper, Lower, Xgkick, Count };
inline constexpr unsigned vuHotCount = static_cast<unsigned>(VuHotPhase::Count);
inline constexpr const char* vuHotNames[vuHotCount] = {"commit", "ready", "upper", "lower", "xgkick"};
inline constexpr unsigned vuHotPeriod = 1024;
struct VuHotStats {
    std::array<uint64_t, vuHotCount> samples{}, nanoseconds{};
};
inline std::array<std::atomic<uint64_t>, vuHotCount> vuHotSamples{}, vuHotNs{};
inline VuHotStats vuHotSnapshot() noexcept {
    VuHotStats result;
    for (unsigned i = 0; i < vuHotCount; ++i) {
        result.samples[i] = vuHotSamples[i].load(std::memory_order_relaxed);
        result.nanoseconds[i] = vuHotNs[i].load(std::memory_order_relaxed);
    }
    return result;
}

class VuHotScope {
    using Clock = std::chrono::steady_clock;
    inline static thread_local std::array<unsigned, vuHotCount> sequence{};
    inline static thread_local VuHotScope* active = nullptr;
    VuHotScope* parent{};
    Clock::time_point start{};
    uint64_t children{};
    unsigned phase{};
    bool sampled{};
public:
    explicit VuHotScope(VuHotPhase p, bool applicable = true) noexcept : phase(static_cast<unsigned>(p)) {
        if (!applicable || !vuHotProfiling()) return;
        // Different offsets avoid systematically nesting equal-frequency samples.
        if (((sequence[phase]++ + phase * 173u) & (vuHotPeriod - 1u)) != 0u) return;
        sampled = true;
        parent = active;
        active = this;
        start = Clock::now();
    }
    VuHotScope(const VuHotScope&) = delete;
    ~VuHotScope() {
        if (!sampled) return;
        const auto elapsed = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
        active = parent;
        if (parent) parent->children += elapsed;
        vuHotNs[phase].fetch_add(elapsed - children, std::memory_order_relaxed);
        vuHotSamples[phase].fetch_add(1, std::memory_order_relaxed);
    }
};

}
