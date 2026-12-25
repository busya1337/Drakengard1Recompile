import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
HARNESS = r"""
#include "gs_gif_worker.h"
#include <cassert>
#include <condition_variable>
#include <mutex>
#include <stdexcept>

struct GS {};
std::mutex mutex;
std::condition_variable changed;
bool firstStarted = false, releaseFirst = false;
std::vector<uint8_t> observed;

namespace drakengard {
void processGsGifPacketOnWorker(GS* gs, const uint8_t* data, uint32_t sizeBytes) {
    if (sizeBytes && data[0] == 1) {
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
    drakengard::shutdownGsGifWorker(&gs);
}
"""


class GifWorkerTests(unittest.TestCase):
    def test_fifo_copy_reentrant_drain_and_failure_delivery(self):
        compiler = shutil.which("clang++") or shutil.which("g++") or shutil.which("c++")
        if compiler is None:
            self.skipTest("C++ compiler unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            cpp = pathlib.Path(tmp) / "gif_worker.cpp"
            exe = pathlib.Path(tmp) / "gif_worker.exe"
            cpp.write_text(HARNESS, encoding="utf-8")
            subprocess.run(
                [compiler, "-std=c++20", "-I", str(ROOT / "native/runner"), str(cpp), "-o", str(exe)],
                check=True,
            )
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
