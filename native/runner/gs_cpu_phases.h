#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>

#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
#include <intrin.h>
#elif defined(__i386__) || defined(__x86_64__)
#include <x86intrin.h>
#endif

namespace drakengard {

// DRAKENGARD_GS_CPU_PROFILE=1 enables phase timing. Disabled scopes cost one bool test.
inline const bool gsCpuPhaseEnabled = [] {
    const char* value = std::getenv("DRAKENGARD_GS_CPU_PROFILE");
    return value && std::strcmp(value, "1") == 0;
}();

inline uint64_t gsCpuPhaseNow() noexcept {
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
    return __rdtsc();
#elif defined(__i386__) || defined(__x86_64__)
    return __rdtsc();
#else
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}

// Calibrated once on the first enabled scope, before that scope starts timing.
inline double gsCpuPhaseNsPerTick() noexcept {
    static const double value = [] {
        const auto start = std::chrono::steady_clock::now();
        const uint64_t startTicks = gsCpuPhaseNow();
        while (std::chrono::steady_clock::now() - start < std::chrono::milliseconds(20)) {}
        const uint64_t endTicks = gsCpuPhaseNow();
        const auto elapsed = std::chrono::steady_clock::now() - start;
        return endTicks > startTicks
            ? std::chrono::duration<double, std::nano>(elapsed).count() / static_cast<double>(endTicks - startTicks)
            : 1.0;
    }();
    return value;
}

// Keep the list and the scope call sites in sync. Self time excludes nested phases.
enum class GsCpuPhase : unsigned {
    ProcessGifTotal, // GS::processGIFPacket, including the state lock wait
    ProcessLock,     // m_stateMutex acquisition in processGIFPacket
    ParseTag,        // packed GIF tag branch, excluding nested register writes
    TagSetup,        // whole tag loop body: tag decode, regs[] extraction, nested branches
    Reglist,         // reglist GIF tag branch, excluding nested register writes
    WritePacked,     // packed register writes (writeRegisterPacked and inline fast path)
    WriteUnlocked,   // writeRegisterUnlocked, reached from reglist and packed A+D paths
    ImageUpload,     // tryProcessNativeImageUploadPacket at the top of processGIFPacket
    ImageData,       // processImageData for GIF_FMT_IMAGE packets
    VertexKick,
    BuildBatch,
    BridgeSubmit,    // gpuBridge.submit, after its queue lock
    GpuDraw,
    GpuCommandBuild, // command fields and tail of gpuDraw
    GpuFootprint,
    GpuFlushCheck,
    GpuFlush,        // runs on the caller; the draw FIFO worker's own phases are merged in
    UploadObserve,   // gpuBridge.observeUpload in UploadImageImmediate
    UploadBefore,    // gpuBridge.beforeUpload in UploadImageImmediate
    UploadPublish,   // publishPages inside beforeUpload, nested in UploadBefore
    UploadMark,      // markClutPagesRect in UploadImageImmediate
    UploadReplay,    // gsFrameReplayCapture.imageUpload
    UploadCopy,      // pixel copy from the upload point to the end of the function
    Count
};
inline constexpr unsigned gsCpuPhaseCount = static_cast<unsigned>(GsCpuPhase::Count);
inline constexpr const char* gsCpuPhaseNames[gsCpuPhaseCount] = {
    "processGifTotal", "processLock", "parseTag", "tagSetup", "reglist", "writePacked", "writeUnlocked", "imageUpload", "imageData", "vertexKick", "buildBatch", "bridgeSubmit",
    "gpuDraw", "gpuCommandBuild", "gpuFootprint", "gpuFlushCheck", "gpuFlush",
    "uploadObserve", "uploadBefore", "uploadPublish", "uploadMark", "uploadReplay", "uploadCopy"};

inline std::atomic<uint64_t> gsCpuSelfTicks[gsCpuPhaseCount]{};
inline std::atomic<uint64_t> gsCpuInclTicks[gsCpuPhaseCount]{};
inline std::atomic<uint64_t> gsCpuCalls[gsCpuPhaseCount]{};
inline std::atomic<uint64_t> gsCpuWindowStart{};
inline std::atomic<uint64_t> gsCpuNextReport{};

class GsCpuPhaseScope;
inline thread_local GsCpuPhaseScope* gsCpuPhaseActive = nullptr;

// Prints one line per window (about 1 s) and resets the counters. Counters are
// swapped one by one, so a line can split a scope that ends during the swap.
inline void gsCpuPhaseMaybeReport(uint64_t now) {
    const double nsPerTick = gsCpuPhaseNsPerTick();
    const uint64_t windowTicks = static_cast<uint64_t>(1e9 / nsPerTick);
    uint64_t due = gsCpuNextReport.load();
    if (due == 0) {
        gsCpuWindowStart.store(now);
        gsCpuNextReport.store(now + windowTicks);
        return;
    }
    if (now < due || !gsCpuNextReport.compare_exchange_strong(due, now + windowTicks))
        return;
    const uint64_t start = gsCpuWindowStart.exchange(now);
    char line[4096];
    int length = std::snprintf(line, sizeof(line), "[gs-cpu-phases] window_ms=%.3f",
                               static_cast<double>(now - start) * nsPerTick / 1e6);
    for (unsigned i = 0; i < gsCpuPhaseCount && length > 0 && static_cast<size_t>(length) < sizeof(line); ++i) {
        const double self = static_cast<double>(gsCpuSelfTicks[i].exchange(0)) * nsPerTick / 1e6;
        const double incl = static_cast<double>(gsCpuInclTicks[i].exchange(0)) * nsPerTick / 1e6;
        const unsigned long long calls = gsCpuCalls[i].exchange(0);
        length += std::snprintf(line + length, sizeof(line) - static_cast<size_t>(length),
                                " %s=self:%.3f,incl:%.3f,n:%llu", gsCpuPhaseNames[i], self, incl, calls);
    }
    std::cerr << line << '\n';
}

class GsCpuPhaseScope {
public:
    explicit GsCpuPhaseScope(GsCpuPhase phase) noexcept : m_phase(static_cast<unsigned>(phase)) {
        if (!gsCpuPhaseEnabled) return;
        gsCpuPhaseNsPerTick();
        m_parent = gsCpuPhaseActive;
        gsCpuPhaseActive = this;
        m_sampled = true;
        m_start = gsCpuPhaseNow();
    }
    GsCpuPhaseScope(const GsCpuPhaseScope&) = delete;
    GsCpuPhaseScope& operator=(const GsCpuPhaseScope&) = delete;
    ~GsCpuPhaseScope() {
        if (!m_sampled) return;
        const uint64_t end = gsCpuPhaseNow();
        const uint64_t elapsed = end - m_start;
        gsCpuPhaseActive = m_parent;
        if (m_parent) m_parent->m_children += elapsed;
        const uint64_t self = elapsed > m_children ? elapsed - m_children : 0;
        gsCpuSelfTicks[m_phase].fetch_add(self, std::memory_order_relaxed);
        gsCpuInclTicks[m_phase].fetch_add(elapsed, std::memory_order_relaxed);
        gsCpuCalls[m_phase].fetch_add(1, std::memory_order_relaxed);
        gsCpuPhaseMaybeReport(end);
    }

private:
    GsCpuPhaseScope* m_parent{};
    uint64_t m_start{};
    uint64_t m_children{};
    unsigned m_phase{};
    bool m_sampled{};
};

}
