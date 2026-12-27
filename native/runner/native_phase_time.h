#pragma once

#include "perf_state.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <array>
#include <mutex>
#include <utility>

namespace drakengard {

inline std::atomic<bool> measureNativePhases{false};
inline std::atomic<int64_t> iopWallNanoseconds{0};
inline std::atomic<int64_t> vif1WallNanoseconds{0};
inline std::atomic<int64_t> vu1WallNanoseconds{0};
inline std::atomic<int64_t> xgkickWallNanoseconds{0};
inline std::atomic<int64_t> latchWallNanoseconds{0};

class NativePhaseTime {
    using Clock = std::chrono::steady_clock;
    std::atomic<int64_t>& counter;
    Clock::time_point started;

public:
    explicit NativePhaseTime(std::atomic<int64_t>& counter, bool applicable = true) noexcept
        : counter(counter), started(applicable && (measureNativePhases.load(std::memory_order_relaxed) ||
              perfNativePhaseCaptureRequested().load(std::memory_order_relaxed))
              ? Clock::now() : Clock::time_point{}) {}
    NativePhaseTime(const NativePhaseTime&) = delete;
    NativePhaseTime& operator=(const NativePhaseTime&) = delete;

    ~NativePhaseTime() {
        if (started == Clock::time_point{}) return;
        const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - started);
        counter.fetch_add(elapsed.count(), std::memory_order_relaxed);
    }
};

enum class GsLatchPhase : unsigned {
    StateWait, BackendWait, Flush, Sync, BackendPresent, SnapshotWait,
    SnapshotBarrier, SnapshotCopy, SnapshotInitialize, Scanout, Publish, PublishWait, Drain, Count
};
inline constexpr std::array<const char*, static_cast<unsigned>(GsLatchPhase::Count)> gsLatchPhaseNames{
    "state_wait", "backend_wait", "flush", "sync", "backend_present", "snapshot_wait",
    "snapshot_barrier", "snapshot_copy", "snapshot_initialize", "scanout", "publish", "publish_wait", "drain"
};
inline std::array<std::atomic<int64_t>, gsLatchPhaseNames.size()> gsLatchPhaseNs{};
inline auto& gsLatchCounter(GsLatchPhase phase) noexcept {
    return gsLatchPhaseNs[static_cast<unsigned>(phase)];
}
template<class Mutex> class GsLatchLock {
    std::unique_lock<Mutex> lock;
public:
    GsLatchLock(Mutex& mutex, GsLatchPhase phase) : lock(mutex, std::defer_lock) {
        const NativePhaseTime timing(gsLatchCounter(phase));
        lock.lock();
    }
};
template<class F> decltype(auto) measureGsLatchCall(GsLatchPhase phase, F&& call) {
    const NativePhaseTime timing(gsLatchCounter(phase));
    return std::forward<F>(call)();
}
inline auto gsLatchSnapshot() noexcept {
    std::array<int64_t, gsLatchPhaseNames.size()> result{};
    for (unsigned i=0;i<result.size();++i) result[i]=gsLatchPhaseNs[i].load(std::memory_order_relaxed);
    return result;
}

struct NativePhaseSnapshot {
    int64_t iop = iopWallNanoseconds.load(std::memory_order_relaxed);
    int64_t vif1 = vif1WallNanoseconds.load(std::memory_order_relaxed);
    int64_t vu1 = vu1WallNanoseconds.load(std::memory_order_relaxed);
    int64_t xgkick = xgkickWallNanoseconds.load(std::memory_order_relaxed);
    int64_t latch = latchWallNanoseconds.load(std::memory_order_relaxed);
};

}
