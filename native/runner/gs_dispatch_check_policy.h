#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace drakengard::gpu_detail {

// Decimal values outside the supported range use the default.
inline unsigned dispatchCheckSetting(const char* value, unsigned fallback,
                                     unsigned minimum, unsigned maximum) {
    if (!value || !*value) return fallback;
    unsigned n = 0;
    for (const char* p = value; *p; ++p) {
        if (*p < '0' || *p > '9') return fallback;
        unsigned digit = unsigned(*p - '0');
        if (n > (maximum - digit) / 10) return fallback;
        n = n * 10 + digit;
    }
    return n >= minimum && n <= maximum ? n : fallback;
}

struct DispatchCheckPolicy {
    unsigned limit{1}, interval{1}, skip{};
    uint64_t eligible{}, attempts{}, matches{}, noChange{}, nondeterministic{}, mismatches{}, errors{}, changedBytes{};

    static DispatchCheckPolicy fromEnvironment() {
        DispatchCheckPolicy p;
        p.limit = dispatchCheckSetting(std::getenv("DRAKENGARD_GS_DISPATCH_SELF_CHECK_LIMIT"), 1, 1, 64);
        p.interval = dispatchCheckSetting(std::getenv("DRAKENGARD_GS_DISPATCH_SELF_CHECK_INTERVAL"), 1, 1, 1000000);
        p.skip = dispatchCheckSetting(std::getenv("DRAKENGARD_GS_DISPATCH_SELF_CHECK_SKIP"), 0, 0, 1000000);
        return p;
    }
    bool done() const { return attempts >= limit || mismatches || errors; }
    // Called only for batches in which the RW policy removes at least one barrier.
    bool select() {
        if (done()) return false;
        uint64_t index = eligible++;
        if (index < skip || (index - skip) % interval) return false;
        ++attempts;
        return true;
    }
    enum class Result { Match, NoChange, Nondeterministic, Mismatch };
    Result record(bool stable, bool equal, uint64_t changed) {
        if (!stable) { ++nondeterministic; return Result::Nondeterministic; }
        changedBytes += changed;
        if (!equal) { ++mismatches; return Result::Mismatch; }
        if (!changed) { ++noChange; return Result::NoChange; }
        ++matches;
        return Result::Match;
    }
};
}
