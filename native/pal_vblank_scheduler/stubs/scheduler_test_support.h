#pragma once

#include "ps2_runtime.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace drakengard {

struct SchedulerTestDeadline {
    uint64_t sequence;
    uint64_t cycle;
    int64_t hostNanoseconds;
};

inline std::vector<SchedulerTestDeadline> schedulerTestDeadlines;
inline std::vector<uint64_t> schedulerTestDeliveries;

inline void recordSchedulerTestInsertion(uint64_t sequence, uint64_t cycle, int64_t hostNanoseconds) {
    schedulerTestDeadlines.push_back({sequence, cycle, hostNanoseconds});
}

inline void recordSchedulerTestDelivery(uint64_t sequence) { schedulerTestDeliveries.push_back(sequence); }

inline bool advanceFirmwareIopWhileEeIdle() { return false; }
inline void firmwareIopVideoEvent(bool) {}
inline void latchEeIntcCause(uint32_t) {}
inline void traceEeWatchedWrite(uint8_t *, uint32_t, size_t, uint32_t, uint32_t,
                                const char *, const R5900Context *) {}
inline void diagnoseEeTransfer(const char *, uint32_t, uint32_t, uint32_t, uint32_t,
                               uint8_t *, const R5900Context &) {}
inline void invokeNativeSifSyscall(uint8_t *, R5900Context *, PS2Runtime *, uint32_t) {}

} // namespace drakengard

inline void logEeIrqRegistration(bool, uint32_t, uint32_t, uint32_t, uint32_t) {}
inline void logEeIrqDelivery(bool, uint32_t, size_t) {}
inline void diagnoseMissingHandler(uint8_t *, uint32_t, uint32_t) {}
