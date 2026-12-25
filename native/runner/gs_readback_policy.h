#pragma once
#include <bitset>
namespace drakengard::gpu_detail {
// Pages to read back from GPU memory. A page the CPU overwrote after
// submission keeps the newer CPU bytes, but a queued command write wins.
inline std::bitset<512> readbackPages(const std::bitset<512>& touched,
                                      const std::bitset<512>& commandWrites,
                                      const std::bitset<512>& cpuOverwritten) {
    return touched & ~(cpuOverwritten & ~commandWrites);
}
}