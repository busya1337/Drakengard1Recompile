#pragma once

// Opt-in in-process sampling profiler (sampling_profiler.cpp, linked into
// ps2EntryRunner). Nothing runs and no thread is created unless the environment
// variable DRAKENGARD_PROFILE_SAMPLES is set to a positive number of seconds:
//
//   DRAKENGARD_PROFILE_SAMPLES=<seconds>     sampling duration (enables the profiler)
//   DRAKENGARD_PROFILE_SAMPLES_DELAY=<sec>   wait before sampling starts (default 0)
//   DRAKENGARD_PROFILE_SAMPLES_OUT=<file>    histogram output (default drakengard_profile.txt)
//   DRAKENGARD_PROFILE_SAMPLES_GATED=1       sample after the first presentation latch
//
// On Windows every other thread of the process is suspended roughly every
// millisecond, its RIP is sampled and unwound to the first frame inside the
// executable. Output lines are:
//
//   <thread id> <leaf rva hex> <first in-exe caller rva hex> <count>
//
// A leaf rva of 0 means the thread was outside the executable (typically
// blocked in a system call); the caller column then names the runtime frame it
// was called from. Symbolize with scripts/symbolize_profile.py.
//
// On Linux each thread is sampled on its own CPU-time clock (blocked threads
// are not sampled); output lines are:
//
//   <thread id> <thread name> <leaf offset hex> <count> [<library>:<symbol>]

#include <atomic>
#include <cstdlib>
#include <cstring>

namespace drakengard::profiling
{
    // DRAKENGARD_PROFILE_SAMPLES_GATED=1: the first presentation latch opens
    // this gate. Without the GATED variable the profiler ignores the gate.
    inline std::atomic<bool> g_sampleGate{false};

    inline void setSampleGate(bool open) noexcept
    {
        g_sampleGate.store(open, std::memory_order_relaxed);
    }

    // The first host presentation latch arms gated profiling. This keeps the
    // usual path to one cached branch and lets the sampler's delay target gameplay.
    inline void openSampleGateOnPresentationLatch() noexcept
    {
        static const bool gated = []()
        {
            const char *value = std::getenv("DRAKENGARD_PROFILE_SAMPLES_GATED");
            return value && std::strcmp(value, "1") == 0;
        }();
        if (gated)
            g_sampleGate.store(true, std::memory_order_relaxed);
    }

    // Starts the detached sampler thread if DRAKENGARD_PROFILE_SAMPLES requests
    // it. Called once by the static initializer in sampling_profiler.cpp; safe
    // to call again (only the first call starts a sampler).
    void startSamplingProfilerFromEnv() noexcept;
}
