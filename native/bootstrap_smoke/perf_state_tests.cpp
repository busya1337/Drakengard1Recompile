#include "gs_cpu_phases.h"
#include "native_phase_time.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::fprintf(stderr, "check failed at line %d: %s\n", __LINE__, #condition); \
        std::abort(); \
    } \
} while (false)

int main() {
    using namespace drakengard;

    CHECK(perfOverlayLevel.load() == PerfOverlayLevel::Simple);
    PerfOverlayLevel parsed{};
    CHECK(parsePerfOverlayLevel("off", parsed) && parsed == PerfOverlayLevel::Off);
    CHECK(parsePerfOverlayLevel("simple", parsed) && parsed == PerfOverlayLevel::Simple);
    CHECK(parsePerfOverlayLevel("detailed", parsed) && parsed == PerfOverlayLevel::Detailed);
    CHECK(parsePerfOverlayLevel("profiler", parsed) && parsed == PerfOverlayLevel::Profiler);
    CHECK(!parsePerfOverlayLevel("Profiler", parsed));
    CHECK(perfOverlayLevelName(PerfOverlayLevel::Detailed) == "detailed");

    CHECK(configurePerfOverlay("off"));
    CHECK(!perfCpuPhaseCaptureRequested().load());
    CHECK(!perfNativePhaseCaptureRequested().load());
    CHECK(!perfGpuTimingRequested().load());
    CHECK(configurePerfOverlay("simple"));
    CHECK(!perfCpuPhaseCaptureRequested().load());
    CHECK(configurePerfOverlay("detailed"));
    CHECK(!perfNativePhaseCaptureRequested().load());
    const auto priorLevel = perfOverlayLevel.load();
    CHECK(!configurePerfOverlay("bad"));
    CHECK(perfOverlayLevel.load() == priorLevel);
    CHECK(!perfGpuTimingRequested().load());
    CHECK(cyclePerfOverlayLevel() == PerfOverlayLevel::Profiler);
    CHECK(perfCpuPhaseCaptureRequested().load());
    CHECK(perfNativePhaseCaptureRequested().load());
    CHECK(perfGpuTimingRequested().load());
    CHECK(cyclePerfOverlayLevel() == PerfOverlayLevel::Off);
    CHECK(cyclePerfOverlayLevel() == PerfOverlayLevel::Simple);
    CHECK(!perfGpuTimingRequested().load());

    const auto gpuBefore = perfGpuSnapshot();
    perfGpuRecordQuery(10);
    perfGpuRecordQuery(25);
    perfGpuRecordSubmit(100, 3, 2);
    perfGpuRecordUpload(64);
    perfGpuRecordReadback(32);
    perfGpuRecordQueryDrop();
    const auto gpu = perfGpuSnapshot();
    CHECK(gpu.queryTotalNs == gpuBefore.queryTotalNs + 35);
    CHECK(gpu.queryCount == gpuBefore.queryCount + 2);
    CHECK(gpu.queryMaxNs == (gpuBefore.queryMaxNs > 25 ? gpuBefore.queryMaxNs : 25));
    CHECK(gpu.submits == gpuBefore.submits + 1);
    CHECK(gpu.drawCommands == gpuBefore.drawCommands + 3);
    CHECK(gpu.dispatchBarriers == gpuBefore.dispatchBarriers + 2);
    CHECK(gpu.uploadBytes == gpuBefore.uploadBytes + 64 && gpu.uploadCalls == gpuBefore.uploadCalls + 1);
    CHECK(gpu.readbackBytes == gpuBefore.readbackBytes + 32 && gpu.readbackCalls == gpuBefore.readbackCalls + 1);
    CHECK(gpu.submitCpuNs == gpuBefore.submitCpuNs + 100);
    CHECK(gpu.queryDrops == gpuBefore.queryDrops + 1);

    configurePerfOverlay("off");
    const auto cpuBefore = gsCpuPhaseSnapshot();
    { GsCpuPhaseScope scope(GsCpuPhase::ProcessGifTotal); }
    CHECK(gsCpuPhaseSnapshot().calls[static_cast<unsigned>(GsCpuPhase::ProcessGifTotal)] ==
          cpuBefore.calls[static_cast<unsigned>(GsCpuPhase::ProcessGifTotal)]);
    configurePerfOverlay("profiler");
    { GsCpuPhaseScope scope(GsCpuPhase::ProcessGifTotal); }
    const auto cpuCaptured = gsCpuPhaseSnapshot();
    const auto phase = static_cast<unsigned>(GsCpuPhase::ProcessGifTotal);
    CHECK(cpuCaptured.calls[phase] == cpuBefore.calls[phase] + 1);
    configurePerfOverlay("off");
    { GsCpuPhaseScope scope(GsCpuPhase::ProcessGifTotal); }
    CHECK(gsCpuPhaseSnapshot().calls[phase] == cpuCaptured.calls[phase]);

    const auto nativePhase = static_cast<unsigned>(GsLatchPhase::Flush);
    const auto nativeBefore = gsLatchSnapshot()[nativePhase];
    measureGsLatchCall(GsLatchPhase::Flush, [] { std::this_thread::sleep_for(std::chrono::milliseconds(2)); });
    CHECK(gsLatchSnapshot()[nativePhase] == nativeBefore);
    configurePerfOverlay("profiler");
    measureGsLatchCall(GsLatchPhase::Flush, [] { std::this_thread::sleep_for(std::chrono::milliseconds(2)); });
    CHECK(gsLatchSnapshot()[nativePhase] > nativeBefore);
    configurePerfOverlay("off");
}
