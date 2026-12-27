#include "ps2_runtime_macros.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {
void require(bool condition) {
    if (!condition) throw std::runtime_error("generated EE FPU comparison binding failed");
}

void runCase(R5900Context* ctx, volatile const uint32_t* words, bool reverse,
             bool equal, bool less, bool lessEqual) {
    const uint32_t leftBits = words[reverse ? 1 : 0];
    const uint32_t rightBits = words[reverse ? 0 : 1];
    std::memcpy(&ctx->f[3], &leftBits, sizeof(leftBits));
    std::memcpy(&ctx->f[7], &rightBits, sizeof(rightBits));
    constexpr uint32_t retained = 0x5a123456u & ~0x800000u;

    ctx->fcr31 = retained;
    ctx->fcr31 = FPU_C_EQ_S(ctx->f[3], ctx->f[7])
        ? (ctx->fcr31 | 0x800000u) : (ctx->fcr31 & ~0x800000u);
    require(ctx->fcr31 == (retained | (equal ? 0x800000u : 0u)));
    ctx->fcr31 = retained | 0x800000u;
    ctx->fcr31 = FPU_C_OLT_S(ctx->f[3], ctx->f[7])
        ? (ctx->fcr31 | 0x800000u) : (ctx->fcr31 & ~0x800000u);
    require(ctx->fcr31 == (retained | (less ? 0x800000u : 0u)));
    ctx->fcr31 = retained | 0x800000u;
    ctx->fcr31 = FPU_C_OLE_S(ctx->f[3], ctx->f[7])
        ? (ctx->fcr31 | 0x800000u) : (ctx->fcr31 & ~0x800000u);
    require(ctx->fcr31 == (retained | (lessEqual ? 0x800000u : 0u)));
}
}

int main() {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
#endif
    try {
        R5900Context context{};
        auto* ctx = &context;
        const std::array<volatile uint32_t, 2> inputs[]{
            {0x3f800000u, 0x40000000u},
            {0xc0000000u, 0xbf800000u},
            {0xbf800000u, 0x3f800000u},
            {0x80000000u, 0x00000000u},
            {0x007fffffu, 0x80000001u},
            {0x00800000u, 0x007fffffu},
            {0x3f800000u, 0x7fffffffu},
            {0xffffffffu, 0xbf800000u},
            {0x7fffffffu, 0x7f800000u},
            {0xff800001u, 0xffc00000u},
            {0x7f7fffffu, 0x7f800000u},
            {0xff7fffffu, 0xff800000u},
            {0x7f800000u, 0x7f800001u},
            {0x7f800001u, 0x7f800000u},
            {0xff800000u, 0xff800001u},
            {0xff800001u, 0xff800000u},
            {0xff800001u, 0xffc00000u},
            {0xffc00000u, 0xff800001u},
            {0x7f800001u, 0x7fffffffu},
            {0xff7fffffu, 0xffffffffu},
            {0x7fc12345u, 0x7fc12345u},
            {0xffc12345u, 0xffc12345u},
            {0x3f800000u, 0x3f800001u},
        };
        struct Expected { bool equal, less, lessEqual; };
        constexpr std::array expected{
            Expected{false, true, true}, Expected{false, true, true},
            Expected{false, true, true}, Expected{true, false, true},
            Expected{true, false, true}, Expected{false, false, false},
            Expected{false, true, true}, Expected{false, true, true},
            Expected{false, false, false}, Expected{false, false, false},
            Expected{false, true, true}, Expected{false, false, false},
            Expected{false, true, true}, Expected{false, false, false},
            Expected{false, false, false}, Expected{false, true, true},
            Expected{false, false, false}, Expected{false, true, true},
            Expected{false, true, true}, Expected{false, false, false},
            Expected{true, false, true}, Expected{true, false, true},
            Expected{false, true, true},
        };
        for (size_t i = 0; i < std::size(inputs); ++i) {
            const auto& item = expected[i];
            runCase(ctx, inputs[i].data(), false, item.equal, item.less, item.lessEqual);
            runCase(ctx, inputs[i].data(), true, item.equal, !item.equal && !item.less, !item.less);
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "Generated EE FPU comparison binding passed\n";
}
