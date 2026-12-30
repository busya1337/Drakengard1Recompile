// Smoke test for the opt-in sampling profiler (native/runner/sampling_profiler.cpp).
// Run with DRAKENGARD_PROFILE_SAMPLES set by CTest: spins in main and a worker
// thread, waits for the histogram file and checks that it contains samples.
// Run without the variables: checks that no output is produced.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

#include "sampling_profiler.h"

#if defined(_MSC_VER)
#define DRAKENGARD_NOINLINE __declspec(noinline)
#else
#define DRAKENGARD_NOINLINE __attribute__((noinline))
#endif

namespace {
volatile unsigned long long sink = 0u;

DRAKENGARD_NOINLINE void busySpin(std::chrono::steady_clock::duration duration) {
    const auto end = std::chrono::steady_clock::now() + duration;
    unsigned long long value = 1u;
    while (std::chrono::steady_clock::now() < end) {
        for (int i = 0; i < 20000; ++i)
            value = value * 6364136223846793005ull + 1ull;
    }
    sink = value;
}

bool fileExists(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return file.good();
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <profile-output-path>\n", argv[0]);
        return 2;
    }
    const std::string outputPath = argv[1];
    std::remove(outputPath.c_str());

    const char* durationText = std::getenv("DRAKENGARD_PROFILE_SAMPLES");
    if (!durationText || !*durationText) {
        // Env unset: profiler must stay completely dormant.
        busySpin(std::chrono::milliseconds(100));
        if (fileExists(outputPath)) {
            std::fprintf(stderr, "profiler wrote %s while disabled\n", outputPath.c_str());
            return 1;
        }
        std::printf("sampling profiler disabled check passed\n");
        return 0;
    }

    // Open the gate around the busy loop; when DRAKENGARD_PROFILE_SAMPLES_GATED
    // is unset the profiler ignores the gate, when set it samples only here.
    drakengard::profiling::setSampleGate(true);
    std::thread worker([] { busySpin(std::chrono::milliseconds(1200)); });
    busySpin(std::chrono::milliseconds(1200));
    worker.join();
    drakengard::profiling::setSampleGate(false);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!fileExists(outputPath) && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    if (!fileExists(outputPath)) {
        std::fprintf(stderr, "profiler did not write %s\n", outputPath.c_str());
        return 1;
    }

    std::ifstream input(outputPath);
    std::string line;
    unsigned long long total = 0u;
    size_t lines = 0u;
    while (std::getline(input, line)) {
        if (line.empty())
            continue;
        std::istringstream fields(line);
        unsigned long tid = 0u;
        unsigned long long leaf = 0u, caller = 0u, count = 0u;
        std::string extra;
        if (!(fields >> tid >> std::hex >> leaf >> caller >> std::dec >> count) || (fields >> extra)) {
            std::fprintf(stderr, "malformed profile line: %s\n", line.c_str());
            return 1;
        }
        if (count == 0u) {
            std::fprintf(stderr, "zero-count profile line: %s\n", line.c_str());
            return 1;
        }
        ++lines;
        total += count;
    }
    if (lines == 0u || total == 0u) {
        std::fprintf(stderr, "profile contains no samples\n");
        return 1;
    }
    std::printf("sampling profiler smoke passed: %zu histogram rows, %llu samples\n",
                lines, total);
    return 0;
}
