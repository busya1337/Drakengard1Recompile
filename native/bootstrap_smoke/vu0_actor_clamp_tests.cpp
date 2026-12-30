#include "ps2_runtime_macros.h"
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

    // PREPARED_ACTOR_CLAMP_SEQUENCES

int main() {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
#endif
    try {
        using Vec = std::array<uint32_t, 4>;
        using Clamp = void (*)(uint8_t*, R5900Context*);
        struct Case {
            Vec position, lower, upper, expected;
        };
        const Case cases[] = {
            {{0x464b4000u, 0xc64b4000u, 0x464b4000u, 0xdeadbeefu},
             {0xffffffffu, 0xffffffffu, 0xffffffffu, 0x3f800000u},
             {0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0x3f800000u},
             {0x464b4000u, 0xc64b4000u, 0x464b4000u, 0xdeadbeefu}},
            {{0x464b4000u, 0xc64b4000u, 0xc64b4000u, 0x12345678u},
             {0xffffffffu, 0xffffffffu, 0xffffffffu, 0x3f800000u},
             {0x7fffffffu, 0, 0, 0x3f800000u},
             {0x464b4000u, 0xc64b4000u, 0xc64b4000u, 0x12345678u}},
            {{0x41200000u, 0x464b4000u, 0xc64b4000u, 0x7fc12345u},
             {0xc64b4000u, 0xc64b4000u, 0xc64b4000u, 0},
             {0x7fffffffu, 0, 0x7fffffffu, 0x3f800000u},
             {0x41200000u, 0, 0xc64b4000u, 0x7fc12345u}},
            {{0x41200000u, 0xc64b4000u, 0x464b4000u, 0x7fc54321u},
             {0xc64b4000u, 0xc64b4000u, 0xc64b4000u, 0},
             {0x7fffffffu, 0, 0x7fffffffu, 0x3f800000u},
             {0x41200000u, 0xc64b4000u, 0x464b4000u, 0x7fc54321u}},
            {{0x40800000u, 0xc0800000u, 0x41400000u, 0xdeadbeefu},
             {0xc0000000u, 0xc0400000u, 0, 0x3f800000u},
             {0x40400000u, 0x40000000u, 0x41200000u, 0x3f800000u},
             {0x40400000u, 0xc0400000u, 0x41200000u, 0xdeadbeefu}},
        };
        constexpr uint32_t object = 0x100;
        const Clamp clamps[] = {clamp_actor_0, clamp_actor_1};
        const uint32_t last_pc[] = {0x1360b4u, 0x137d18u};

        for (size_t actor = 0; actor < std::size(clamps); ++actor) {
            for (const auto& test : cases) {
                alignas(16) uint8_t memory[0x500];
                std::memset(memory, 0xcd, sizeof(memory));
                std::memcpy(memory + object + 0x80, test.position.data(), 16);
                std::memcpy(memory + object + 0x230, test.upper.data(), 16);
                std::memcpy(memory + object + 0x240, test.lower.data(), 16);
                uint8_t before[sizeof(memory)];
                std::memcpy(before, memory, sizeof(memory));

                R5900Context context{};
                auto* ctx = &context;
                SET_GPR_U64(ctx, 3, object);
                ctx->vu0_mac_flags = 0xa5a5u;
                ctx->vu0_status = 0x5a5u;
                clamps[actor](memory, ctx);

                Vec actual;
                std::memcpy(actual.data(), memory + object + 0x80, 16);
                bool unrelated_memory_unchanged = true;
                for (size_t byte = 0; byte < sizeof(memory); ++byte) {
                    if (byte >= object + 0x80 && byte < object + 0x90) continue;
                    if (memory[byte] != before[byte]) {
                        unrelated_memory_unchanged = false;
                        break;
                    }
                }
                if (actual != test.expected ||
                    ctx->vu0_mac_flags != 0xa5a5u || ctx->vu0_status != 0x5a5u ||
                    !unrelated_memory_unchanged || ctx->pc != last_pc[actor])
                    throw std::runtime_error("prepared actor clamp synthetic regression");
            }
        }
        std::cout << "Prepared VU actor clamps passed synthetic bounds, W, MAC/status, and memory checks\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
