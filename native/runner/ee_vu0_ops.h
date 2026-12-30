#pragma once
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <immintrin.h>

// Correctness helpers for generated macro-VU and EE scalar sites whose pinned
// emitter output relies on host float/integer or EE-RAM behavior. Keep this
// header self-contained so the preparer can include it before runtime headers.
namespace drakengard {
inline constexpr uint32_t eePs2FloatMaxBits = 0x7FFFFFFFu;
inline constexpr uint32_t eePs2FloatExpMask = 0x7F800000u;
inline constexpr uint32_t eePs2FloatSignMask = 0x80000000u;

inline bool eePs2FloatIsZero(float value) {
    return (std::bit_cast<uint32_t>(value) & eePs2FloatExpMask) == 0u;
}

inline bool eePs2FloatIsNegative(float value) {
    return (std::bit_cast<uint32_t>(value) & eePs2FloatSignMask) != 0u;
}

inline bool eePs2FloatSpecial(float x) {
    const uint32_t t = std::bit_cast<uint32_t>(x) & 0x7FFFFFFFu;
    return t != 0u && (t - 0x00800000u) >= 0x7F000000u;
}

inline double eePs2ToDouble(float x) {
    uint32_t b = std::bit_cast<uint32_t>(x);
    const uint32_t exponent = b & eePs2FloatExpMask;
    if (exponent == 0u)
        return static_cast<double>(std::bit_cast<float>(b & eePs2FloatSignMask));
    if (exponent == eePs2FloatExpMask)
        return static_cast<double>(std::bit_cast<float>(b - 0x00800000u)) * 2.0;
    return static_cast<double>(x);
}

inline float eePs2FromDouble(double d) {
    const double magnitude = std::fabs(d);
    const uint32_t sign = std::signbit(d) ? eePs2FloatSignMask : 0u;
    if (magnitude >= 0x1p129)
        return std::bit_cast<float>(sign | eePs2FloatMaxBits);
    if (magnitude < 0x1p-126)
        return std::bit_cast<float>(sign);
    if (magnitude >= 0x1p128) {
        const uint32_t b = std::bit_cast<uint32_t>(static_cast<float>(d * 0.5));
        if ((b & eePs2FloatExpMask) == eePs2FloatExpMask)
            return std::bit_cast<float>(sign | eePs2FloatMaxBits);
        return std::bit_cast<float>(b + 0x00800000u);
    }
    return static_cast<float>(d);
}

inline bool eePs2Fnormal(float r) {
    return (std::bit_cast<uint32_t>(r) * 2u + 0x01000000u) >= 0x02000000u;
}

inline bool eePs2FallNormal(float a, float b, float r) {
    const uint32_t sa = std::bit_cast<uint32_t>(a) * 2u + 0x01000000u;
    const uint32_t sb = std::bit_cast<uint32_t>(b) * 2u + 0x01000000u;
    const uint32_t sr = std::bit_cast<uint32_t>(r) * 2u + 0x01000000u;
    uint32_t lowest = sa < sb ? sa : sb;
    lowest = lowest < sr ? lowest : sr;
    return lowest >= 0x02000000u;
}

// FPU ADD.S/SUB.S align with one guard bit, read exponent 0 as zero and truncate.
inline float eePs2Ftrunc(double d) {
    const float r = static_cast<float>(d);
    if (std::fabs(static_cast<double>(r)) <= std::fabs(d))
        return r;
    uint32_t b = std::bit_cast<uint32_t>(r) - 1u;
    if ((b & eePs2FloatExpMask) == 0u)
        b &= eePs2FloatSignMask;
    return std::bit_cast<float>(b);
}

inline float eePs2FromDoubleTrunc(double d) {
    const double magnitude = std::fabs(d);
    const uint32_t sign = std::signbit(d) ? eePs2FloatSignMask : 0u;
    if (magnitude >= 0x1p129)
        return std::bit_cast<float>(sign | eePs2FloatMaxBits);
    if (magnitude < 0x1p-126)
        return std::bit_cast<float>(sign);
    if (magnitude >= 0x1p128)
        return std::bit_cast<float>(
            std::bit_cast<uint32_t>(eePs2Ftrunc(d * 0.5)) + 0x00800000u);
    return eePs2Ftrunc(d);
}

inline void eePs2Falign(float &a, float &b) {
    uint32_t ua = std::bit_cast<uint32_t>(a);
    uint32_t ub = std::bit_cast<uint32_t>(b);
    if ((ua & eePs2FloatExpMask) == 0u)
        ua &= eePs2FloatSignMask;
    if ((ub & eePs2FloatExpMask) == 0u)
        ub &= eePs2FloatSignMask;
    const int32_t diff = static_cast<int32_t>((ua >> 23) & 0xFFu) -
                         static_cast<int32_t>((ub >> 23) & 0xFFu);
    if (diff >= 25)
        ub &= eePs2FloatSignMask;
    else if (diff > 0)
        ub &= 0xFFFFFFFFu << (diff - 1);
    else if (diff <= -25)
        ua &= eePs2FloatSignMask;
    else if (diff < 0)
        ua &= 0xFFFFFFFFu << (-diff - 1);
    a = std::bit_cast<float>(ua);
    b = std::bit_cast<float>(ub);
}

inline float eePs2FpuAddSlow(float a, float b) {
    return eePs2FromDoubleTrunc(eePs2ToDouble(a) + eePs2ToDouble(b));
}

// Fast path: after eePs2Falign the exact sum fits in the float add's rounding
// error. TwoSum recovers that error; when s rounded away from zero, truncation
// is s - 1 ulp, with an exponent-0 decrement flushed to signed zero.
inline float eeFpuAddS(float a, float b) {
    eePs2Falign(a, b);
    const uint32_t ua = std::bit_cast<uint32_t>(a);
    const uint32_t ub = std::bit_cast<uint32_t>(b);
    const float s = a + b;
    if (!eePs2Fnormal(s) ||
        (ua & eePs2FloatExpMask) == eePs2FloatExpMask ||
        (ub & eePs2FloatExpMask) == eePs2FloatExpMask)
        return eePs2FpuAddSlow(a, b);
    const float bb = s - a;
    const float e = (a - (s - bb)) + (b - bb);
    const uint32_t sBits = std::bit_cast<uint32_t>(s);
    const uint32_t eBits = std::bit_cast<uint32_t>(e);
    const uint32_t signDiff = ((eBits ^ sBits) & eePs2FloatSignMask) >> 31;
    const uint32_t errorMagnitude = eBits & 0x7FFFFFFFu;
    const uint32_t errorNonZero = (errorMagnitude | (0u - errorMagnitude)) >> 31;
    const uint32_t away = signDiff & errorNonZero;
    uint32_t decremented = sBits - 1u;
    const uint32_t expField = decremented & eePs2FloatExpMask;
    const uint32_t expNonZero = (expField | (0u - expField)) >> 31;
    decremented &= (0u - expNonZero) | eePs2FloatSignMask;
    return _mm_cvtss_f32(_mm_blendv_ps(
        _mm_set_ss(s),
        _mm_castsi128_ps(_mm_cvtsi32_si128(static_cast<int32_t>(decremented))),
        _mm_castsi128_ps(_mm_set1_epi32(static_cast<int32_t>(0u - away)))));
}

inline float eeFpuSubS(float a, float b) {
    return eeFpuAddS(
        a, std::bit_cast<float>(std::bit_cast<uint32_t>(b) ^ eePs2FloatSignMask));
}

inline float eePs2FdivSlow(float a, float b) {
    const uint32_t ua = std::bit_cast<uint32_t>(a);
    const uint32_t ub = std::bit_cast<uint32_t>(b);
    if ((ub & eePs2FloatExpMask) == 0u)
        return std::bit_cast<float>(((ua ^ ub) & eePs2FloatSignMask) |
                                    eePs2FloatMaxBits);
    const float r = a / b;
    if (!(eePs2FloatSpecial(a) || eePs2FloatSpecial(b) || eePs2FloatSpecial(r)))
        return r;
    return eePs2FromDouble(eePs2ToDouble(a) / eePs2ToDouble(b));
}

inline float eePs2Fdiv(float a, float b) {
    const float r = a / b;
    return eePs2FallNormal(a, b, r) ? r : eePs2FdivSlow(a, b);
}

inline float eePs2FsqrtSlow(float a) {
    if ((std::bit_cast<uint32_t>(a) & eePs2FloatExpMask) == 0u)
        return 0.0f;
    return eePs2FromDouble(std::sqrt(std::fabs(eePs2ToDouble(a))));
}

inline float eePs2FrsqrtSlow(float a, float b) {
    if ((std::bit_cast<uint32_t>(b) & eePs2FloatExpMask) == 0u)
        return std::bit_cast<float>(
            (std::bit_cast<uint32_t>(a) & eePs2FloatSignMask) |
            eePs2FloatMaxBits);
    const float root = eePs2FromDouble(std::sqrt(std::fabs(eePs2ToDouble(b))));
    return eePs2FromDouble(eePs2ToDouble(a) / static_cast<double>(root));
}

inline constexpr uint16_t eeVuStatusI = 0x0010u;
inline constexpr uint16_t eeVuStatusD = 0x0020u;
inline constexpr uint16_t eeVuStatusIS = 0x0400u;
inline constexpr uint16_t eeVuStatusDS = 0x0800u;

inline float eeVu0Divide(uint16_t &status, float fs, float ft) {
    status &= static_cast<uint16_t>(~(eeVuStatusI | eeVuStatusD));
    if (eePs2FloatIsZero(ft))
        status |= eePs2FloatIsZero(fs) ? (eeVuStatusI | eeVuStatusIS)
                                       : (eeVuStatusD | eeVuStatusDS);
    return eePs2Fdiv(fs, ft);
}

inline float eeVu0Sqrt(uint16_t &status, float ft) {
    status &= static_cast<uint16_t>(~(eeVuStatusI | eeVuStatusD));
    if (eePs2FloatIsNegative(ft) && !eePs2FloatIsZero(ft))
        status |= static_cast<uint16_t>(eeVuStatusI | eeVuStatusIS);
    return eePs2FsqrtSlow(ft);
}

inline float eeVu0Rsqrt(uint16_t &status, float fs, float ft) {
    status &= static_cast<uint16_t>(~(eeVuStatusI | eeVuStatusD));
    if (eePs2FloatIsZero(ft))
        status |= eePs2FloatIsZero(fs) ? (eeVuStatusI | eeVuStatusIS)
                                       : (eeVuStatusD | eeVuStatusDS);
    else if (eePs2FloatIsNegative(ft))
        status |= static_cast<uint16_t>(eeVuStatusI | eeVuStatusIS);
    return eePs2FrsqrtSlow(fs, ft);
}

// CLIP judgement of fs.xyz against |w|; bit 0 +x, 1 -x, 2 +y, 3 -y, 4 +z, 5 -z.
inline uint32_t eeVu0ClipJudge(const float *fs, float w) {
    uint32_t wBits = 0u;
    std::memcpy(&wBits, &w, sizeof(wBits));
    const int32_t limit = (wBits & 0x7F800000u) != 0u
                              ? static_cast<int32_t>(wBits & 0x7FFFFFFFu)
                              : 0x007FFFFF;
    const auto exceeds = [limit](float value, uint32_t signMask) {
        uint32_t bits = 0u;
        std::memcpy(&bits, &value, sizeof(bits));
        bits ^= signMask;
        int32_t orderedBits = 0;
        std::memcpy(&orderedBits, &bits, sizeof(orderedBits));
        return orderedBits > limit;
    };
    uint32_t flags = 0u;
    for (uint32_t component = 0; component < 3u; ++component) {
        if (exceeds(fs[component], 0x00000000u))
            flags |= 1u << (component * 2u);
        if (exceeds(fs[component], 0x80000000u))
            flags |= 2u << (component * 2u);
    }
    return flags;
}

inline __m128 eeVu0MaskVec(unsigned mask) {
    return _mm_castsi128_ps(_mm_set_epi32((mask & 1u) ? -1 : 0,
                                          (mask & 2u) ? -1 : 0,
                                          (mask & 4u) ? -1 : 0,
                                          (mask & 8u) ? -1 : 0));
}

inline __m128 eeVu0Ftoi(__m128 src, float scale) {
    src = _mm_mul_ps(src, _mm_set1_ps(scale));
    const __m128i positiveOverflow = _mm_andnot_si128(
        _mm_srai_epi32(_mm_castps_si128(src), 31),
        _mm_castps_si128(_mm_cmpnlt_ps(src, _mm_set1_ps(2147483648.0f))));
    return _mm_castsi128_ps(
        _mm_xor_si128(_mm_cvttps_epi32(src), positiveOverflow));
}

inline __m128 eeVu0Abs(__m128 src) {
    const __m128i bits = _mm_castps_si128(src);
    const __m128i denormal = _mm_cmpeq_epi32(
        _mm_and_si128(bits, _mm_set1_epi32(0x7F800000)), _mm_setzero_si128());
    return _mm_castsi128_ps(_mm_andnot_si128(
        denormal, _mm_and_si128(bits, _mm_set1_epi32(0x7FFFFFFF))));
}

template <class Context>
inline void eeVu0Rnext(Context *ctx, unsigned dst, unsigned destMask) {
    if (dst >= 32u || destMask > 15u)
        return;
    uint32_t r = static_cast<uint32_t>(
        _mm_cvtsi128_si32(_mm_castps_si128(ctx->vu0_r)));
    r = (((r << 1) ^ ((r >> 4) & 1u) ^ ((r >> 22) & 1u)) & 0x007FFFFFu) |
        0x3F800000u;
    ctx->vu0_r = _mm_castsi128_ps(_mm_set1_epi32(static_cast<int32_t>(r)));
    if (dst != 0)
        ctx->vu0_vf[dst] =
            _mm_blendv_ps(ctx->vu0_vf[dst], ctx->vu0_r, eeVu0MaskVec(destMask));
}

template <class Context, class Runtime>
inline void eeVu0QwordLoad(Context *ctx, Runtime *runtime, unsigned ft,
                           unsigned base, unsigned destMask, bool preDecrement,
                           bool postIncrement) {
    if (base >= 16u || ft >= 32u || destMask > 15u)
        return;
    if (preDecrement && base != 0)
        ctx->vi[base] = static_cast<uint16_t>(ctx->vi[base] - 1u);
    if (ft != 0) {
        uint8_t *const vu0 = runtime->memory().getVU0Data();
        __m128 res;
        std::memcpy(&res,
                    vu0 + ((static_cast<uint32_t>(ctx->vi[base]) & 0xFFu) << 4),
                    sizeof(res));
        ctx->vu0_vf[ft] = _mm_blendv_ps(ctx->vu0_vf[ft], res,
                                        eeVu0MaskVec(destMask));
    }
    if (postIncrement && base != 0)
        ctx->vi[base] = static_cast<uint16_t>(ctx->vi[base] + 1u);
}

template <class Context, class Runtime>
inline void eeVu0QwordStore(Context *ctx, Runtime *runtime, unsigned fs,
                            unsigned base, unsigned destMask, bool preDecrement,
                            bool postIncrement) {
    if (base >= 16u || fs >= 32u || destMask > 15u)
        return;
    if (preDecrement && base != 0)
        ctx->vi[base] = static_cast<uint16_t>(ctx->vi[base] - 1u);
    uint8_t *const qw =
        runtime->memory().getVU0Data() +
        ((static_cast<uint32_t>(ctx->vi[base]) & 0xFFu) << 4);
    __m128 old;
    std::memcpy(&old, qw, sizeof(old));
    const __m128 res =
        _mm_blendv_ps(old, ctx->vu0_vf[fs], eeVu0MaskVec(destMask));
    std::memcpy(qw, &res, sizeof(res));
    if (postIncrement && base != 0)
        ctx->vi[base] = static_cast<uint16_t>(ctx->vi[base] + 1u);
}

inline uint32_t eeAdd32Overflow(uint32_t lhs, uint32_t rhs, bool &overflow) {
    const uint32_t result = lhs + rhs;
    overflow = ((~(lhs ^ rhs) & (lhs ^ result)) & 0x80000000u) != 0u;
    return result;
}

inline uint64_t eeAdd64Overflow(uint64_t lhs, uint64_t rhs, bool &overflow) {
    const uint64_t result = lhs + rhs;
    overflow = ((~(lhs ^ rhs) & (lhs ^ result)) & 0x8000000000000000ull) != 0ull;
    return result;
}
} // namespace drakengard
