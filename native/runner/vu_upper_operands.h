#pragma once

#include <algorithm>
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

inline int64_t vuMinMaxKey(uint32_t bits) noexcept {
    const int64_t magnitude = static_cast<int64_t>(bits & 0x7fffffffu);
    return (bits & 0x80000000u) != 0u ? -magnitude : magnitude;
}

inline float vuMaxRaw(float a, float b) noexcept {
    const uint32_t aBits = std::bit_cast<uint32_t>(a);
    const uint32_t bBits = std::bit_cast<uint32_t>(b);
    return std::bit_cast<float>(vuMinMaxKey(aBits) > vuMinMaxKey(bBits) ? aBits : bBits);
}

inline float vuMiniRaw(float a, float b) noexcept {
    const uint32_t aBits = std::bit_cast<uint32_t>(a);
    const uint32_t bBits = std::bit_cast<uint32_t>(b);
    return std::bit_cast<float>(vuMinMaxKey(aBits) < vuMinMaxKey(bBits) ? aBits : bBits);
}

inline float vuAbsRaw(float value) noexcept {
    return std::bit_cast<float>(std::bit_cast<uint32_t>(value) & 0x7fffffffu);
}

struct VuUpperLanes {
    const float* values;

    float operator[](unsigned lane) const noexcept {
        // Equivalent sign/magnitude form permits packed lane arithmetic; scalar exact fallback keeps the original helper.
        const uint32_t bits = std::bit_cast<uint32_t>(values[lane]);
        const uint32_t magnitude = bits & 0x7fffffffu;
        const uint32_t normalized =
            std::min(magnitude, 0x7f7fffffu) &
            (0u - static_cast<uint32_t>(magnitude >= 0x00800000u));
        return std::bit_cast<float>((bits & 0x80000000u) | normalized);
    }
};

struct VuUpperScalar {
    const float& value;

    operator float() const noexcept {
        return normalizeVuOperand(value);
    }
};

}
