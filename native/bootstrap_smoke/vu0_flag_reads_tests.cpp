#include "ps2_runtime_macros.h"
#include "ee_vu0_sub.h"
#include <array>
#include <iostream>
#include <stdexcept>

using Vec = std::array<float, 4>;

static __m128 vf(const Vec& value) {
    return _mm_loadu_ps(value.data());
}

static void vmaddw_flag_reads(R5900Context* ctx) {
    // PREPARED_VMADDW_FLAG_READS
}

static void sticky_sub_flag_reads(R5900Context* ctx) {
    // PREPARED_STICKY_SUB_FLAG_READS
}

static void overlapping_pair_flag_reads(R5900Context* ctx) {
    // PREPARED_OVERLAPPING_PAIR_FLAG_READS
}

static void overlapping_triple_flag_reads(R5900Context* ctx) {
    // PREPARED_OVERLAPPING_TRIPLE_FLAG_READS
}

static void vmul_flag_reads(R5900Context* ctx) {
    // PREPARED_VMUL_FLAG_READS
}

int main() {
    try {
        {
            R5900Context context{};
            auto* ctx = &context;
            context.vu0_status = 0x500;
            context.vu0_mac_flags = 0xa5a5u;
            context.vu0_acc = vf({0, 0, 0, 0});
            context.vu0_vf[7] = vf({1, 2, 3, 4});
            context.vu0_vf[8] = vf({9, 8, 7, 2});
            vmaddw_flag_reads(ctx);
            if (context.vu0_mac_flags != 0u || GPR_U32(ctx, 2) != 0u ||
                context.vu0_status != 0x500u)
                throw std::runtime_error("VMADDW positive W/stale MAC regression");
        }
        {
            R5900Context context{};
            auto* ctx = &context;
            context.vu0_status = 0x500;
            context.vu0_mac_flags = 0xa5a5u;
            context.vu0_acc = vf({0, 0, 0, 0});
            context.vu0_vf[7] = vf({1, 2, 3, -4});
            context.vu0_vf[8] = vf({9, 8, 7, 1});
            vmaddw_flag_reads(ctx);
            if (context.vu0_mac_flags != 0x10u || GPR_U32(ctx, 2) != 0x10u ||
                context.vu0_status != 0x582u)
                throw std::runtime_error("VMADDW negative W/stale MAC regression");
        }
        {
            R5900Context context{};
            auto* ctx = &context;
            context.vu0_status = 0x500;
            context.vu0_mac_flags = 0xa5a5u;
            context.vu0_acc = vf({0, 0, 0, 0});
            context.vu0_vf[7] = vf({2, -1, 0, 0});
            context.vu0_vf[8] = vf({9, 8, 7, 2});
            vmaddw_flag_reads(ctx);
            if (context.vu0_mac_flags != 0x43u || GPR_U32(ctx, 2) != 1u ||
                context.vu0_status != 0x5c3u)
                throw std::runtime_error("VMADDW zero W mask regression");
        }
        {
            R5900Context context{};
            auto* ctx = &context;
            context.vu0_status = 0x500;
            context.vu0_vf[0] = vf({0, 0, 0, 1});
            context.vu0_vf[8] = vf({1, 3, 0, 0});
            context.vu0_vf[9] = vf({2, 0, 0, 0});
            sticky_sub_flag_reads(ctx);
            if (context.vu0_mac_flags != 0x80u || GPR_U32(ctx, 2) != 0xc0u ||
                context.vu0_status != 0x5c2u)
                throw std::runtime_error("Sticky STATUS SUB flag regression");
        }
        {
            R5900Context context{};
            auto* ctx = &context;
            context.vu0_vf[9] = vf({1, 3, 0, 1});
            context.vu0_vf[10] = vf({2, 3, 1, 0});
            context.vu0_vf[11] = vf({1, 5, 0, 3});
            context.vu0_mac_flags = 0xa5a5u;
            overlapping_pair_flag_reads(ctx);
            if (GPR_U32(ctx, 12) != 8u || GPR_U32(ctx, 13) != 0x84u)
                throw std::runtime_error("Overlapping delayed SUB pair snapshot regression");
        }
        {
            R5900Context context{};
            auto* ctx = &context;
            context.vu0_vf[28] = vf({2, 1, 2, 9});
            context.vu0_mac_flags = 0xa5a5u;
            overlapping_triple_flag_reads(ctx);
            if (GPR_U32(ctx, 24) != 0u || GPR_U32(ctx, 25) != 0x40u ||
                GPR_U32(ctx, 15) != 2u)
                throw std::runtime_error("Overlapping delayed SUB triple snapshot regression");
        }
        {
            R5900Context context{};
            auto* ctx = &context;
            context.vu0_vf[30] = vf({0, 2, 3, 4});
            context.vu0_vf[31] = vf({5, 6, 7, 8});
            context.vu0_vf[29] = vf({9, 9, 9, 9});
            context.vu0_mac_flags = 0xa5a5u;
            vmul_flag_reads(ctx);
            if (context.vu0_mac_flags != 8u || GPR_U32(ctx, 24) != 8u)
                throw std::runtime_error("VMUL.x MAC flag mask regression");
        }
        std::cout << "Prepared VU0 flag producer/read sequences passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
