#pragma once

#include "ps2_runtime.h"

inline void ps2_mmi_pmulth(R5900Context* ctx, unsigned rs, unsigned rt, unsigned rd)
{
    alignas(16) int16_t a[8], b[8];
    alignas(16) int32_t p[8];
    alignas(16) uint32_t result[4];
    const __m128i rsVec = rs == 0 ? _mm_setzero_si128() : ctx->r[rs];
    const __m128i rtVec = rt == 0 ? _mm_setzero_si128() : ctx->r[rt];
    std::memcpy(a, &rsVec, sizeof(a));
    std::memcpy(b, &rtVec, sizeof(b));
    for (unsigned i = 0; i < 8; ++i) p[i] = static_cast<int32_t>(a[i]) * b[i];
    std::memcpy(&ctx->lo, p, 8);
    std::memcpy(&ctx->hi, p + 2, 8);
    std::memcpy(&ctx->lo1, p + 4, 8);
    std::memcpy(&ctx->hi1, p + 6, 8);
    result[0] = static_cast<uint32_t>(p[0]);
    result[1] = static_cast<uint32_t>(p[2]);
    result[2] = static_cast<uint32_t>(p[4]);
    result[3] = static_cast<uint32_t>(p[6]);
    if (rd != 0) std::memcpy(&ctx->r[rd], result, sizeof(result));
}

inline void ps2_mmi_phmsbh(R5900Context* ctx, unsigned rs, unsigned rt, unsigned rd)
{
    alignas(16) int16_t a[8], b[8];
    alignas(16) int32_t product[8];
    alignas(16) uint32_t result[4];
    alignas(16) uint32_t bank[2];
    const __m128i rsVec = rs == 0 ? _mm_setzero_si128() : ctx->r[rs];
    const __m128i rtVec = rt == 0 ? _mm_setzero_si128() : ctx->r[rt];
    std::memcpy(a, &rsVec, sizeof(a));
    std::memcpy(b, &rtVec, sizeof(b));
    for (unsigned i = 0; i < 8; ++i) product[i] = static_cast<int32_t>(a[i]) * b[i];
    for (unsigned i = 0; i < 4; ++i) {
        const uint32_t odd = static_cast<uint32_t>(product[2 * i + 1]);
        const uint32_t diff = static_cast<uint32_t>(product[2 * i + 1] - product[2 * i]);
        bank[0] = diff;
        bank[1] = ~odd;
        if (i == 0) std::memcpy(&ctx->lo, bank, sizeof(bank));
        else if (i == 1) std::memcpy(&ctx->hi, bank, sizeof(bank));
        else if (i == 2) std::memcpy(&ctx->lo1, bank, sizeof(bank));
        else std::memcpy(&ctx->hi1, bank, sizeof(bank));
        result[i] = diff;
    }
    if (rd != 0) std::memcpy(&ctx->r[rd], result, sizeof(result));
}

inline __m128i ps2_mmi_pmfhl_uw(const R5900Context* ctx)
{
    return _mm_setr_epi32(static_cast<uint32_t>(ctx->lo >> 32),
                          static_cast<uint32_t>(ctx->hi >> 32),
                          static_cast<uint32_t>(ctx->lo1 >> 32),
                          static_cast<uint32_t>(ctx->hi1 >> 32));
}

inline __m128i ps2_mmi_pmfhl_lh(const R5900Context* ctx)
{
    return _mm_setr_epi16(static_cast<int16_t>(ctx->lo),
                          static_cast<int16_t>(ctx->lo >> 32),
                          static_cast<int16_t>(ctx->hi),
                          static_cast<int16_t>(ctx->hi >> 32),
                          static_cast<int16_t>(ctx->lo1),
                          static_cast<int16_t>(ctx->lo1 >> 32),
                          static_cast<int16_t>(ctx->hi1),
                          static_cast<int16_t>(ctx->hi1 >> 32));
}

inline __m128i ps2_mmi_pinteh(__m128i rs, __m128i rt)
{
    alignas(16) uint16_t a[8], b[8], out[8];
    std::memcpy(a, &rs, sizeof(a));
    std::memcpy(b, &rt, sizeof(b));
    for (unsigned i = 0; i < 4; ++i) {
        out[2 * i] = b[2 * i];
        out[2 * i + 1] = a[2 * i];
    }
    __m128i result;
    std::memcpy(&result, out, sizeof(result));
    return result;
}

inline __m128i ps2_mmi_pexeh(__m128i rt)
{
    constexpr int shuffle = _MM_SHUFFLE(3, 0, 1, 2);
    return _mm_shufflelo_epi16(_mm_shufflehi_epi16(rt, shuffle), shuffle);
}

inline __m128i ps2_mmi_psllvw_zero(__m128i rt)
{
    const __m128i words = _mm_shuffle_epi32(rt, _MM_SHUFFLE(2, 0, 2, 0));
    return _mm_unpacklo_epi32(words, _mm_srai_epi32(words, 31));
}

inline __m128i ps2_mmi_pexew(__m128i rt)
{
    return _mm_shuffle_epi32(rt, _MM_SHUFFLE(3, 0, 1, 2));
}

inline __m128i ps2_mmi_prot3w(__m128i rt)
{
    return _mm_shuffle_epi32(rt, _MM_SHUFFLE(3, 0, 2, 1));
}

inline void ps2_mmi_madd(R5900Context* ctx, unsigned rs, unsigned rt, unsigned rd)
{
    const int32_t lhs = rs == 0 ? 0 : _mm_cvtsi128_si32(ctx->r[rs]);
    const int32_t rhs = rt == 0 ? 0 : _mm_cvtsi128_si32(ctx->r[rt]);
    const uint64_t acc =
        ((ctx->hi & 0xFFFFFFFFull) << 32) | (ctx->lo & 0xFFFFFFFFull);
    const uint64_t result = acc + static_cast<uint64_t>(
        static_cast<int64_t>(lhs) * static_cast<int64_t>(rhs));
    const auto sign_extend32 = [](uint32_t value) {
        return static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(value)));
    };
    ctx->lo = sign_extend32(static_cast<uint32_t>(result));
    ctx->hi = sign_extend32(static_cast<uint32_t>(result >> 32));
    if (rd != 0) {
        alignas(16) uint64_t lanes[2];
        std::memcpy(lanes, &ctx->r[rd], sizeof(lanes));
        lanes[0] = sign_extend32(static_cast<uint32_t>(result));
        std::memcpy(&ctx->r[rd], lanes, sizeof(lanes));
    }
}
