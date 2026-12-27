#pragma once
#include <bit>
#include <cstdint>

namespace drakengard {
// PCSX2 v2.8.2 iFPUd.cpp full-mode ToDouble/recCMP comparison behavior with
// default EE DAZ enabled: exponent-zero operands compare as signed zero;
// exponent-255 operands retain distinct ordered values. Compare condition only,
// not arithmetic flags or rounding.
// Integer keys avoid host NaN handling and ambient DAZ/FTZ changing branches.
constexpr uint32_t eeFpuCompareKey(float value) {
    const auto bits=std::bit_cast<uint32_t>(value);
    const auto magnitude=bits&0x7fffffffu;
    if (magnitude<0x00800000u) return 0x80000000u;
    return (bits&0x80000000u)?~(0x80000000u|magnitude):(0x80000000u|magnitude);
}
constexpr bool eeFpuEqual(float left,float right) { return eeFpuCompareKey(left)==eeFpuCompareKey(right); }
constexpr bool eeFpuLess(float left,float right) { return eeFpuCompareKey(left)<eeFpuCompareKey(right); }
constexpr bool eeFpuLessEqual(float left,float right) { return eeFpuCompareKey(left)<=eeFpuCompareKey(right); }
}
