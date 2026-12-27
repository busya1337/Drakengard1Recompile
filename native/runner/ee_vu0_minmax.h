#pragma once
#include <cstdint>
#include <immintrin.h>

namespace drakengard {
// PCSX2 v2.8.2 VUops.cpp fp_min/fp_max: compare raw signed encodings,
// reversing the order when both signs are negative. No MAC/status updates.
inline __m128 eeVu0ActivationMinMax(__m128 left, __m128 right, bool maximum) {
    alignas(16) uint32_t a[4], b[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(a), _mm_castps_si128(left));
    _mm_store_si128(reinterpret_cast<__m128i*>(b), _mm_castps_si128(right));
    for (unsigned i = 0; i != 3; ++i) {
        const uint32_t ka = a[i] ^ ((a[i] & 0x80000000u) ? 0xffffffffu : 0x80000000u);
        const uint32_t kb = b[i] ^ ((b[i] & 0x80000000u) ? 0xffffffffu : 0x80000000u);
        if (maximum ? ka < kb : ka > kb) a[i] = b[i];
    }
    return _mm_castsi128_ps(_mm_load_si128(reinterpret_cast<const __m128i*>(a)));
}
}
