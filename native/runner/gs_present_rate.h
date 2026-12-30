#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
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

class GsPresentRate {
public:
    using Clock = std::chrono::steady_clock;

    enum class Mode : std::size_t { Live, HostProgressive, HostTick, Count };

    struct Observation {
        Mode mode;
        uint64_t request;
        uint64_t source;
    };

    struct Report {
        double requestFps{};
        double sourceFps{};
        uint64_t repeatedSources{};
        std::optional<double> frameMsP50;
        std::optional<double> frameMsP95;
        std::optional<double> frameMsMax;
    };

    std::optional<Report> observe(Clock::time_point now, std::optional<Observation> observation) {
        if (!started) {
            windowStart = now;
            started = true;
        }

        if (observation) {
            auto& state = modes[static_cast<std::size_t>(observation->mode)];
            if ((!state.lastRequest || observation->request > *state.lastRequest) &&
                (!state.lastSource || observation->source >= *state.lastSource)) {
                state.lastRequest = observation->request;
                ++requests;
                if (state.lastSource && observation->source == *state.lastSource) {
                    ++repeatedSources;
                } else {
                    state.lastSource = observation->source;
                    ++sources;
                    if (lastFresh && now > *lastFresh) {
                        const auto ms = std::chrono::duration<double, std::milli>(now - *lastFresh).count();
                        // shortcut: retain only the latest 128 intervals per window; increase capacity if high-rate windows need full-window percentiles.
                        intervals[intervalCount % intervals.size()] = ms;
                        ++intervalCount;
                    }
                    lastFresh = now;
                }
            }
        }

        const double seconds = std::chrono::duration<double>(now - windowStart).count();
        if (seconds < 1.0) return std::nullopt;

        Report report;
        report.requestFps = requests / seconds;
        report.sourceFps = sources / seconds;
        report.repeatedSources = repeatedSources;
        const auto count = static_cast<std::size_t>(std::min<uint64_t>(intervalCount, intervals.size()));
        if (count) {
            std::sort(intervals.begin(), intervals.begin() + count);
            const auto percentile = [count](std::size_t percent) {
                return (count * percent + 99) / 100 - 1;
            };
            report.frameMsP50 = intervals[percentile(50)];
            report.frameMsP95 = intervals[percentile(95)];
            report.frameMsMax = intervals[count - 1];
        }
        requests = sources = repeatedSources = intervalCount = 0;
        windowStart = now;
        return report;
    }

private:
    struct ModeState {
        std::optional<uint64_t> lastRequest;
        std::optional<uint64_t> lastSource;
    };

    std::array<ModeState, static_cast<std::size_t>(Mode::Count)> modes{};
    std::array<double, 128> intervals{};
    Clock::time_point windowStart{};
    std::optional<Clock::time_point> lastFresh;
    uint64_t requests{}, sources{}, repeatedSources{}, intervalCount{};
    bool started{};
};

}
