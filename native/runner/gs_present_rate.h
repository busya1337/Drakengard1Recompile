#pragma once

#include <chrono>
#include <atomic>
#include <cstdint>
#include <optional>

namespace drakengard {

inline std::atomic<int>& liveFpsValue() {
    static std::atomic<int> value{-1};
    return value;
}

inline std::atomic<bool>& liveFpsOverlayHidden() {
    static std::atomic<bool> value{false};
    return value;
}

// Counts changes of the GS tick submitted to the window. Repeated host swaps
// of the same GS tick do not increment the count.
class GsPresentRate {
public:
    using Clock = std::chrono::steady_clock;
    std::optional<double> observe(Clock::time_point now, std::optional<uint64_t> tick) {
        if (!started) { start = now; started = true; }
        // GS ticks advance monotonically within a presenter lifetime. Ignore
        // stale/out-of-order observations; a new presenter starts a new epoch.
        if (tick && (!lastTick || *tick > *lastTick)) {
            lastTick = tick;
            ++count;
        }
        const double seconds = std::chrono::duration<double>(now - start).count();
        if (seconds < 1.0) return std::nullopt;
        const double rate = count / seconds;
        count = 0;
        start = now;
        return rate;
    }
private:
    Clock::time_point start{};
    std::optional<uint64_t> lastTick;
    uint64_t count{};
    bool started{};
};

}
