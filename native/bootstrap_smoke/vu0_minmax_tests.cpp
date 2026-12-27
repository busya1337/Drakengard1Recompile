#include "ee_vu0_minmax.h"
#include <bit>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

static uint32_t reference(uint32_t a, uint32_t b, bool maximum) {
    const int32_t x = std::bit_cast<int32_t>(a), y = std::bit_cast<int32_t>(b);
    const bool bothNegative = x < 0 && y < 0;
    return (maximum != bothNegative ? x >= y : x <= y) ? a : b;
}

int main() {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
#endif
    try {
        constexpr uint32_t values[] = {0, 0x80000000u, 1, 0x80000001u,
            0x007fffffu, 0x807fffffu, 0x00800000u, 0x80800000u,
            0x3f800000u, 0xbf800000u, 0x40000000u, 0xc0000000u,
            0x7f7fffffu, 0xff7fffffu, 0x7f800000u, 0xff800000u,
            0x7fc12345u, 0xffc12345u, 0x7fffffffu, 0xffffffffu};
        for (auto a : values) for (auto b : values) for (bool maximum : {false, true}) {
            const auto left = _mm_castsi128_ps(_mm_set_epi32(0x12345678, a, a, a));
            const auto right = _mm_castsi128_ps(_mm_set1_epi32(b));
            alignas(16) uint32_t out[4];
            _mm_store_si128(reinterpret_cast<__m128i*>(out),
                _mm_castps_si128(drakengard::eeVu0ActivationMinMax(left, right, maximum)));
            if (out[0] != reference(a,b,maximum) || out[1] != out[0] || out[2] != out[0] ||
                out[3] != 0x12345678u)
                throw std::runtime_error("VU min/max raw-order regression");
        }
        alignas(16) const uint32_t left[] = {0x3f800000u, 0xbf800000u, 0xffffffffu, 0x12345678u};
        alignas(16) const uint32_t right[] = {0x40000000u, 0xc0000000u, 0, 0x87654321u};
        const uint32_t expected[][4] = {
            {0x3f800000u, 0xc0000000u, 0xffffffffu, 0x12345678u},
            {0x40000000u, 0xbf800000u, 0, 0x12345678u}};
        for (bool maximum : {false, true}) {
            alignas(16) uint32_t out[4];
            _mm_store_si128(reinterpret_cast<__m128i*>(out), _mm_castps_si128(
                drakengard::eeVu0ActivationMinMax(
                    _mm_castsi128_ps(_mm_load_si128(reinterpret_cast<const __m128i*>(left))),
                    _mm_castsi128_ps(_mm_load_si128(reinterpret_cast<const __m128i*>(right))),
                    maximum)));
            for (unsigned lane = 0; lane != 4; ++lane)
                if (out[lane] != expected[maximum][lane])
                    throw std::runtime_error("VU min/max mixed-lane regression");
        }
        std::cout << "VU min/max raw ordering passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
