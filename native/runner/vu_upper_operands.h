#pragma once

#include <bit>
#include <cstdint>

namespace drakengard {

inline float normalizeVuOperand(float value) noexcept {
    auto bits = std::bit_cast<uint32_t>(value);
    const auto exponent = bits & 0x7f800000u;
    if (exponent == 0)
        bits &= 0x80000000u;
    else if (exponent == 0x7f800000u)
        bits = (bits & 0x80000000u) | 0x7f7fffffu;
    return std::bit_cast<float>(bits);
}

// An upper instruction evaluates its sources before committing its result.
// Cache each selected lane because classic FMAC bodies read the same operands
// for multiple vector components.
struct VuUpperLanes {
    const float* values;
    mutable float normalized[4]{};
    mutable uint8_t valid = 0u;

    float operator[](unsigned lane) const noexcept {
        const auto bit = static_cast<uint8_t>(1u << lane);
        if ((valid & bit) == 0u) {
            normalized[lane] = normalizeVuOperand(values[lane]);
            valid |= bit;
        }
        return normalized[lane];
    }
};

struct VuUpperScalar {
    const float& value;
    mutable float normalized{};
    mutable bool valid = false;

    operator float() const noexcept {
        if (!valid) {
            normalized = normalizeVuOperand(value);
            valid = true;
        }
        return normalized;
    }
};

}
