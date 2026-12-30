#include "mmi_isa.h"
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

static std::array<uint32_t, 4> lanes(const __m128i& value) {
    std::array<uint32_t, 4> out{};
    std::memcpy(out.data(), &value, sizeof(value));
    return out;
}

static std::array<uint64_t, 4> banks(const R5900Context& ctx) {
    return {ctx.lo, ctx.hi, ctx.lo1, ctx.hi1};
}

int main() {
#ifdef _WIN32
    SetErrorMode(0x0001 | 0x0002 | 0x8000);
#endif
    try {
        constexpr std::array<int16_t, 8> rs{
            -32768, -32768, 32767, 32767, 123, -234, -32768, 32767};
        constexpr std::array<int16_t, 8> rt{
            -32768, 32767, -32768, 32767, -456, 321, 32767, -32768};
        constexpr std::array<uint32_t, 4> expected_rd{
            0x80008000u, 0x7ffe8001u, 0xffffb5aeu, 0u};
        constexpr std::array<uint64_t, 4> expected_banks{
            0x3fff7fff80008000ull, 0xc000fffe7ffe8001ull,
            0x00012569ffffb5aeull, 0x3fff7fff00000000ull};
        constexpr std::array<uint32_t, 4> expected_uw{
            0x3fff7fffu, 0xc000fffeu, 0x00012569u, 0x3fff7fffu};
        constexpr std::array<uint16_t, 8> expected_lh{
            0x8000u, 0x7fffu, 0x8001u, 0xfffeu, 0xb5aeu, 0x2569u, 0u, 0x7fffu};
        constexpr std::array<uint32_t, 4> expected_mul_rd{
            0x40000000u, 0xc0008000u, 0xffff24e8u, 0xc0008000u};
        constexpr std::array<uint64_t, 4> expected_mul_banks{
            0xc000800040000000ull, 0x3fff0001c0008000ull,
            0xfffeda96ffff24e8ull, 0xc0008000c0008000ull};

        R5900Context rs_alias{};
        std::memcpy(&rs_alias.r[3], rs.data(), sizeof(rs));
        std::memcpy(&rs_alias.r[4], rt.data(), sizeof(rt));
        ps2_mmi_phmsbh(&rs_alias, 3, 4, 3);
        check(lanes(rs_alias.r[3]) == expected_rd, "PHMSBH Rd=Rs lanes");
        check(banks(rs_alias) == expected_banks, "PHMSBH four distinct banks");

        R5900Context snapshot = rs_alias;
        check(banks(snapshot) == expected_banks &&
              lanes(snapshot.r[3]) == expected_rd, "PHMSBH context copy");

        std::array<uint16_t, 8> lh{};
        const __m128i lh_value = ps2_mmi_pmfhl_lh(&rs_alias);
        std::memcpy(lh.data(), &lh_value, sizeof(lh));
        check(lh == expected_lh, "PHMSBH PMFHL.LH scalar-reader order");
        check(lanes(ps2_mmi_pmfhl_uw(&rs_alias)) == expected_uw,
              "PHMSBH PMFHL.UW scalar-reader order");

        R5900Context pmulth_rs_alias{};
        std::memcpy(&pmulth_rs_alias.r[3], rs.data(), sizeof(rs));
        std::memcpy(&pmulth_rs_alias.r[4], rt.data(), sizeof(rt));
        ps2_mmi_pmulth(&pmulth_rs_alias, 3, 4, 3);
        check(lanes(pmulth_rs_alias.r[3]) == expected_mul_rd &&
              banks(pmulth_rs_alias) == expected_mul_banks, "PMULTH Rd=Rs and banks");

        R5900Context pmulth_rt_alias{};
        std::memcpy(&pmulth_rt_alias.r[5], rs.data(), sizeof(rs));
        std::memcpy(&pmulth_rt_alias.r[6], rt.data(), sizeof(rt));
        ps2_mmi_pmulth(&pmulth_rt_alias, 5, 6, 6);
        check(lanes(pmulth_rt_alias.r[6]) == expected_mul_rd &&
              banks(pmulth_rt_alias) == expected_mul_banks, "PMULTH Rd=Rt");

        R5900Context pmulth_rd_zero{};
        pmulth_rd_zero.r[0] = _mm_set1_epi32(0x2468ace0);
        std::memcpy(&pmulth_rd_zero.r[7], rs.data(), sizeof(rs));
        std::memcpy(&pmulth_rd_zero.r[8], rt.data(), sizeof(rt));
        ps2_mmi_pmulth(&pmulth_rd_zero, 7, 8, 0);
        check(lanes(pmulth_rd_zero.r[0]) == std::array<uint32_t, 4>{
                  0x2468ace0u, 0x2468ace0u, 0x2468ace0u, 0x2468ace0u} &&
              banks(pmulth_rd_zero) == expected_mul_banks, "PMULTH Rd=0");

        constexpr std::array<uint16_t, 8> pin_rs{0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17};
        constexpr std::array<uint16_t, 8> pin_rt{0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27};
        constexpr std::array<uint16_t, 8> expected_pin{0x20, 0x10, 0x22, 0x12,
                                                       0x24, 0x14, 0x26, 0x16};
        __m128i pin_rs_vec, pin_rt_vec;
        std::memcpy(&pin_rs_vec, pin_rs.data(), sizeof(pin_rs_vec));
        std::memcpy(&pin_rt_vec, pin_rt.data(), sizeof(pin_rt_vec));
        const __m128i pin_value = ps2_mmi_pinteh(pin_rs_vec, pin_rt_vec);
        std::array<uint16_t, 8> pin_lanes{};
        std::memcpy(pin_lanes.data(), &pin_value, sizeof(pin_lanes));
        check(pin_lanes == expected_pin, "PINTEH even-halfword interleave");

        constexpr std::array<int16_t, 8> pexeh_input{200, 5, 100, 1, 50, 2, -100, 8};
        constexpr std::array<int16_t, 8> expected_pexeh{100, 5, 200, 1, -100, 2, 50, 8};
        __m128i pexeh_value;
        std::memcpy(&pexeh_value, pexeh_input.data(), sizeof(pexeh_value));
        pexeh_value = ps2_mmi_pexeh(pexeh_value);
        std::array<int16_t, 8> pexeh_lanes{};
        std::memcpy(pexeh_lanes.data(), &pexeh_value, sizeof(pexeh_lanes));
        check(pexeh_lanes == expected_pexeh, "PEXEH exchanges even halfwords");

        constexpr std::array<uint32_t, 4> negative_then_positive{
            0x80000001u, 0x12345678u, 0x7fffffffu, 0x87654321u};
        constexpr std::array<uint64_t, 2> expected_negative_then_positive{
            0xffffffff80000001ull, 0x000000007fffffffull};
        __m128i psllvw_input;
        std::memcpy(&psllvw_input, negative_then_positive.data(), sizeof(psllvw_input));
        std::array<uint64_t, 2> psllvw_lanes{};
        const __m128i psllvw_value = ps2_mmi_psllvw_zero(psllvw_input);
        std::memcpy(psllvw_lanes.data(), &psllvw_value, sizeof(psllvw_lanes));
        check(psllvw_lanes == expected_negative_then_positive,
              "PSLLVW Rs=0 sign-extends lanes 0 and 2");

        constexpr std::array<uint32_t, 4> positive_then_negative{
            0x7fffffffu, 0x87654321u, 0x80000001u, 0x12345678u};
        constexpr std::array<uint64_t, 2> expected_positive_then_negative{
            0x000000007fffffffull, 0xffffffff80000001ull};
        std::memcpy(&psllvw_input, positive_then_negative.data(), sizeof(psllvw_input));
        const __m128i reverse_psllvw_value = ps2_mmi_psllvw_zero(psllvw_input);
        std::memcpy(psllvw_lanes.data(), &reverse_psllvw_value, sizeof(psllvw_lanes));
        check(psllvw_lanes == expected_positive_then_negative,
              "PSLLVW Rs=0 handles opposite lane signs");

        const auto ppachZero = [](const __m128i& value) {
            std::array<uint16_t, 8> input{}, output{};
            std::memcpy(input.data(), &value, sizeof(value));
            for (unsigned i = 0; i < 4; ++i) output[i] = input[2 * i];
            __m128i packed;
            std::memcpy(&packed, output.data(), sizeof(packed));
            return packed;
        };
        const auto runPpachPhmsbhChain = [&](const std::array<int16_t, 8>& left,
                                             const std::array<int16_t, 8>& right) {
            __m128i left_value, right_value;
            std::memcpy(&left_value, left.data(), sizeof(left_value));
            std::memcpy(&right_value, right.data(), sizeof(right_value));
            R5900Context chained{};
            chained.r[1] = ppachZero(left_value);
            chained.r[2] = ppachZero(ps2_mmi_pexeh(right_value));
            ps2_mmi_phmsbh(&chained, 1, 2, 3);
            const __m128i parity = _mm_xor_si128(chained.r[3], _mm_cvtsi64_si128(0x80000000ull));
            return ps2_mmi_psllvw_zero(parity);
        };
        constexpr std::array<int16_t, 8> chainLeft{10, 101, 20, 102, 30, 103, 40, 104};
        constexpr std::array<int16_t, 8> chainRightNegative{4, 105, 10, 106, 30, 107, 11, 108};
        constexpr std::array<int16_t, 8> chainRightNonnegative{20, 105, 10, 106, 11, 107, 30, 108};
        constexpr std::array<uint64_t, 2> expected_negative_chain{
            0x000000007fffffecull, 0x0000000000000000ull};
        constexpr std::array<uint64_t, 2> expected_nonnegative_chain{
            0xffffffff8000012cull, 0x0000000000000000ull};
        const __m128i negative_chain = runPpachPhmsbhChain(chainLeft, chainRightNegative);
        const __m128i nonnegative_chain = runPpachPhmsbhChain(chainLeft, chainRightNonnegative);
        std::memcpy(psllvw_lanes.data(), &negative_chain, sizeof(psllvw_lanes));
        check(psllvw_lanes == expected_negative_chain,
              "PPACH-PHMSBH sign-bit XOR-PSLLVW negative input");
        std::memcpy(psllvw_lanes.data(), &nonnegative_chain, sizeof(psllvw_lanes));
        check(psllvw_lanes == expected_nonnegative_chain,
              "PPACH-PHMSBH sign-bit XOR-PSLLVW nonnegative input");

        R5900Context rt_alias{};
        std::memcpy(&rt_alias.r[5], rs.data(), sizeof(rs));
        std::memcpy(&rt_alias.r[6], rt.data(), sizeof(rt));
        ps2_mmi_phmsbh(&rt_alias, 5, 6, 6);
        check(lanes(rt_alias.r[6]) == expected_rd && banks(rt_alias) == expected_banks,
              "PHMSBH Rd=Rt alias");

        R5900Context rd_zero{};
        rd_zero.r[0] = _mm_set1_epi32(0x13579bdf);
        std::memcpy(&rd_zero.r[7], rs.data(), sizeof(rs));
        std::memcpy(&rd_zero.r[8], rt.data(), sizeof(rt));
        ps2_mmi_phmsbh(&rd_zero, 7, 8, 0);
        check(lanes(rd_zero.r[0]) == std::array<uint32_t, 4>{
                  0x13579bdfu, 0x13579bdfu, 0x13579bdfu, 0x13579bdfu},
              "PHMSBH Rd=0 changed GPR0");
        check(banks(rd_zero) == expected_banks, "PHMSBH Rd=0 suppressed banks");

        constexpr std::array<uint64_t, 4> zero_source_banks{
            0xffffffff00000000ull, 0xffffffff00000000ull,
            0xffffffff00000000ull, 0xffffffff00000000ull};
        R5900Context rs_zero{};
        rs_zero.r[0] = _mm_set1_epi16(7);
        std::memcpy(&rs_zero.r[9], rt.data(), sizeof(rt));
        ps2_mmi_phmsbh(&rs_zero, 0, 9, 9);
        check(lanes(rs_zero.r[9]) == std::array<uint32_t, 4>{} &&
              banks(rs_zero) == zero_source_banks, "PHMSBH Rs=0 semantics");

        R5900Context rt_zero{};
        rt_zero.r[0] = _mm_set1_epi16(9);
        std::memcpy(&rt_zero.r[10], rs.data(), sizeof(rs));
        ps2_mmi_phmsbh(&rt_zero, 10, 0, 10);
        check(lanes(rt_zero.r[10]) == std::array<uint32_t, 4>{} &&
              banks(rt_zero) == zero_source_banks, "PHMSBH Rt=0 semantics");

        constexpr std::array<uint32_t, 4> exchange_input{
            0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u};
        __m128i exchange_value;
        std::memcpy(&exchange_value, exchange_input.data(), sizeof(exchange_value));
        const __m128i pexew_value = ps2_mmi_pexew(exchange_value);
        std::array<uint32_t, 4> exchange_lanes{};
        std::memcpy(exchange_lanes.data(), &pexew_value, sizeof(exchange_lanes));
        check(exchange_lanes == std::array<uint32_t, 4>{
                  0x33333333u, 0x22222222u, 0x11111111u, 0x44444444u},
              "PEXEW lane order");
        const __m128i old_pexew =
            _mm_shuffle_epi32(exchange_value, _MM_SHUFFLE(2, 3, 0, 1));
        std::memcpy(exchange_lanes.data(), &old_pexew, sizeof(exchange_lanes));
        check(exchange_lanes == std::array<uint32_t, 4>{
                  0x22222222u, 0x11111111u, 0x44444444u, 0x33333333u},
              "old PEXEW swapped different lanes");
        const __m128i prot3w_value = ps2_mmi_prot3w(exchange_value);
        std::memcpy(exchange_lanes.data(), &prot3w_value, sizeof(exchange_lanes));
        check(exchange_lanes == std::array<uint32_t, 4>{
                  0x22222222u, 0x33333333u, 0x11111111u, 0x44444444u},
              "PROT3W lane order");
        const __m128i old_prot3w =
            _mm_shuffle_epi32(exchange_value, _MM_SHUFFLE(0, 3, 2, 1));
        std::memcpy(exchange_lanes.data(), &old_prot3w, sizeof(exchange_lanes));
        check(exchange_lanes == std::array<uint32_t, 4>{
                  0x22222222u, 0x33333333u, 0x44444444u, 0x11111111u},
              "old PROT3W rotated all four words");

        R5900Context madd_ctx{};
        madd_ctx.r[3] = _mm_set_epi64x(0xAAAAAAAAAAAAAAAAull,
                                      static_cast<int64_t>(7));
        madd_ctx.r[4] = _mm_set_epi64x(0xBBBBBBBBBBBBBBBBull,
                                      static_cast<uint64_t>(static_cast<int64_t>(-3)));
        madd_ctx.r[5] = _mm_set_epi64x(0x0123456789ABCDEFull, 0);
        madd_ctx.lo = 0;
        madd_ctx.hi = 0;
        ps2_mmi_madd(&madd_ctx, 3, 4, 5);
        check(lanes(madd_ctx.r[5]) == std::array<uint32_t, 4>{
                  0xFFFFFFEBu, 0xFFFFFFFFu, 0x89ABCDEFu, 0x01234567u},
              "MADD writes result and preserves upper 64 bits");
        check(madd_ctx.lo == 0xFFFFFFFFFFFFFFEBull &&
              madd_ctx.hi == 0xFFFFFFFFFFFFFFFFull,
              "MADD writes 128-bit sign-extended HI/LO lanes");

        R5900Context madd_zero{};
        madd_zero.r[0] = _mm_set1_epi32(0x5A5A5A5A);
        madd_zero.r[2] = _mm_set_epi64x(0, 0x80000000ull);
        madd_zero.r[3] = _mm_set_epi64x(0, 0x80000000ull);
        madd_zero.hi = 0x00000000FFFFFFFFull;
        madd_zero.lo = 0xFFFFFFFF00000000ull;
        ps2_mmi_madd(&madd_zero, 2, 3, 0);
        check(lanes(madd_zero.r[0]) ==
                  std::array<uint32_t, 4>{0x5A5A5A5Au, 0x5A5A5A5Au,
                                          0x5A5A5A5Au, 0x5A5A5A5Au},
              "MADD Rd=0 keeps GPR0");
        check(madd_zero.lo == 0x0000000000000000ull &&
              madd_zero.hi == 0x000000003FFFFFFFull,
              "MADD extreme wrapped product");

        std::cout << "Production PHMSBH helper synthetic vectors passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
