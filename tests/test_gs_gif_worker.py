import pathlib
import subprocess
import tempfile
import unittest
from test_gpu_bridge_ownership import compiler as find_compiler

ROOT = pathlib.Path(__file__).resolve().parents[1]
HARNESS = r"""
#include "gs_gif_worker.h"
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <thread>

struct GS {};
std::mutex mutex;
std::condition_variable changed;
bool firstStarted = false, releaseFirst = false;
std::vector<uint8_t> observed;

namespace drakengard {
void processGsGifPacketOnWorker(GS* gs, const uint8_t* data, uint32_t sizeBytes) {
    if (sizeBytes && data[0] == 1) {
        assert(isGsGifWorkerThread(gs));
        drainGsGifWorker(gs); // Reentrant drain must not wait on itself.
        std::unique_lock lock(::mutex);
        firstStarted = true;
        changed.notify_all();
        changed.wait(lock, [] { return releaseFirst; });
    }
    if (sizeBytes) {
        std::lock_guard lock(::mutex);
        observed.push_back(data[0]);
    }
    if (sizeBytes && data[0] == 3)
        throw std::runtime_error("worker failure");
    if (sizeBytes && data[0] == 5) {
        const uint8_t reentrant[] = {6};
        enqueueGsGifPacket(gs, reentrant, sizeof(reentrant));
        drainGsGifWorker(gs); // Enqueue and drain from the callback must not deadlock.
    }
}
}

int main() {
    GS gs;
    uint8_t first[] = {1, 8};
    drakengard::enqueueGsGifPacket(&gs, first, sizeof(first));
    {
        std::unique_lock lock(mutex);
        changed.wait(lock, [] { return firstStarted; });
    }
    first[0] = 9; // The worker must own the copied packet.
    uint8_t second[] = {2};
    drakengard::enqueueGsGifPacket(&gs, second, sizeof(second));
    {
        std::lock_guard lock(mutex);
        releaseFirst = true;
    }
    changed.notify_all();
    drakengard::drainGsGifWorker(&gs);
    assert((observed == std::vector<uint8_t>{1, 2}));

    uint8_t failure[] = {3}, afterFailure[] = {4};
    drakengard::enqueueGsGifPacket(&gs, failure, sizeof(failure));
    drakengard::enqueueGsGifPacket(&gs, afterFailure, sizeof(afterFailure));
    bool threw = false;
    try { drakengard::drainGsGifWorker(&gs); } catch (const std::runtime_error&) { threw = true; }
    assert(threw);
    drakengard::drainGsGifWorker(&gs); // The saved failure is reported once.
    assert((observed == std::vector<uint8_t>{1, 2, 3, 4}));

    uint8_t reentrant[] = {5};
    drakengard::enqueueGsGifPacket(&gs, reentrant, sizeof(reentrant));
    drakengard::drainGsGifWorker(&gs);
    assert((observed == std::vector<uint8_t>{1, 2, 3, 4, 5, 6}));

    bool producerStarted = false, producerFinished = false;
    std::thread producer;
    {
        drakengard::GsGifWorkerSyncScope sync(&gs);
        producer = std::thread([&] {
            {
                std::lock_guard lock(mutex);
                producerStarted = true;
            }
            changed.notify_all();
            const uint8_t afterSync[] = {7};
            drakengard::enqueueGsGifPacket(&gs, afterSync, sizeof(afterSync));
            {
                std::lock_guard lock(mutex);
                producerFinished = true;
            }
            changed.notify_all();
        });
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return producerStarted; });
        assert(!changed.wait_for(lock, std::chrono::milliseconds(50), [&] { return producerFinished; }));
    }
    producer.join();
    drakengard::drainGsGifWorker(&gs);
    assert((observed == std::vector<uint8_t>{1, 2, 3, 4, 5, 6, 7}));
    drakengard::shutdownGsGifWorker(&gs);
}
"""


STRESS_HARNESS = r"""
#include "gs_gif_worker.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>

struct GS {};
std::mutex gate;
std::condition_variable changed;
bool started = false, released = false;
std::vector<uint32_t> observed;
constexpr uint32_t count = 12000;

void check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

void submit(GS* gs, uint32_t id) {
    uint8_t bytes[] = {uint8_t(id), uint8_t(id >> 8), uint8_t(id >> 16),
                       uint8_t(id >> 24), 0xA5};
    drakengard::enqueueGsGifPacket(gs, bytes, sizeof(bytes));
    for (auto& byte : bytes) byte = 0;
}

namespace drakengard {
void processGsGifPacketOnWorker(GS* gs, const uint8_t* data, uint32_t size) {
    check(isGsGifWorkerThread(gs), "wrong worker context");
    check(size == 5 && data[4] == 0xA5, "invalid packet payload");
    uint32_t id = uint32_t(data[0]) | (uint32_t(data[1]) << 8) |
                  (uint32_t(data[2]) << 16) | (uint32_t(data[3]) << 24);
    if (id == 0) {
        std::unique_lock lock(gate);
        started = true;
        changed.notify_all();
        changed.wait(lock, [] { return released; });
    }
    observed.push_back(id);
    if (id == 1 || id == count + 1) {
        submit(gs, id == 1 ? count + 1 : count + 2);
        drainGsGifWorker(gs);
    }
    if (id == count / 2)
        throw std::runtime_error("injected failure");
}
}

void waitStarted() {
    std::unique_lock lock(gate);
    changed.wait(lock, [] { return started; });
}
void release() {
    std::lock_guard lock(gate);
    released = true;
    changed.notify_all();
}
int main() {
    GS gs;
    submit(&gs, 0);
    waitStarted();
    for (uint32_t i = 1; i <= count; ++i) submit(&gs, i);
    release();
    bool failed = false;
    try { drakengard::drainGsGifWorker(&gs); }
    catch (const std::runtime_error&) { failed = true; }
    check(failed, "failure was not delivered");
    drakengard::drainGsGifWorker(&gs);
    check(observed.size() == count + 3, "missing or duplicate packets");
    for (uint32_t i = 0; i <= count + 2; ++i)
        check(observed[i] == i, "FIFO order changed");

    // Alternate isolated submissions and drains to exercise idle wakeups.
    for (uint32_t i = count + 3; i < count + 1003; ++i) {
        submit(&gs, i);
        drakengard::drainGsGifWorker(&gs);
        check(observed.size() == i + 1 && observed.back() == i, "single packet lost");
    }
    drakengard::shutdownGsGifWorker(&gs);

    // Hold the first callback while shutdown is requested with a nonempty queue.
    GS stopping;
    observed.clear();
    {
        std::lock_guard lock(gate);
        started = released = false;
    }
    submit(&stopping, 0);
    waitStarted();
    for (uint32_t i = 1; i <= count; ++i) submit(&stopping, i + count + 10);
    const auto worker = drakengard::findGsGifWorker(&stopping);
    check(bool(worker), "worker missing before shutdown");
    std::thread stopper([&] {
        drakengard::shutdownGsGifWorker(&stopping);
    });
    // Keep the first callback blocked until stop has rejected a submission.
    // Direct enqueue uses the same queue lock as stop and avoids registry removal.
    uint32_t accepted = 0;
    bool stopped = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (accepted < 100000 && std::chrono::steady_clock::now() < deadline) {
        const uint32_t id = 1000000 + accepted;
        const uint8_t bytes[] = {uint8_t(id), uint8_t(id >> 8), uint8_t(id >> 16),
                                 uint8_t(id >> 24), 0xA5};
        try {
            worker->enqueue(bytes, sizeof(bytes));
            ++accepted;
        } catch (const std::runtime_error&) {
            stopped = true;
            break;
        }
        std::this_thread::yield();
    }
    release();
    stopper.join();
    check(stopped, "shutdown did not reject submissions while callback was blocked");
    check(observed.size() == count + 1 + accepted && observed[0] == 0, "shutdown lost packets");
    for (uint32_t i = 1; i <= count; ++i)
        check(observed[i] == i + count + 10, "shutdown FIFO order changed");
    for (uint32_t i = 0; i < accepted; ++i)
        check(observed[count + 1 + i] == 1000000 + i, "shutdown probe FIFO order changed");
}
"""


class GifWorkerTests(unittest.TestCase):
    def test_fifo_stress_and_shutdown(self):
        compiler = find_compiler()
        if compiler is None:
            self.skipTest("C++ compiler unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            cpp = pathlib.Path(tmp) / "gif_worker_stress.cpp"
            exe = pathlib.Path(tmp) / "gif_worker_stress.exe"
            cpp.write_text(STRESS_HARNESS, encoding="utf-8")
            subprocess.run(
                [compiler, "-std=c++20", "-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH", "-O3", "-DNDEBUG", "-pthread", "-I",
                 str(ROOT / "native/runner"), str(cpp), "-o", str(exe)],
                check=True,
            )
            subprocess.run([str(exe)], check=True, timeout=60)

    def test_fifo_copy_reentrant_drain_enqueue_and_failure_delivery(self):
        compiler = find_compiler()
        if compiler is None:
            self.skipTest("C++ compiler unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            cpp = pathlib.Path(tmp) / "gif_worker.cpp"
            exe = pathlib.Path(tmp) / "gif_worker.exe"
            cpp.write_text(HARNESS, encoding="utf-8")
            subprocess.run(
                [compiler, "-std=c++20", "-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH",
                 "-I", str(ROOT / "native/runner"), str(cpp), "-o", str(exe)],
                check=True,
            )
            subprocess.run([str(exe)], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
