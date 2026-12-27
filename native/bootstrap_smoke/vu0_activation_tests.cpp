#include "ps2_runtime_macros.h"
#include "ee_vu0_minmax.h"
#include <array>
#include <bit>
#include <cstring>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

#undef READ128
#undef WRITE32
#define READ128(address) _mm_loadu_si128(reinterpret_cast<const __m128i*>(rdram + (address)))
#define WRITE32(address, value) do { uint32_t v = (value); std::memcpy(rdram + (address), &v, 4); } while (0)

static bool activation(uint8_t* rdram, R5900Context* ctx) {
    // PREPARED_ACTIVATION_SEQUENCE
label_130874:
    return true;
label_130920:
    return false;
}

static void check(bool condition) {
    if (!condition) throw std::runtime_error("activation VU min/max regression");
}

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
            const __m128 left = _mm_castsi128_ps(_mm_set_epi32(0x12345678, a, a, a));
            const __m128 right = _mm_castsi128_ps(_mm_set1_epi32(b));
            alignas(16) uint32_t out[4];
            _mm_store_si128(reinterpret_cast<__m128i*>(out),
                _mm_castps_si128(drakengard::eeVu0ActivationMinMax(left, right, maximum)));
            check(out[0] == reference(a,b,maximum) && out[1] == out[0] && out[2] == out[0]);
            check(out[3] == 0x12345678u);
        }
        alignas(16) uint8_t memory[0x4000]{};
        R5900Context context{};
        auto* ctx = &context;
        uint8_t* rdram = memory;
        constexpr uint32_t object = 0x100, query = 0x3000;
        const std::array<uint32_t,4> upper{0x42c80000u, 0, 0xc53b8000u, 0};
        const std::array<uint32_t,4> lower{0xc2c80000u, 0xffffffffu, 0xc56d8000u, 0};
        std::memcpy(memory + object + 0x2020, upper.data(), 16);
        std::memcpy(memory + object + 0x2030, lower.data(), 16);
        SET_GPR_U64(ctx, 4, object); SET_GPR_U64(ctx, 5, query); SET_GPR_U64(ctx, 6, 0);
        for (const auto& test : std::array{
                 std::array<float, 3>{0, -3500, 1}, std::array<float, 3>{0, -4000, 0},
                 std::array<float, 3>{100, -3000, 1}, std::array<float, 3>{-100, -3800, 1},
                 std::array<float, 3>{101, -3500, 0}, std::array<float, 3>{-101, -3500, 0}}) {
            const float point[4] = {test[0], 0, test[1], 1};
            std::memcpy(memory + query, point, sizeof(point));
            ctx->vu0_mac_flags = 0xa5a5; ctx->vu0_status = 0x5a5;
            check(activation(rdram, ctx) == (test[2] != 0));
            check(ctx->vu0_mac_flags == 0xa5a5 && ctx->vu0_status == 0x5a5);
        }
        const float signedZero[4] = {0, -0.0f, -3500, 1};
        std::memcpy(memory + query, signedZero, sizeof(signedZero));
        check(activation(rdram, ctx));
        check(ctx->vu0_mac_flags == 0xa5a5 && ctx->vu0_status == 0x5a5);
        std::cout << "Prepared activation VU min/max passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
