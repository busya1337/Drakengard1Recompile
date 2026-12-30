#pragma once

#include "caim_vif_trace.h"
#include "gs_path1_capture.h"
#include "mtvu_worker.h"
#include "native_phase_time.h"
#include "runtime/gs/ps2_gif_arbiter.h"

#include <chrono>
#include <cfenv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace drakengard {

inline bool mtvuEnvIsOne(const char* name) noexcept {
    const char* value = std::getenv(name);
    return value && std::strcmp(value, "1") == 0;
}

inline bool mtvuEnvHasPath(const char* name) noexcept {
    const char* value = std::getenv(name);
    return value && *value;
}

inline const char* mtvuDiagnosticFallback() noexcept {
    if (mtvuEnvHasPath("DRAKENGARD_CAIM_VIF_TRACE"))
        return "DRAKENGARD_CAIM_VIF_TRACE";
    if (mtvuEnvHasPath("DRAKENGARD_MICRO_VF0_TRACE"))
        return "DRAKENGARD_MICRO_VF0_TRACE";
    if (mtvuEnvIsOne("DRAKENGARD_VIF1_PHASES"))
        return "DRAKENGARD_VIF1_PHASES";
    if (mtvuEnvIsOne("DRAKENGARD_VIF1_PROFILE"))
        return "DRAKENGARD_VIF1_PROFILE";
    return nullptr;
}

inline const char* vif1DiagnosticFallback() noexcept {
    if (const char* fallback = mtvuDiagnosticFallback())
        return fallback;
    if (mtvuEnvHasPath("DRAKENGARD_PATH1_CAPTURE_OUTPUT"))
        return "DRAKENGARD_PATH1_CAPTURE_OUTPUT";
    if (mtvuEnvHasPath("DRAKENGARD_GIF_SOURCE_OUTPUT"))
        return "DRAKENGARD_GIF_SOURCE_OUTPUT";
    return nullptr;
}

// Pure policy helper so tests can check the opt-in/failover decision without
// touching process environment state.
inline constexpr bool vif1ThreadAllowed(bool requested, bool mtvu, bool diagnostic) noexcept {
    return requested && !mtvu && !diagnostic;
}

inline bool vif1ThreadRequested() noexcept {
    static const bool enabled = [] {
        const bool requested = mtvuEnvIsOne("DRAKENGARD_VIF1_THREAD");
        if (!requested) {
            std::fprintf(stderr, "[vif1-thread] enabled=0\n");
            return false;
        }
        if (mtvuEnvIsOne("DRAKENGARD_MTVU")) {
            std::fprintf(stderr, "[vif1-thread] enabled=0 fallback=DRAKENGARD_MTVU\n");
            return false;
        }
        if (const char* fallback = vif1DiagnosticFallback()) {
            std::fprintf(stderr, "[vif1-thread] enabled=0 fallback=%s\n", fallback);
            return false;
        }
        std::fprintf(stderr, "[vif1-thread] enabled=1\n");
        return vif1ThreadAllowed(requested, false, false);
    }();
    return enabled;
}

inline bool mtvuRequested() noexcept {
    static const bool enabled = [] {
        const bool requested = mtvuEnvIsOne("DRAKENGARD_MTVU");
        if (requested && mtvuEnvIsOne("DRAKENGARD_VIF1_THREAD")) {
            std::fprintf(stderr, "[mtvu] enabled=0 fallback=DRAKENGARD_VIF1_THREAD\n");
            return false;
        }
        const char* fallback = requested ? mtvuDiagnosticFallback() : nullptr;
        if (fallback)
            std::fprintf(stderr, "[mtvu] enabled=0 diagnostic fallback=%s\n", fallback);
        else
            std::fprintf(stderr, "[mtvu] enabled=%d\n", requested ? 1 : 0);
        return requested && !fallback;
    }();
    return enabled;
}

// One worker per caller thread, shared by all execute/resume template instances.
inline MtvuWorker& mtvuWorker() {
    static thread_local MtvuWorker worker;
    return worker;
}

struct MtvuStats {
    using Clock = std::chrono::steady_clock;
    Clock::time_point reportAt = Clock::now();
    uint64_t jobs{}, kicks{}, bytes{}, wallNs{}, ownerSubmitNs{};
};

class MtvuRoundingScope {
    const int previous = std::fegetround();
    const bool changed = std::fesetround(FE_TOWARDZERO) == 0;

public:
    ~MtvuRoundingScope() {
        if (changed && previous != -1)
            std::fesetround(previous);
    }
};

inline MtvuStats& mtvuStats() {
    static thread_local MtvuStats stats;
    return stats;
}

inline void mtvuRecord(uint64_t kicks, uint64_t bytes, uint64_t wallNs, uint64_t ownerSubmitNs) {
    if (!measureNativePhases.load(std::memory_order_relaxed))
        return;

    auto& stats = mtvuStats();
    ++stats.jobs;
    stats.kicks += kicks;
    stats.bytes += bytes;
    stats.wallNs += wallNs;
    stats.ownerSubmitNs += ownerSubmitNs;

    const auto now = MtvuStats::Clock::now();
    if (now - stats.reportAt < std::chrono::seconds(2))
        return;

    std::fprintf(stderr, "[mtvu] jobs=%llu kicks=%llu bytes=%llu wall_ms=%.3f owner_submit_ms=%.3f\n",
        static_cast<unsigned long long>(stats.jobs),
        static_cast<unsigned long long>(stats.kicks),
        static_cast<unsigned long long>(stats.bytes),
        static_cast<double>(stats.wallNs) / 1'000'000.0,
        static_cast<double>(stats.ownerSubmitNs) / 1'000'000.0);
    stats = {};
    stats.reportAt = now;
}

template<class Memory, class Run>
void runMtvu(Memory& memory, Run&& execute) {
    if (!mtvuRequested()) {
        std::forward<Run>(execute)();
        return;
    }

    using Clock = std::chrono::steady_clock;
    const bool collect = measureNativePhases.load(std::memory_order_relaxed);
    const auto started = collect ? Clock::now() : Clock::time_point{};
    uint64_t kicks = 0, bytes = 0, ownerSubmitNs = 0;

    mtvuWorker().run(std::forward<Run>(execute),
        [&memory, &kicks, &bytes, &ownerSubmitNs, collect]
        (const uint8_t* data, uint32_t size, GsKickOrigin origin) {
            const MtvuRoundingScope rounding;
            const auto submitStarted = collect ? Clock::now() : Clock::time_point{};
            const NativePhaseTime timing(xgkickWallNanoseconds);
            caimVifTrace.kick(origin.submitPc, origin.vuAddress, data, size);
            GsKickOfferScope scope(data, size, origin);
            memory.submitGifPacket(GifPathId::Path1, data, size);
            if (collect) {
                ++kicks;
                bytes += size;
                ownerSubmitNs += static_cast<uint64_t>(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - submitStarted).count());
            }
        });

    if (collect) {
        const auto wallNs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - started).count());
        mtvuRecord(kicks, bytes, wallNs, ownerSubmitNs);
    }
}

} // namespace drakengard
