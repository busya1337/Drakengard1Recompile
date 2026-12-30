#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <mutex>

#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
#include <intrin.h>
#elif defined(__i386__) || defined(__x86_64__)
#include <x86intrin.h>
#endif

namespace drakengard {

inline uint64_t vuHotNow() noexcept {
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
    return __rdtsc();
#elif defined(__i386__) || defined(__x86_64__)
    return __rdtsc();
#else
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}
inline uint64_t vuHotNanoseconds(uint64_t ticks) noexcept {
    static std::once_flag calibration;
    static double nsPerTick = 1.0;
    std::call_once(calibration, [] {
        const auto start = std::chrono::steady_clock::now();
        const uint64_t startTicks = vuHotNow();
        while (std::chrono::steady_clock::now() - start < std::chrono::milliseconds(12)) {}
        const uint64_t endTicks = vuHotNow();
        const auto elapsed = std::chrono::steady_clock::now() - start;
        if (endTicks != startTicks) {
            nsPerTick = std::chrono::duration<double, std::nano>(elapsed).count() /
                static_cast<double>(endTicks - startTicks);
        }
    });
    return static_cast<uint64_t>(ticks * nsPerTick);
}

// Sampling is deliberately opt-in. Counts and times describe samples only.
inline const bool vuHotProfilingEnabled = std::getenv("DRAKENGARD_PROFILE") &&
    std::getenv("DRAKENGARD_VU_DECODE_PROFILE");
inline const bool vuOpcodeProfilingEnabled =
    vuHotProfilingEnabled && std::getenv("DRAKENGARD_VU_OPCODE_PROFILE");
inline bool vuHotProfiling() noexcept {
    return vuHotProfilingEnabled;
}
enum class VuHotPhase : unsigned { Commit, Ready, Upper, Lower, Xgkick, Count };
inline constexpr unsigned vuHotCount = static_cast<unsigned>(VuHotPhase::Count);
inline constexpr const char* vuHotNames[vuHotCount] = {"commit", "ready", "upper", "lower", "xgkick"};
inline constexpr unsigned vuHotPeriod = 1024;
// Randomized intervals avoid locking the sampler to a repeating microprogram.
// Each phase has a separate reproducible, thread-local stream.
inline uint32_t vuHotRandom(uint32_t& state) noexcept {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}
inline bool vuHotSample(uint32_t& state) noexcept {
    return (vuHotRandom(state) & (vuHotPeriod - 1u)) == 0u;
}
inline bool vuOpcodeProfiling() noexcept {
    return vuOpcodeProfilingEnabled;
}
inline constexpr unsigned vuOpcodeCount = 322;
// Buckets preserve the primary opcode and the secondary encodings used by
// the special dispatch. Upper and lower buckets are reported separately.
inline unsigned vuUpperOpcode(uint32_t instruction) noexcept {
    const unsigned op = instruction & 0x3fu;
    return op >= 0x3cu ? 64u + ((instruction & 3u) | ((instruction >> 4) & 0x7cu)) : op;
}
inline unsigned vuLowerOpcode(uint32_t instruction) noexcept {
    if (instruction == 0u) return 320u;
    if (instruction == 0x8000033cu) return 321u;
    const unsigned op = (instruction >> 25) & 0x7fu;
    if (op != 0x40u) return op;
    const unsigned funct = instruction & 0x3fu;
    return funct >= 0x3cu ? 192u + ((instruction & 3u) | ((instruction >> 4) & 0x7cu)) : 128u + funct;
}
struct VuOpcodeStats {
    std::array<std::array<uint64_t, vuOpcodeCount>, 2> samples{}, nanoseconds{};
};
inline std::array<std::array<std::atomic<uint64_t>, vuOpcodeCount>, 2> vuOpcodeSamples{}, vuOpcodeNs{};
inline VuOpcodeStats vuOpcodeSnapshot() noexcept {
    VuOpcodeStats result;
    for (unsigned phase = 0; phase < 2; ++phase)
        for (unsigned op = 0; op < vuOpcodeCount; ++op) {
            result.samples[phase][op] = vuOpcodeSamples[phase][op].load(std::memory_order_relaxed);
            result.nanoseconds[phase][op] = vuOpcodeNs[phase][op].load(std::memory_order_relaxed);
        }
    return result;
}
struct VuHotStats {
    std::array<uint64_t, vuHotCount> samples{}, nanoseconds{};
};
inline std::array<std::atomic<uint64_t>, vuHotCount> vuHotSamples{}, vuHotNs{};
inline VuHotStats vuHotSnapshot() noexcept {
    VuHotStats result;
    for (unsigned i = 0; i < vuHotCount; ++i) {
        result.samples[i] = vuHotSamples[i].load(std::memory_order_relaxed);
        result.nanoseconds[i] = vuHotNs[i].load(std::memory_order_relaxed);
    }
    return result;
}

class VuHotScope {
    inline static thread_local std::array<uint32_t, vuHotCount> randomState{
        0x9e3779b9u, 0x243f6a88u, 0xb7e15162u, 0x85ebca6bu, 0xc2b2ae35u};
    inline static thread_local VuHotScope* active = nullptr;
    VuHotScope* parent;
    uint64_t start;
    uint64_t children;
    unsigned phase;
    bool sampled;
    unsigned opcode;
public:
    explicit VuHotScope(VuHotPhase p, bool applicable = true, uint32_t instruction = 0) noexcept : sampled(false) {
        if (!applicable || !vuHotProfiling()) return;
        if (!vuHotSample(randomState[static_cast<unsigned>(p)])) return;
        phase = static_cast<unsigned>(p);
        opcode = vuOpcodeCount;
        if (vuOpcodeProfiling()) {
            if (p == VuHotPhase::Upper) opcode = vuUpperOpcode(instruction);
            if (p == VuHotPhase::Lower) opcode = vuLowerOpcode(instruction);
        }
        parent = active;
        start = vuHotNow();
        children = 0;
        active = this;
        sampled = true;
    }
    VuHotScope(const VuHotScope&) = delete;
    ~VuHotScope() noexcept {
        if (sampled) finish();
    }
private:
#if defined(_MSC_VER)
    __declspec(noinline)
#else
    __attribute__((noinline))
#endif
    void finish() noexcept {
        const uint64_t elapsed = vuHotNow() - start;
        active = parent;
        if (parent) parent->children += elapsed;
        const uint64_t nanoseconds = vuHotNanoseconds(elapsed - children);
        vuHotNs[phase].fetch_add(nanoseconds, std::memory_order_relaxed);
        vuHotSamples[phase].fetch_add(1, std::memory_order_relaxed);
        if (opcode < vuOpcodeCount) {
            const unsigned index = phase == static_cast<unsigned>(VuHotPhase::Upper) ? 0u : 1u;
            vuOpcodeNs[index][opcode].fetch_add(nanoseconds, std::memory_order_relaxed);
            vuOpcodeSamples[index][opcode].fetch_add(1, std::memory_order_relaxed);
        }
    }
};

}
