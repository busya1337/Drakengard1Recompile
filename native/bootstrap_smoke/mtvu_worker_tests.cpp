#include "gs_path1_capture.h"
#include "mtvu_worker.h"
#include "vif1_worker.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
void check(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

drakengard::GsKickOrigin originFor(uint32_t sequence) {
    return {true, 0x1000u + sequence, 0x2000u + sequence, 12u + sequence % 49u,
            0x100000000ull + sequence, 0x200000000ull + sequence};
}

uint8_t payloadByte(uint32_t sequence, size_t index) {
    return static_cast<uint8_t>(sequence * 31u + index * 7u);
}

bool sameOrigin(const drakengard::GsKickOrigin& a, const drakengard::GsKickOrigin& b) {
    return a.known == b.known && a.submitPc == b.submitPc && a.vuAddress == b.vuAddress &&
           a.bytes == b.bytes && a.issueCycle == b.issueCycle && a.submitCycle == b.submitCycle;
}

void checkKick(const uint8_t* data, uint32_t bytes, drakengard::GsKickOrigin origin,
               uint32_t sequence) {
    const uint32_t expectedBytes = 12u + sequence % 49u;
    check(bytes == expectedBytes, "MTVU packet size/order mismatch");
    check(sameOrigin(origin, originFor(sequence)), "MTVU origin/order mismatch");
    for (size_t i = 0; i < bytes; ++i)
        check(data[i] == payloadByte(sequence, i), "MTVU payload was not copied");
}

void persistentWorkerAndBurst() {
    drakengard::MtvuWorker worker;
    const auto caller = std::this_thread::get_id();
    check(drakengard::mtvuProducer == nullptr, "MTVU TLS leaked onto caller before run");
    std::thread::id producerId;
    unsigned consumed = 0;

    worker.run([&] {
        check(drakengard::mtvuProducer == &worker, "MTVU producer TLS not set");
        producerId = std::this_thread::get_id();
        check(producerId != caller, "MTVU execute ran on caller");
    }, [&](const uint8_t*, uint32_t, drakengard::GsKickOrigin) {
        ++consumed;
        check(drakengard::mtvuProducer == nullptr, "MTVU producer TLS leaked into consume");
    });
    check(consumed == 0, "MTVU zero-kick run consumed a packet");
    check(drakengard::mtvuProducer == nullptr, "MTVU TLS leaked after empty run");

    constexpr uint32_t packetCount = 300;
    consumed = 0;
    worker.run([&] {
        check(drakengard::mtvuProducer == &worker, "MTVU producer TLS missing on reuse");
        check(std::this_thread::get_id() == producerId, "MTVU did not reuse its worker thread");
        std::array<uint8_t, 64> packet{};
        for (uint32_t sequence = 0; sequence < packetCount; ++sequence) {
            const uint32_t bytes = 12u + sequence % 49u;
            for (size_t i = 0; i < bytes; ++i) packet[i] = payloadByte(sequence, i);
            drakengard::mtvuProducer->emit(packet.data(), bytes, originFor(sequence));
            packet.fill(0xEE);
        }
    }, [&](const uint8_t* data, uint32_t bytes, drakengard::GsKickOrigin origin) {
        check(drakengard::mtvuProducer == nullptr, "MTVU TLS leaked into burst consume");
        checkKick(data, bytes, origin, consumed++);
    });
    check(consumed == packetCount, "MTVU burst lost or duplicated packets");
    check(drakengard::mtvuProducer == nullptr, "MTVU TLS leaked after burst");
    const auto stats = worker.stats();
    if (stats.enabled)
        check(stats.runs == 2 && stats.kicks == packetCount &&
                  stats.maxQueueDepth > 0 && stats.maxQueueDepth <= 8,
              "MTVU worker statistics did not track runs, kicks and bounded queue depth");
}

void alternatingEmptyAndSingleKickStress() {
    drakengard::MtvuWorker worker;
    for (uint32_t id = 0; id < 10000; ++id) {
        const bool hasKick = (id & 1u) != 0;
        const std::array<uint8_t, 4> packet{
            static_cast<uint8_t>(id), static_cast<uint8_t>(id >> 8),
            static_cast<uint8_t>(id >> 16), static_cast<uint8_t>(id >> 24)};
        const drakengard::GsKickOrigin expectedOrigin{
            true, 0x3000u + id, 0x4000u + id, 4,
            0x300000000ull + id, 0x400000000ull + id};
        unsigned consumed = 0;
        worker.run([&] {
            if (hasKick) drakengard::mtvuProducer->emit(packet.data(), packet.size(), expectedOrigin);
        }, [&](const uint8_t* data, uint32_t bytes, drakengard::GsKickOrigin origin) {
            ++consumed;
            check(hasKick && bytes == packet.size() &&
                      std::equal(packet.begin(), packet.end(), data) &&
                      sameOrigin(origin, expectedOrigin),
                  "MTVU alternating run delivered a stale or incorrect kick");
        });
        check(consumed == (hasKick ? 1u : 0u),
              "MTVU alternating run returned with an incorrect kick count");
    }
}

void producerConsumerOverlap() {
    drakengard::MtvuWorker worker;
    std::mutex mutex;
    std::condition_variable changed;
    bool consumed = false;
    bool producerWaiting = false;
    std::thread::id producer;
    const std::array<uint8_t, 4> packet{1, 2, 3, 4};

    worker.run([&] {
        producer = std::this_thread::get_id();
        std::unique_lock lock(mutex);
        producerWaiting = true;
        changed.notify_all();
        drakengard::mtvuProducer->emit(packet.data(), packet.size(), {});
        changed.wait(lock, [&] { return consumed; });
    }, [&](const uint8_t* data, uint32_t bytes, drakengard::GsKickOrigin) {
        const bool differentThread = std::this_thread::get_id() != producer;
        const bool packetMatches = bytes == packet.size() && std::equal(packet.begin(), packet.end(), data);
        bool producerWasWaiting;
        {
            std::lock_guard lock(mutex);
            producerWasWaiting = producerWaiting;
            consumed = true;
            changed.notify_all();
        }
        check(differentThread, "MTVU consume ran on producer");
        check(packetMatches, "MTVU overlap packet mismatch");
        check(producerWasWaiting, "MTVU producer was not waiting for consumer");
    });
    check(consumed, "MTVU consumer did not release producer");
    const auto stats = worker.stats();
    if (stats.enabled)
        check(stats.overlapKicks > 0 && stats.overlapNs > 0,
              "MTVU worker statistics missed producer/consumer overlap");
}

void maximumPacketAndOversizeRejection() {
    drakengard::MtvuWorker worker;
    constexpr uint32_t maxBytes = 65536;
    std::vector<uint8_t> packet(maxBytes + 1, 0x5A);
    const drakengard::GsKickOrigin origin{true, 1, 2, maxBytes, 3, 4};
    const drakengard::GsKickOrigin emptyOrigin{true, 5, 6, 0, 7, 8};
    bool gotEmptyPacket = false;
    bool gotPacket = false;
    worker.run([&] {
        bool rejectedOversize = false;
        try {
            drakengard::mtvuProducer->emit(packet.data(), maxBytes + 1, origin);
        } catch (const std::length_error&) {
            rejectedOversize = true;
        }
        check(rejectedOversize, "MTVU accepted a packet larger than 65536 bytes");
        drakengard::mtvuProducer->emit(nullptr, 0, emptyOrigin);
        for (uint32_t i = 0; i < maxBytes; ++i) packet[i] = static_cast<uint8_t>(i * 13u);
        drakengard::mtvuProducer->emit(packet.data(), maxBytes, origin);
        std::fill(packet.begin(), packet.end(), 0xEE);
    }, [&](const uint8_t* data, uint32_t bytes, drakengard::GsKickOrigin receivedOrigin) {
        if (bytes == 0) {
            check(!gotEmptyPacket && sameOrigin(receivedOrigin, emptyOrigin),
                  "MTVU zero-byte packet metadata mismatch");
            gotEmptyPacket = true;
            return;
        }
        check(!gotPacket && bytes == maxBytes && sameOrigin(receivedOrigin, origin),
              "MTVU maximum packet metadata mismatch");
        for (uint32_t i = 0; i < maxBytes; ++i)
            check(data[i] == static_cast<uint8_t>(i * 13u), "MTVU maximum packet copy mismatch");
        gotPacket = true;
    });
    check(gotEmptyPacket && gotPacket, "MTVU zero-byte or maximum packet was not delivered");
}

void recursiveRunAndWorkerFailure() {
    drakengard::MtvuWorker worker;
    const std::array<uint8_t, 3> packet{7, 8, 9};
    const std::array<uint8_t, 4> packet2{10, 11, 12, 13};
    bool recursiveRejected = false;
    unsigned consumed = 0;
    worker.run([&] {
        drakengard::mtvuProducer->emit(packet.data(), packet.size(), {});
    }, [&](const uint8_t*, uint32_t, drakengard::GsKickOrigin) {
        ++consumed;
        bool innerExecuteCalled = false;
        try {
            worker.run([&] { innerExecuteCalled = true; },
                       [](const uint8_t*, uint32_t, drakengard::GsKickOrigin) {});
        } catch (const std::exception&) {
            recursiveRejected = true;
        }
        check(recursiveRejected && !innerExecuteCalled, "MTVU recursive owner run was not rejected");
    });
    check(consumed == 1, "MTVU recursive-run probe packet mismatch");

    consumed = 0;
    bool workerErrorCaught = false;
    try {
        worker.run([&] {
            const drakengard::GsKickOrigin first{true, 1, 2, 3, 4, 5};
            const drakengard::GsKickOrigin second{true, 6, 7, 4, 8, 9};
            drakengard::mtvuProducer->emit(packet.data(), packet.size(), first);
            drakengard::mtvuProducer->emit(packet2.data(), packet2.size(), second);
            throw std::runtime_error("expected MTVU worker failure");
        }, [&](const uint8_t* data, uint32_t bytes, drakengard::GsKickOrigin origin) {
            if (consumed == 0) {
                check(bytes == packet.size() && std::equal(packet.begin(), packet.end(), data) &&
                          sameOrigin(origin, {true, 1, 2, 3, 4, 5}),
                      "MTVU lost or reordered first packet before worker exception");
            } else {
                check(consumed == 1 && bytes == packet2.size() &&
                          std::equal(packet2.begin(), packet2.end(), data) &&
                          sameOrigin(origin, {true, 6, 7, 4, 8, 9}),
                      "MTVU lost or reordered second packet before worker exception");
            }
            ++consumed;
        });
    } catch (const std::runtime_error& error) {
        workerErrorCaught = std::string(error.what()) == "expected MTVU worker failure";
    }
    check(workerErrorCaught && consumed == 2, "MTVU worker failure did not preserve prior packets");
    check(drakengard::mtvuProducer == nullptr, "MTVU TLS leaked after worker exception");
}

void consumerFailureUnderPressureAndRecovery() {
    drakengard::MtvuWorker worker;
    std::atomic<unsigned> attempts{};
    unsigned consumeCalls = 0;
    bool consumerErrorCaught = false;

    try {
        worker.run([&] {
            std::array<uint8_t, 1> packet{};
            for (unsigned i = 0; i < 1000; ++i) {
                packet[0] = static_cast<uint8_t>(i);
                attempts.fetch_add(1, std::memory_order_release);
                drakengard::mtvuProducer->emit(packet.data(), packet.size(), {});
            }
        }, [&](const uint8_t*, uint32_t, drakengard::GsKickOrigin) {
            ++consumeCalls;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (attempts.load(std::memory_order_acquire) < 9 &&
                   std::chrono::steady_clock::now() < deadline)
                std::this_thread::yield();
            check(attempts.load(std::memory_order_acquire) >= 9,
                  "MTVU producer did not reach bounded-queue pressure");
            throw std::runtime_error("expected MTVU consumer failure");
        });
    } catch (const std::runtime_error& error) {
        consumerErrorCaught = std::string(error.what()) == "expected MTVU consumer failure";
    }
    check(consumerErrorCaught && consumeCalls == 1,
          "MTVU consumer failure was lost or later packets were consumed");
    check(drakengard::mtvuProducer == nullptr, "MTVU TLS leaked after consumer exception");

    bool recovered = false;
    worker.run([&] {
        const uint8_t value = 0xA5;
        drakengard::mtvuProducer->emit(&value, 1, {});
    }, [&](const uint8_t* data, uint32_t bytes, drakengard::GsKickOrigin) {
        check(bytes == 1 && data[0] == 0xA5, "MTVU recovery delivered stale queued data");
        recovered = true;
    });
    check(recovered, "MTVU did not recover after consumer exception");
}
void vif1WorkerQueueOrderingAndAsyncOverlap() {
    drakengard::Vif1Worker worker;
    check(!worker.running() && worker.doneCount() == 0 && worker.queuedCount() == 0,
          "VIF1 worker should be inert before opt-in start");
    worker.waitIdle(); // off-mode wait is a no-op
    worker.start();
    check(worker.running(), "VIF1 worker did not start");
    const auto caller = std::this_thread::get_id();
    std::thread::id workerId;
    std::mutex mutex;
    std::condition_variable changed;
    bool firstStarted = false;
    bool releaseFirst = false;

    worker.submit([&] {
        {
            std::lock_guard lock(mutex);
            workerId = std::this_thread::get_id();
            firstStarted = true;
            changed.notify_all();
        }
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return releaseFirst; });
    });
    {
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return firstStarted; });
    }
    check(workerId != caller, "VIF1 worker job ran on the caller thread");
    check(worker.onWorkerThread() == false, "worker TLS leaked to the EE thread");

    constexpr uint32_t jobCount = 300;
    std::vector<uint32_t> order;
    order.reserve(jobCount);
    for (uint32_t sequence = 0; sequence < jobCount; ++sequence) {
        worker.submit([&, sequence] {
            check(worker.onWorkerThread(), "VIF1 job did not observe its worker thread");
            order.push_back(sequence);
        });
    }
    check(worker.queuedCount() == jobCount + 1, "VIF1 worker queue count mismatch");
    {
        std::lock_guard lock(mutex);
        releaseFirst = true;
        changed.notify_all();
    }
    worker.waitIdle();
    const auto stats = worker.stats();
    if (stats.enabled)
        check(stats.jobsQueued == jobCount + 1 && stats.jobsExecuted == jobCount + 1 &&
                  stats.maxQueueDepth > 0 && stats.waitIdleCalls == 1,
              "VIF1 worker statistics did not track jobs, queue depth and sync waits");
    check(order.size() == jobCount, "VIF1 worker lost or duplicated jobs");
    for (uint32_t i = 0; i < jobCount; ++i)
        check(order[i] == i, "VIF1 worker jobs ran out of FIFO order");
    check(worker.doneCount() == worker.queuedCount(), "VIF1 worker completion count mismatch");

    // Stop drains already queued jobs, and the worker can start again.
    std::atomic<uint32_t> drained{0};
    for (uint32_t i = 0; i < 8; ++i)
        worker.submit([&] { drained.fetch_add(1, std::memory_order_relaxed); });
    worker.stop();
    check(!worker.running(), "VIF1 worker did not stop");
    check(drained.load() == 8, "VIF1 worker stop dropped queued jobs");
    worker.start();
    worker.submit([&] { drained.fetch_add(1, std::memory_order_relaxed); });
    worker.waitIdle();
    check(drained.load() == 9, "VIF1 worker did not restart cleanly");
    worker.stop();
}

void vif1SnapshotSemanticsAndOffParity() {
    // Normal-mode snapshot at kick time: wrapping matches the synchronous loop,
    // and later EE writes to RDRAM cannot change what the worker reads.
    std::array<uint8_t, 64> rdram{};
    for (size_t i = 0; i < rdram.size(); ++i)
        rdram[i] = static_cast<uint8_t>(i * 3u + 1u);
    const auto wrapped = drakengard::vif1SnapshotTransfer(rdram.data(), 32u, 24u, 32u);
    check(wrapped.size() == 32u, "VIF1 snapshot size mismatch");
    for (size_t i = 0; i < wrapped.size(); ++i) {
        const size_t expected = (24u + i) % 32u;
        check(wrapped[i] == rdram[expected], "VIF1 snapshot wrap bytes differ");
    }

    drakengard::Vif1Worker worker;
    worker.start();
    std::array<uint8_t, 32> source{};
    for (size_t i = 0; i < source.size(); ++i)
        source[i] = static_cast<uint8_t>(0xA0u + i);
    auto snapshot = drakengard::vif1SnapshotTransfer(source.data(), source.size(), 0u, source.size());
    std::vector<uint8_t> seen;
    std::atomic<bool> ready{false};
    std::atomic<bool> release{false};
    worker.submit([&, snapshot = std::move(snapshot)]() mutable {
        while (!release.load(std::memory_order_acquire))
            std::this_thread::yield();
        seen = std::move(snapshot);
        ready.store(true, std::memory_order_release);
    });
    source.fill(0xEE); // EE overwrites RDRAM right after the kick.
    release.store(true, std::memory_order_release);
    worker.waitIdle();
    check(ready.load(std::memory_order_acquire), "VIF1 snapshot job did not complete");
    check(seen.size() == 32u, "VIF1 snapshot job saw wrong size");
    for (size_t i = 0; i < seen.size(); ++i)
        check(seen[i] == static_cast<uint8_t>(0xA0u + i),
              "VIF1 worker observed post-kick source mutation");
    worker.stop();

    // A fresh worker's inline snapshot of zero bytes is empty both on and off.
    std::array<uint8_t, 4> tiny{1, 2, 3, 4};
    check(drakengard::vif1SnapshotTransfer(tiny.data(), tiny.size(), 1u, 0u).empty(),
          "VIF1 zero-byte snapshot was not empty");
    check(drakengard::vif1SnapshotTransfer(tiny.data(), tiny.size(), 1u, 4u) ==
              std::vector<uint8_t>({2, 3, 4, 1}),
          "VIF1 off-mode snapshot bytes changed");
}

void vif1CompletionTrackerAndKickCompletion() {
    drakengard::Vif1CompletionTracker tracker;
    check(tracker.inFlight() == 0 && tracker.completedPending() == 0,
          "VIF1 completion tracker should start idle");
    tracker.addJobs(3);
    check(tracker.inFlight() == 3, "VIF1 in-flight count mismatch");
    check(!tracker.jobFinished(), "VIF1 kick completed before its last job");
    check(!tracker.jobFinished(), "VIF1 kick completed before its last job");
    check(tracker.jobFinished(), "VIF1 last job did not complete the kick");
    check(tracker.takeCompletedKicks() == 1u, "VIF1 completed-kick latch was not set");
    check(tracker.takeCompletedKicks() == 0u, "VIF1 completed-kick latch did not clear");
    check(tracker.inFlight() == 0, "VIF1 in-flight count did not return to zero");
    tracker.addJobs(1);
    check(tracker.jobFinished() && tracker.inFlight() == 0,
          "VIF1 single-job kick completion mismatch");
}

void vif1SyncWaitAndFailurePropagation() {
    drakengard::Vif1Worker worker;
    worker.start();
    std::atomic<bool> jobRunning{false};
    std::atomic<bool> release{false};
    worker.submit([&] {
        jobRunning.store(true, std::memory_order_release);
        while (!release.load(std::memory_order_acquire))
            std::this_thread::yield();
    });
    while (!jobRunning.load(std::memory_order_acquire))
        std::this_thread::yield();
    std::atomic<bool> waitReturned{false};
    std::thread waiter([&] {
        worker.waitIdle();
        waitReturned.store(true, std::memory_order_release);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    check(!waitReturned.load(std::memory_order_acquire),
          "VIF1 sync point returned before the in-flight job finished");
    release.store(true, std::memory_order_release);
    waiter.join();
    check(waitReturned.load(std::memory_order_acquire), "VIF1 sync point did not wait for completion");

    std::atomic<unsigned> afterFailure{0};
    worker.submit([] { throw std::runtime_error("expected VIF1 worker failure"); });
    worker.submit([&] { afterFailure.fetch_add(1, std::memory_order_relaxed); });
    bool failureCaught = false;
    try {
        worker.waitIdle();
    } catch (const std::runtime_error &error) {
        failureCaught = std::string(error.what()) == "expected VIF1 worker failure";
    }
    check(failureCaught, "VIF1 worker exception was not propagated at the sync point");
    check(afterFailure.load() == 1, "VIF1 worker lost later jobs after an exception");
    check(worker.running(), "VIF1 worker stopped after a job exception");
    worker.submit([&] { afterFailure.fetch_add(1, std::memory_order_relaxed); });
    worker.waitIdle();
    check(afterFailure.load() == 2, "VIF1 worker did not recover after an exception");
    worker.stop();
}

void vif1VpuStatProxyHook() {
    std::atomic<unsigned> calls{0};
    drakengard::setVif1VpuStatReadHook(&calls, [](void *context, uint32_t value) -> uint32_t {
        ++*static_cast<std::atomic<unsigned> *>(context);
        return (value & ~0x0600u) | 0x0400u;
    });
    drakengard::Vif1VpuStat stat;
    stat = 0x123u;
    const uint32_t readBack = stat;
    const uint32_t expected = (0x123u & ~0x0600u) | 0x0400u;
    check(calls.load() == 1u && readBack == expected,
          "VIF1 VPU_STAT proxy did not route through the sync hook");
    drakengard::setVif1VpuStatReadHook(nullptr, nullptr);
    const uint32_t unlinked = stat;
    check(calls.load() == 1u && unlinked == 0x123u,
          "VIF1 VPU_STAT proxy did not release the hook");
}

} // namespace

int main() {
    try {
        persistentWorkerAndBurst();
        alternatingEmptyAndSingleKickStress();
        producerConsumerOverlap();
        maximumPacketAndOversizeRejection();
        recursiveRunAndWorkerFailure();
        consumerFailureUnderPressureAndRecovery();
        vif1WorkerQueueOrderingAndAsyncOverlap();
        vif1SnapshotSemanticsAndOffParity();
        vif1CompletionTrackerAndKickCompletion();
        vif1SyncWaitAndFailurePropagation();
        vif1VpuStatProxyHook();
        std::cout << "PASS MTVU worker lifecycle, FIFO copies, origins, bounds, overlap and exception recovery\n";
        std::cout << "PASS VIF1 worker ordering, snapshots, completion, sync waits, failure propagation and VPU_STAT proxy\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
