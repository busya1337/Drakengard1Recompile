#pragma once

#include "../config/PerfOverlayConfig.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string_view>

namespace drakengard {

enum class PerfOverlayLevel { Off = 0, Simple = 1, Detailed = 2, Profiler = 3 };

inline std::atomic<PerfOverlayLevel> perfOverlayLevel{PerfOverlayLevel::Simple};
inline std::atomic<bool> perfCpuPhaseCaptureRequestedFlag{false};
inline std::atomic<bool> perfNativePhaseCaptureRequestedFlag{false};
inline std::atomic<bool> perfGpuTimingRequestedFlag{false};

inline std::atomic<bool>& perfCpuPhaseCaptureRequested() noexcept {
    return perfCpuPhaseCaptureRequestedFlag;
}
inline std::atomic<bool>& perfNativePhaseCaptureRequested() noexcept {
    return perfNativePhaseCaptureRequestedFlag;
}
inline std::atomic<bool>& perfGpuTimingRequested() noexcept {
    return perfGpuTimingRequestedFlag;
}

inline bool parsePerfOverlayLevel(std::string_view value, PerfOverlayLevel& level) noexcept {
    if (!config::validPerfOverlay(value)) return false;
    if (value == "off") level = PerfOverlayLevel::Off;
    else if (value == "simple") level = PerfOverlayLevel::Simple;
    else if (value == "detailed") level = PerfOverlayLevel::Detailed;
    else level = PerfOverlayLevel::Profiler;
    return true;
}

inline constexpr std::string_view perfOverlayLevelName(PerfOverlayLevel level) noexcept {
    switch (level) {
    case PerfOverlayLevel::Off: return "off";
    case PerfOverlayLevel::Simple: return "simple";
    case PerfOverlayLevel::Detailed: return "detailed";
    case PerfOverlayLevel::Profiler: return "profiler";
    }
    return "off";
}

inline void setPerfOverlayLevel(PerfOverlayLevel level) noexcept {
    perfOverlayLevel.store(level, std::memory_order_relaxed);
    const bool capture = level == PerfOverlayLevel::Profiler;
    perfCpuPhaseCaptureRequested().store(capture, std::memory_order_relaxed);
    perfNativePhaseCaptureRequested().store(capture, std::memory_order_relaxed);
    perfGpuTimingRequested().store(capture, std::memory_order_relaxed);
}

inline bool configurePerfOverlay(std::string_view value) noexcept {
    PerfOverlayLevel level;
    if (!parsePerfOverlayLevel(value, level)) return false;
    setPerfOverlayLevel(level);
    return true;
}

inline PerfOverlayLevel cyclePerfOverlayLevel() noexcept {
    const auto current = perfOverlayLevel.load(std::memory_order_relaxed);
    const auto next = static_cast<PerfOverlayLevel>((static_cast<unsigned>(current) + 1) % 4);
    setPerfOverlayLevel(next);
    return next;
}

struct PerfGpuSnapshot {
    uint64_t queryTotalNs{}, queryCount{}, queryMaxNs{}, submits{}, drawCommands{},
        dispatchBarriers{}, uploadBytes{}, readbackBytes{}, uploadCalls{}, readbackCalls{}, submitCpuNs{}, queryDrops{};
};

namespace perf_detail {
struct PerfGpuCounters {
    std::atomic_flag lock = ATOMIC_FLAG_INIT;
    uint64_t queryTotalNs{}, queryCount{}, queryMaxNs{}, submits{}, drawCommands{},
        dispatchBarriers{}, uploadBytes{}, readbackBytes{}, uploadCalls{}, readbackCalls{}, submitCpuNs{}, queryDrops{};
};
inline PerfGpuCounters gpuCounters;
struct PerfGpuLock {
    PerfGpuCounters& counters;
    explicit PerfGpuLock(PerfGpuCounters& c) noexcept : counters(c) {
        while (counters.lock.test_and_set(std::memory_order_acquire)) {}
    }
    ~PerfGpuLock() { counters.lock.clear(std::memory_order_release); }
};
}

inline PerfGpuSnapshot perfGpuSnapshot() noexcept {
    auto& c = perf_detail::gpuCounters;
    perf_detail::PerfGpuLock lock(c);
    return {
        c.queryTotalNs, c.queryCount, c.queryMaxNs, c.submits, c.drawCommands, c.dispatchBarriers,
        c.uploadBytes, c.readbackBytes, c.uploadCalls, c.readbackCalls, c.submitCpuNs, c.queryDrops
    };
}

inline void perfGpuRecordQuery(uint64_t ns) noexcept {
    auto& c = perf_detail::gpuCounters;
    perf_detail::PerfGpuLock lock(c);
    c.queryTotalNs += ns;
    ++c.queryCount;
    c.queryMaxNs = std::max(c.queryMaxNs, ns);
}
inline void perfGpuRecordSubmit(uint64_t cpuNs, uint64_t draws, uint64_t barriers) noexcept {
    auto& c = perf_detail::gpuCounters;
    perf_detail::PerfGpuLock lock(c);
    ++c.submits; c.drawCommands += draws; c.dispatchBarriers += barriers; c.submitCpuNs += cpuNs;
}
inline void perfGpuRecordUpload(uint64_t bytes) noexcept {
    auto& c = perf_detail::gpuCounters;
    perf_detail::PerfGpuLock lock(c);
    c.uploadBytes += bytes; ++c.uploadCalls;
}
inline void perfGpuRecordReadback(uint64_t bytes) noexcept {
    auto& c = perf_detail::gpuCounters;
    perf_detail::PerfGpuLock lock(c);
    c.readbackBytes += bytes; ++c.readbackCalls;
}
inline void perfGpuRecordQueryDrop() noexcept {
    auto& c = perf_detail::gpuCounters;
    perf_detail::PerfGpuLock lock(c);
    ++c.queryDrops;
}

} // namespace drakengard
