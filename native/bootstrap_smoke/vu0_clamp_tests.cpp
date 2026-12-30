#include "ps2_runtime_macros.h"
#include "ee_vu0_sub.h"
#include "ee_vu0_minmax.h"
#include <array>
#include <cstring>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

#undef READ128
#undef WRITE128
#define READ128(address) _mm_loadu_si128(reinterpret_cast<const __m128i*>(rdram + (address)))
#define WRITE128(address, value) _mm_storeu_si128(reinterpret_cast<__m128i*>(rdram + (address)), (value))

static uint32_t observed_first_mac_read;

static void clamp(uint8_t* rdram, R5900Context* ctx) {
    // PREPARED_CLAMP_SEQUENCE
}

int main() {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
#endif
    try {
        using Vec = std::array<uint32_t, 4>;
        struct Case {
            Vec position, lower, upper, expected;
            uint32_t first_mac, second_mac;
            bool check_mac;
        };
        const Case cases[] = {
            {{0, 0x80000000u, 0x3f800000u, 0xdeadbeefu},
             {0xffffffffu, 0x80000000u, 0xbf800000u, 0},
             {0, 0, 0x40000000u, 0},
             {0, 0x80000000u, 0x3f800000u, 0xdeadbeefu}},
            {{0x7fffffffu, 0xffffffffu, 0x40000000u, 0x12345678u},
             {0xff800000u, 0xffc00000u, 0xc0000000u, 1},
             {0x7f800000u, 0x7fffffffu, 0x3f800000u, 2},
             {0x7f800000u, 0xffc00000u, 0x3f800000u, 0x12345678u}},
            {{1, 0x80000001u, 0xc0000000u, 0x7fc12345u},
             {0, 0x80000000u, 0xbf800000u, 3},
             {0x007fffffu, 0, 0x40000000u, 4},
             {1, 0x80000000u, 0xbf800000u, 0x7fc12345u}},
            // Lower/upper projection results exercise inside, both outside
            // directions, and exact bounds; W is inactive in this clamp.
            {{0x40000000u, 0x40400000u, 0x40800000u, 0},
             {0, 0, 0, 0}, {0x41200000u, 0x41200000u, 0x41200000u, 0},
             {0x40000000u, 0x40400000u, 0x40800000u, 0}, 0, 0, true},
            {{0xbf800000u, 0x40400000u, 0x40800000u, 0},
             {0, 0, 0, 0}, {0x41200000u, 0x41200000u, 0x41200000u, 0},
             {0, 0x40400000u, 0x40800000u, 0}, 0x80u, 0, true},
            {{0x40000000u, 0x41300000u, 0x40800000u, 0},
             {0, 0, 0, 0}, {0x41200000u, 0x41200000u, 0x41200000u, 0},
             {0x40000000u, 0x41200000u, 0x40800000u, 0}, 0, 0x40u, true},
            {{0, 0x41200000u, 0x40800000u, 0},
             {0, 0, 0, 0}, {0x41200000u, 0x41200000u, 0x41200000u, 0},
             {0, 0x41200000u, 0x40800000u, 0}, 8u, 4u, true},
        };
        constexpr uint32_t object = 0x100;
        for (const auto& test : cases) for (uint32_t stale : {0u, 0xa5a5u}) {
            alignas(16) uint8_t memory[0x400]{};
            std::memcpy(memory + object + 0xd0, test.position.data(), 16);
            std::memcpy(memory + object + 0x110, test.lower.data(), 16);
            std::memcpy(memory + object + 0x120, test.upper.data(), 16);
            R5900Context context{};
            auto* ctx = &context;
            SET_GPR_U64(ctx, 4, object);
            SET_GPR_U64(ctx, 31, 0x1234);
            ctx->vu0_mac_flags = stale;
            ctx->vu0_status = 0x5a5;
            observed_first_mac_read = 0xffffffffu;
            clamp(memory, ctx);
            Vec actual;
            std::memcpy(actual.data(), memory + object + 0xd0, 16);
            const uint32_t first = observed_first_mac_read, second = GPR_U32(ctx, 13);
            const uint32_t first_current = (first & 0xfu ? 1u : 0u) | (first & 0xf0u ? 2u : 0u);
            const uint32_t second_current = (second & 0xfu ? 1u : 0u) | (second & 0xf0u ? 2u : 0u);
            const uint32_t expected_status = (0x5a5u & 0xff0u) |
                ((first_current | second_current) << 6) | second_current;
            if (actual != test.expected || ctx->vu0_mac_flags != second ||
                ctx->vu0_status != expected_status ||
                GPR_U32(ctx, 12) != (first | second) ||
                GPR_U32(ctx, 2) != ((first | second) & 0xe0u) ||
                (test.check_mac && (first != test.first_mac || second != test.second_mac)) ||
                ctx->pc != 0x1234u)
                throw std::runtime_error("prepared VU movement clamp regression");
        }
        std::cout << "Prepared VU movement clamp positions and MAC flag reads passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
