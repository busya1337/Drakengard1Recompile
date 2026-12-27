#pragma once

#include "perf_metrics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace drakengard {
enum class PerfBarKind {
    CpuSelf, CpuInclusive, CpuCalls, Native, Latch, GpuQuery, SubmitCpu,
    GpuSubmits, GpuDraws, GpuBarriers, Upload, Readback, Fps, FrameTotal, UiDraw, Present, Other
};
enum class PerfBarUnit { Milliseconds, Count, MegabytesPerSecond, CallsPerSecond };
struct PerfBarRgb { uint8_t r, g, b; };
struct PerfBarScales { double milliseconds{}, count{}, megabytesPerSecond{}, callsPerSecond{}, fps{}, frameMilliseconds{}, framePhaseMilliseconds{}; };

constexpr PerfBarRgb perfBarColor(PerfBarKind kind) {
    switch (kind) {
    case PerfBarKind::CpuSelf: return {45, 205, 225};
    case PerfBarKind::CpuInclusive: return {65, 125, 245};
    case PerfBarKind::CpuCalls: return {245, 180, 55};
    case PerfBarKind::Native: return {35, 185, 155};
    case PerfBarKind::Latch: return {245, 125, 45};
    case PerfBarKind::GpuQuery: return {165, 100, 235};
    case PerfBarKind::SubmitCpu: return {225, 75, 190};
    case PerfBarKind::GpuSubmits: return {65, 175, 245};
    case PerfBarKind::GpuDraws: return {145, 220, 65};
    case PerfBarKind::GpuBarriers: return {235, 210, 55};
    case PerfBarKind::Upload: return {55, 205, 100};
    case PerfBarKind::Readback: return {245, 105, 100};
    case PerfBarKind::Fps: return {255, 255, 255};
    case PerfBarKind::FrameTotal: return {255, 145, 210};
    case PerfBarKind::UiDraw: return {130, 220, 255};
    case PerfBarKind::Present: return {190, 255, 120};
    case PerfBarKind::Other: return {190, 165, 255};
    }
    return {255, 255, 255};
}
inline double perfBarDisplayedValue(double value, int decimals) {
    const double scale = std::pow(10.0, decimals);
    return std::round(value * scale) / scale;
}
inline int perfBarWidth(double displayedValue, double unitMax, int trackWidth) {
    if (displayedValue <= 0 || unitMax <= 0 || trackWidth <= 0) return 0;
    return std::clamp(static_cast<int>(trackWidth * displayedValue / unitMax), 0, trackWidth);
}
inline PerfBarScales perfBarScales(const PerfOverlaySnapshot& s) {
    PerfBarScales m;
    auto ms = [&](double v) { m.milliseconds = std::max(m.milliseconds, perfBarDisplayedValue(v, 2)); };
    auto count = [&](double v) { m.count = std::max(m.count, perfBarDisplayedValue(v, 1)); };
    auto frame = [&](double v) { m.frameMilliseconds = std::max(m.frameMilliseconds, perfBarDisplayedValue(v, 2)); };
    auto framePhase = [&](double v) { m.framePhaseMilliseconds = std::max(m.framePhaseMilliseconds, perfBarDisplayedValue(v, 2)); };
    for (std::size_t i = 0; i < s.cpuSelfMsPerFrame.size(); ++i) {
        ms(s.cpuSelfMsPerFrame[i]); ms(s.cpuInclMsPerFrame[i]);
        m.count = std::max(m.count, perfBarDisplayedValue(double(s.cpuCallsPerFrame[i]), 0));
    }
    for (double v : s.nativeMsPerFrame) ms(v);
    for (double v : s.latchMsPerFrame) ms(v);
    ms(s.gpuAvgQueryMs); ms(s.gpuMsPerFrame); ms(s.submitCpuMsPerFrame);
    m.fps = std::max(perfBarDisplayedValue(s.gsFps, 1), perfBarDisplayedValue(s.uiFps, 1));
    frame(s.frameAvgMs); frame(s.frameMaxMs);
    framePhase(s.uploadMs); framePhase(s.drawMs); framePhase(s.presentMs); framePhase(s.otherMs);
    // Lifetime max is an outlier by design; keep current-frame bars scaled to current work.
    count(s.gpuSubmitsPerFrame); count(s.gpuDrawsPerFrame); count(s.gpuBarriersPerFrame);
    m.megabytesPerSecond = std::max(perfBarDisplayedValue(s.uploadMBps, 2),
                                    perfBarDisplayedValue(s.readbackMBps, 2));
    m.callsPerSecond = std::max(perfBarDisplayedValue(s.uploadCallsPerSecond, 1),
                                perfBarDisplayedValue(s.readbackCallsPerSecond, 1));
    return m;
}
inline double perfBarScale(const PerfBarScales& scales, PerfBarUnit unit) {
    switch (unit) {
    case PerfBarUnit::Milliseconds: return scales.milliseconds;
    case PerfBarUnit::Count: return scales.count;
    case PerfBarUnit::MegabytesPerSecond: return scales.megabytesPerSecond;
    case PerfBarUnit::CallsPerSecond: return scales.callsPerSecond;
    }
    return 0;
}
} // namespace drakengard
