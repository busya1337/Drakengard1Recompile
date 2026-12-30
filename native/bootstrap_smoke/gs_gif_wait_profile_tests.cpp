#include "gs_gif_worker.h"
#include "sampling_profiler.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>

class GS {};

namespace drakengard {
std::atomic<bool> gifProcessStarted{false};

void processGsGifPacketOnWorker(GS*, const uint8_t*, uint32_t) {
    gifProcessStarted.store(true, std::memory_order_release);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
}
}  // namespace drakengard

int main(int argc, char** argv) {
    if (argc != 2 || (std::strcmp(argv[1], "gated") != 0 && std::strcmp(argv[1], "ungated") != 0)) {
        std::fprintf(stderr, "usage: %s <gated|ungated>\n", argv[0]);
        return 2;
    }

    drakengard::profiling::setSampleGate(false);
    drakengard::profiling::openSampleGateOnPresentationLatch();
    const bool expectGate = std::strcmp(argv[1], "gated") == 0;
    if (drakengard::profiling::g_sampleGate.load(std::memory_order_relaxed) != expectGate) {
        std::fprintf(stderr, "presentation latch did not honor gated opt-in\n");
        return 1;
    }

    drakengard::measureNativePhases.store(true, std::memory_order_relaxed);
    GS gs;
    const auto worker = drakengard::getOrCreateGsGifWorker(&gs);
    const uint8_t packet = 0xa5;
    std::atomic<bool> attempted{false};
    std::unique_lock submission(worker->submissionMutex());
    std::thread submitter([&] {
        attempted.store(true, std::memory_order_release);
        drakengard::enqueueGsGifPacket(&gs, &packet, sizeof(packet));
    });
    const auto attemptDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (!attempted.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < attemptDeadline)
        std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    submission.unlock();
    submitter.join();

    const auto workDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (!drakengard::gifProcessStarted.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < workDeadline)
        std::this_thread::yield();
    drakengard::drainGsGifWorker(&gs);
    drakengard::shutdownGsGifWorker(&gs);

    const drakengard::GsGifWaitSnapshot waits{};
    if (waits.submissionLockWaitCount == 0 || waits.submissionLockWaitNanoseconds < 10'000'000 ||
        waits.drainWaitCount == 0 || waits.drainWaitNanoseconds < 50'000'000) {
        std::fprintf(stderr, "GIF exclusive waits were not measured: submit=%llu/%lldns drain=%llu/%lldns\n",
                     static_cast<unsigned long long>(waits.submissionLockWaitCount),
                     static_cast<long long>(waits.submissionLockWaitNanoseconds),
                     static_cast<unsigned long long>(waits.drainWaitCount),
                     static_cast<long long>(waits.drainWaitNanoseconds));
        return 1;
    }

    std::printf("GIF wait profiling passed: submit=%llu/%lldns drain=%llu/%lldns\n",
                static_cast<unsigned long long>(waits.submissionLockWaitCount),
                static_cast<long long>(waits.submissionLockWaitNanoseconds),
                static_cast<unsigned long long>(waits.drainWaitCount),
                static_cast<long long>(waits.drainWaitNanoseconds));
    return 0;
}
