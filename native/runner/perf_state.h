#pragma once

#include "../config/PerfOverlayConfig.h"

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
        dispatchBarriers{}, uploadBytes{}, readbackBytes{}, uploadCalls{}, readbackCalls{}, submitCpuNs{};
};

namespace perf_detail {
struct PerfGpuCounters {
    std::atomic<uint64_t> queryTotalNs{}, queryCount{}, queryMaxNs{}, submits{}, drawCommands{},
        dispatchBarriers{}, uploadBytes{}, readbackBytes{}, uploadCalls{}, readbackCalls{}, submitCpuNs{};
};
inline PerfGpuCounters gpuCounters;
}

inline PerfGpuSnapshot perfGpuSnapshot() noexcept {
    const auto& c = perf_detail::gpuCounters;
    return {
        c.queryTotalNs.load(std::memory_order_relaxed), c.queryCount.load(std::memory_order_relaxed),
        c.queryMaxNs.load(std::memory_order_relaxed), c.submits.load(std::memory_order_relaxed),
        c.drawCommands.load(std::memory_order_relaxed), c.dispatchBarriers.load(std::memory_order_relaxed),
        c.uploadBytes.load(std::memory_order_relaxed), c.readbackBytes.load(std::memory_order_relaxed),
        c.uploadCalls.load(std::memory_order_relaxed), c.readbackCalls.load(std::memory_order_relaxed),
        c.submitCpuNs.load(std::memory_order_relaxed)
    };
}

inline void perfGpuRecordQuery(uint64_t ns) noexcept {
    auto& c = perf_detail::gpuCounters;
    c.queryTotalNs.fetch_add(ns, std::memory_order_relaxed);
    c.queryCount.fetch_add(1, std::memory_order_relaxed);
    uint64_t max = c.queryMaxNs.load(std::memory_order_relaxed);
    while (max < ns && !c.queryMaxNs.compare_exchange_weak(max, ns, std::memory_order_relaxed)) {}
}
inline void perfGpuRecordSubmit(uint64_t cpuNs, uint64_t draws, uint64_t barriers) noexcept {
    auto& c = perf_detail::gpuCounters;
    c.submits.fetch_add(1, std::memory_order_relaxed);
    c.drawCommands.fetch_add(draws, std::memory_order_relaxed);
    c.dispatchBarriers.fetch_add(barriers, std::memory_order_relaxed);
    c.submitCpuNs.fetch_add(cpuNs, std::memory_order_relaxed);
}
inline void perfGpuRecordUpload(uint64_t bytes) noexcept {
    perf_detail::gpuCounters.uploadBytes.fetch_add(bytes, std::memory_order_relaxed);
    perf_detail::gpuCounters.uploadCalls.fetch_add(1, std::memory_order_relaxed);
}
inline void perfGpuRecordReadback(uint64_t bytes) noexcept {
    perf_detail::gpuCounters.readbackBytes.fetch_add(bytes, std::memory_order_relaxed);
    perf_detail::gpuCounters.readbackCalls.fetch_add(1, std::memory_order_relaxed);
}

} // namespace drakengard
