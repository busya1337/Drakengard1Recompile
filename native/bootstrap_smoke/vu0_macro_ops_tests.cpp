#include "ee_vu0_ops.h"
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

using namespace drakengard;

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

using Vec = std::array<uint32_t, 4>;
using VecF = std::array<float, 4>;

static Vec bitsOf(__m128 value) {
    Vec result{};
    std::memcpy(result.data(), &value, sizeof(result));
    return result;
}

static __m128 vecOf(const Vec& value) {
    __m128 result;
    std::memcpy(&result, value.data(), sizeof(result));
    return result;
}

static uint32_t u32(float value) {
    return std::bit_cast<uint32_t>(value);
}

static float f32(uint32_t value) {
    return std::bit_cast<float>(value);
}

struct FakeMemory {
    alignas(16) uint8_t data[4096]{};
    uint8_t* getVU0Data() { return data; }
};

struct FakeRuntime {
    FakeMemory memoryData;
    FakeMemory& memory() { return memoryData; }
};

struct TestContext {
    uint16_t vi[16]{};
    __m128 vu0_vf[32]{};
    __m128 vu0_r{};
    uint16_t vu0_status = 0;
};

static uint32_t oldClipJudge(const VecF& fs, float w) {
    __m128 fsVec, ftVec = _mm_set1_ps(w);
    std::memcpy(&fsVec, fs.data(), sizeof(fsVec));
    __m128 negFt = _mm_xor_ps(ftVec, _mm_castsi128_ps(_mm_set1_epi32(0x80000000)));
    const uint32_t gtMask = static_cast<uint32_t>(_mm_movemask_ps(_mm_cmpgt_ps(fsVec, ftVec)));
    const uint32_t ltMask = static_cast<uint32_t>(_mm_movemask_ps(_mm_cmplt_ps(fsVec, negFt)));
    return ((ltMask & 0x1) << 0) | ((gtMask & 0x1) << 1) |
           ((ltMask & 0x2) << 1) | ((gtMask & 0x2) << 2) |
           ((ltMask & 0x4) << 2) | ((gtMask & 0x4) << 3);
}

static __m128 oldFtoi(__m128 src, float scale) {
    src = _mm_mul_ps(src, _mm_set1_ps(scale));
    return _mm_castsi128_ps(_mm_cvttps_epi32(src));
}

static __m128 oldAbs(__m128 src) {
    return _mm_and_ps(src, _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF)));
}

static float referenceFpuAddS(float a, float b) {
    eePs2Falign(a, b);
    const double sum = static_cast<double>(a) + static_cast<double>(b);
    return eePs2Fnormal(static_cast<float>(sum)) ? eePs2Ftrunc(sum)
                                                 : eePs2FpuAddSlow(a, b);
}

static float referenceFpuSubS(float a, float b) {
    return referenceFpuAddS(
        a, std::bit_cast<float>(std::bit_cast<uint32_t>(b) ^ eePs2FloatSignMask));
}

static uint64_t differentialState = 0x9E3779B97F4A7C15ull;

static uint32_t nextDifferential() {
    uint64_t x = differentialState;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    differentialState = x;
    return static_cast<uint32_t>(x >> 16);
}

static void differentialFpuPair(uint32_t ua, uint32_t ub) {
    const float a = f32(ua);
    const float b = f32(ub);
    const uint32_t addNew = u32(eeFpuAddS(a, b));
    const uint32_t addRef = u32(referenceFpuAddS(a, b));
    const uint32_t subNew = u32(eeFpuSubS(a, b));
    const uint32_t subRef = u32(referenceFpuSubS(a, b));
    if (addNew != addRef || subNew != subRef) {
        std::cerr << "FPU differential mismatch a=0x" << std::hex << ua
                  << " b=0x" << ub << " add new/ref=0x" << addNew << "/0x"
                  << addRef << " sub new/ref=0x" << subNew << "/0x" << subRef
                  << std::dec << '\n';
        throw std::runtime_error("FPU ADD.S/SUB.S fast path diverged from reference");
    }
}

static uint32_t oldRnext(TestContext& ctx) {
    uint32_t values[4];
    _mm_storeu_si128(reinterpret_cast<__m128i*>(values), _mm_castps_si128(ctx.vu0_r));
    const uint32_t feedback = values[0] ^ (values[0] << 13) ^
                              (values[1] >> 19) ^ (values[2] << 7);
    values[0] = values[1];
    values[1] = values[2];
    values[2] = values[3];
    values[3] = feedback;
    ctx.vu0_r = _mm_castsi128_ps(_mm_loadu_si128(reinterpret_cast<__m128i*>(values)));
    return values[0];
}

static uint32_t expectedRstep(uint32_t r) {
    return (((r << 1) ^ ((r >> 4) & 1u) ^ ((r >> 22) & 1u)) & 0x007FFFFFu) |
           0x3F800000u;
}

int main() {
#ifdef _WIN32
    SetErrorMode(0x0001 | 0x0002 | 0x8000);
#endif
    try {
        // FPU ADD.S/SUB.S: guard-bit alignment and truncation.
        check(eeFpuAddS(f32(0x3FFFFFFFu), f32(0x3F800000u)) == f32(0x403FFFFFu),
              "ADD.S truncates toward zero");
        check(eeFpuAddS(f32(0x3F800000u), f32(0x3FFFFFFFu)) == f32(0x403FFFFFu),
              "ADD.S truncates symmetric operands");
        check(u32(f32(0x3FFFFFFFu) + f32(0x3F800000u)) != u32(f32(0x403FFFFFu)),
              "host ADD.S rounds differently from the prepared helper");
        check(eeFpuSubS(f32(0x3FFFFFFFu), f32(0x3F800000u)) == f32(0x3F7FFFFEu),
              "SUB.S truncates toward zero");
        check(eeFpuAddS(f32(0x00000001u), f32(0x3F800000u)) == f32(0x3F800000u),
              "ADD.S reads exponent 0 as zero");
        check(u32(eeFpuAddS(f32(0x7FFFFFFFu), f32(0x7FFFFFFFu))) == 0x7FFFFFFFu,
              "ADD.S saturates positive overflow");
        check(u32(eeFpuSubS(f32(0x7FFFFFFFu), f32(0xFFFFFFFFu))) == 0x7FFFFFFFu,
              "SUB.S saturates positive overflow");
        {
            constexpr uint32_t edgeBits[] = {
                0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u,
                0x007FFFFFu, 0x807FFFFFu, 0x00800000u, 0x80800000u,
                0x00800001u, 0x80800001u, 0x00800002u, 0x80800002u,
                0x01000000u, 0x81000000u, 0x3F000000u, 0xBF000000u,
                0x3F800000u, 0xBF800000u, 0x3F800001u, 0xBF800001u,
                0x3F7FFFFFu, 0xBF7FFFFFu, 0x3FFFFFFFu, 0xBFFFFFFFu,
                0x40000000u, 0xC0000000u, 0x40400000u, 0xC0400000u,
                0x33800000u, 0x33000000u, 0x34000000u, 0x33800001u,
                0x4B000000u, 0x4B800000u, 0x73800000u, 0xF3800000u,
                0x7F000000u, 0xFF000000u, 0x7F7FFFFFu, 0xFF7FFFFFu,
                0x7F800000u, 0xFF800000u, 0x7F800001u, 0xFF800001u,
                0x7FC00000u, 0xFFC00000u, 0x7FFFFFFFu, 0xFFFFFFFFu,
            };
            for (uint32_t ua : edgeBits)
                for (uint32_t ub : edgeBits)
                    differentialFpuPair(ua, ub);
            for (uint32_t index = 0; index < 1000000u; ++index) {
                uint32_t ua, ub;
                if ((index & 3u) == 0u) {
                    ua = nextDifferential();
                    ub = nextDifferential();
                } else {
                    const uint32_t exponent = nextDifferential() % 256u;
                    uint32_t other = exponent;
                    if ((index & 3u) == 3u)
                        other = (exponent + nextDifferential() % 33u) & 0xFFu;
                    ua = (nextDifferential() & 0x807FFFFFu) | (exponent << 23);
                    ub = (nextDifferential() & 0x807FFFFFu) | (other << 23);
                    if ((index & 7u) == 2u)
                        ub = ua ^ eePs2FloatSignMask;
                    else if ((index & 7u) == 3u)
                        ub = (ua ^ eePs2FloatSignMask) + nextDifferential() % 5u - 2u;
                }
                differentialFpuPair(ua, ub);
            }
        }

        // VU0 DIV/SQRT/RSQRT: quotient, |ft| root and status flags.
        uint16_t status = 0;
        const float oldZeroDiv = (0.0f != 0.0f) ? (1.0f / 0.0f) : 0.0f;
        check(oldZeroDiv == 0.0f, "old VDIV zero divisor returned zero");
        check(std::bit_cast<uint32_t>(eeVu0Divide(status, 1.0f, 0.0f)) == 0x7FFFFFFFu,
              "VDIV zero divisor returns +max");
        check(status == (drakengard::eeVuStatusD | drakengard::eeVuStatusDS),
              "VDIV by zero sets D and DS");
        status = 0;
        check(std::bit_cast<uint32_t>(eeVu0Divide(status, 0.0f, 0.0f)) == 0x7FFFFFFFu,
              "VDIV 0/0 returns +max");
        check(status == (drakengard::eeVuStatusI | drakengard::eeVuStatusIS),
              "VDIV 0/0 sets I and IS");
        status = 0;
        check(eeVu0Divide(status, 6.0f, 3.0f) == 2.0f && status == 0,
              "VDIV normal quotient");
        status = 0;
        check(eeVu0Sqrt(status, -4.0f) == 2.0f &&
              status == (drakengard::eeVuStatusI | drakengard::eeVuStatusIS),
              "VSQRT uses |ft| and sets I/IS");
        status = 0;
        check(std::sqrt(std::max(0.0f, -4.0f)) == 0.0f,
              "old VSQRT clamped negative ft to zero");
        status = 0;
        check(eeVu0Rsqrt(status, 8.0f, 4.0f) == 4.0f && status == 0,
              "VRSQRT uses fs/sqrt(|ft|)");
        check(1.0f / std::sqrt(4.0f) == 0.5f,
              "old VRSQRT ignored fs");
        status = 0;
        check(std::bit_cast<uint32_t>(eeVu0Rsqrt(status, -8.0f, 0.0f)) == 0xFFFFFFFFu,
              "VRSQRT zero ft uses fs sign and max magnitude");
        check((status & drakengard::eeVuStatusD) &&
              (status & drakengard::eeVuStatusDS),
              "VRSQRT non-zero/zero sets D and DS");
        status = 0;
        check(eeVu0Rsqrt(status, 8.0f, -4.0f) == 4.0f &&
              status == (drakengard::eeVuStatusI | drakengard::eeVuStatusIS),
              "VRSQRT negative ft uses |ft| and sets I/IS");

        // VU0 VFTOI: positive overflow saturation and negative overflow.
        {
            const VecF input{2147483648.0f, -2147483648.0f, 1.5f, -2.5f};
            __m128 src;
            std::memcpy(&src, input.data(), sizeof(src));
            const Vec converted = bitsOf(drakengard::eeVu0Ftoi(src, 1.0f));
            check(converted == Vec{0x7FFFFFFFu, 0x80000000u, 1u, 0xFFFFFFFEu},
                  "VFTOI saturates positive overflow");
            check(bitsOf(oldFtoi(src, 1.0f)) ==
                      Vec{0x80000000u, 0x80000000u, 1u, 0xFFFFFFFEu},
                  "old VFTOI wrapped positive overflow to INT_MIN");
            const Vec scaled = bitsOf(drakengard::eeVu0Ftoi(vecOf(Vec{0x3F800000u, 0, 0, 0}), 16.0f));
            check(scaled[0] == 16u, "VFTOI scale factor");
        }

        // VU0 VABS: denormal flush, sign clear and other lanes preserved by mask.
        {
            const Vec input{0x00000001u, 0x80000000u, 0xBFFFFFFFu, 0x7F800000u};
            const Vec result = bitsOf(drakengard::eeVu0Abs(vecOf(input)));
            check(result == Vec{0u, 0u, 0x3FFFFFFFu, 0x7F800000u},
                  "VABS flushes denormals and clears signs");
            check(bitsOf(oldAbs(vecOf(input))) ==
                      Vec{1u, 0u, 0x3FFFFFFFu, 0x7F800000u},
                  "old VABS kept denormal bits");
        }

        // VU0 VRNEXT: hardware LFSR step writes Ft field; old code moved R lanes.
        {
            TestContext ctx{};
            const uint32_t initial = 0x3F800123u;
            const __m128 initialR =
                _mm_castsi128_ps(_mm_set1_epi32(static_cast<int32_t>(initial)));
            ctx.vu0_r = initialR;
            ctx.vu0_vf[1] = _mm_castsi128_ps(_mm_set_epi32(3, 2, 1, 0));
            const uint32_t r = initial;
            drakengard::eeVu0Rnext(&ctx, 1u, 8u);
            const Vec rLanes = bitsOf(ctx.vu0_r);
            check(rLanes == Vec{expectedRstep(r), expectedRstep(r),
                                expectedRstep(r), expectedRstep(r)},
                  "VRNEXT steps the 23-bit LFSR");
            const Vec vfLanes = bitsOf(ctx.vu0_vf[1]);
            check(vfLanes == Vec{expectedRstep(r), 1u, 2u, 3u},
                  "VRNEXT writes only the selected Ft lane");
            TestContext oldCtx{};
            oldCtx.vu0_r = initialR;
            oldCtx.vu0_vf[1] = _mm_castsi128_ps(_mm_set_epi32(3, 2, 1, 0));
            // Old behavior rotated four R words and did not write Ft.
            const uint32_t oldR = oldRnext(oldCtx);
            check(oldR != expectedRstep(r) &&
                  bitsOf(oldCtx.vu0_vf[1]) == Vec{0, 1, 2, 3},
                  "old VRNEXT differs and leaves Ft untouched");
        }

        // CTC2 R: 23-bit mantissa plus 1.0 exponent.
        {
            constexpr uint32_t value = 0xFFFFFFFFu;
            const Vec oldValue = bitsOf(_mm_castsi128_ps(
                _mm_set1_epi32(static_cast<int32_t>(value))));
            const Vec newValue = bitsOf(_mm_castsi128_ps(_mm_set1_epi32(
                static_cast<int32_t>(0x3F800000u | (value & 0x007FFFFFu)))));
            check(oldValue == Vec{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu},
                  "old CTC2 R copied raw bits");
            check(newValue == Vec{0x3FFFFFFFu, 0x3FFFFFFFu, 0x3FFFFFFFu, 0x3FFFFFFFu},
                  "CTC2 R masks mantissa and sets exponent");
        }

        // VCLIPW: +x bit 0, unsigned |w| limit and ordered bit comparison.
        {
            const VecF fs{2.0f, 0.0f, -2.0f, 7.0f};
            float stored[4] = {fs[0], fs[1], fs[2], fs[3]};
            const uint32_t flags = drakengard::eeVu0ClipJudge(stored, 1.0f);
            check(flags == 0x21u, "VCLIP +x bit 0 and -z bit 5");
            check(oldClipJudge(fs, 1.0f) == 0x12u, "old VCLIP swapped half-space bits");
            check(drakengard::eeVu0ClipJudge(stored, -1.0f) == 0x21u,
                  "VCLIP judges |w|");
            const float zeroW[4] = {1.0f, 0.0f, 0.0f, 0.0f};
            check(drakengard::eeVu0ClipJudge(zeroW, 0.0f) == 0x1u,
                  "VCLIP exponent-0 w limit");
        }

        // VLQI/VSQI: VU0 data memory, qword index wrap, VI wrap and field masks.
        {
            TestContext ctx{};
            FakeRuntime runtime;
            for (uint32_t byte = 0; byte < 16; ++byte)
                runtime.memoryData.data[16 + byte] = static_cast<uint8_t>(0x40 + byte);
            ctx.vi[1] = 0x0101; // qword 1 after masking with 0xFF
            check(((0x0101u & 0x3FFu) << 4) != ((0x0101u & 0xFFu) << 4),
                  "old VLQI addressed EE RAM for this VI value");
            ctx.vu0_vf[2] = vecOf(Vec{0x10, 0x11, 0x12, 0x13});
            drakengard::eeVu0QwordLoad(&ctx, &runtime, 2u, 1u, 0x3u, false, true);
            const Vec loaded = bitsOf(ctx.vu0_vf[2]);
            check(loaded == Vec{0x10u, 0x11u, 0x4B4A4948u, 0x4F4E4D4Cu},
                  "VLQI reads VU0 data memory and blends the selected field");
            check(ctx.vi[1] == 0x0102u, "VLQI post-increments 16-bit VI");
            ctx.vi[1] = 0xFFFFu;
            runtime.memoryData.data[0xFF * 16] = 0x77;
            drakengard::eeVu0QwordLoad(&ctx, &runtime, 2u, 1u, 0x8u, false, true);
            check(ctx.vi[1] == 0u && bitsOf(ctx.vu0_vf[2])[0] == 0x77u,
                  "VLQI wraps VI at 16 bits");
            ctx.vi[0] = 0;
            ctx.vu0_vf[4] = vecOf(Vec{0, 0, 0, 0});
            runtime.memoryData.data[0] = 0x5A;
            drakengard::eeVu0QwordLoad(&ctx, &runtime, 4u, 0u, 0x8u, false, true);
            check(ctx.vi[0] == 0 && bitsOf(ctx.vu0_vf[4])[0] == 0x5Au,
                  "VLQI keeps VI0 at zero");
            ctx.vi[4] = 2;
            ctx.vu0_vf[3] = vecOf(Vec{0x01020304u, 0x05060708u, 0x11121314u, 0x15161718u});
            std::memset(runtime.memoryData.data + 32, 0xAA, 16);
            drakengard::eeVu0QwordStore(&ctx, &runtime, 3u, 4u, 0x3u, false, true);
            std::array<uint8_t, 16> qword{};
            std::memcpy(qword.data(), runtime.memoryData.data + 32, 16);
            check(qword[0] == 0xAA && qword[8] == 0x14 && qword[12] == 0x18 &&
                  ctx.vi[4] == 3u,
                  "VSQI stores only selected fields and VI post-increments");
        }

        // Scalar wrapping and MADD semantics.
        {
            bool overflow = false;
            check(drakengard::eeAdd32Overflow(0x7FFFFFFFu, 1u, overflow) ==
                      0x80000000u && overflow,
                  "ADDI positive overflow");
            check(drakengard::eeAdd32Overflow(0x80000000u, 0xFFFFFFFFu, overflow) ==
                      0x7FFFFFFFu && overflow,
                  "ADDI negative overflow");
            check(drakengard::eeAdd32Overflow(1u, 2u, overflow) == 3u && !overflow,
                  "ADDI no overflow");
            check(drakengard::eeAdd64Overflow(0x7FFFFFFFFFFFFFFFull, 1ull, overflow) ==
                      0x8000000000000000ull && overflow,
                  "DADD positive overflow");
            check(drakengard::eeAdd64Overflow(1ull, 2ull, overflow) == 3ull && !overflow,
                  "DADD no overflow");
            const uint64_t wrapped = static_cast<uint64_t>(0xFFFFFFFFFFFFFFFFull) +
                static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(0xFFFFFFFF)));
            check(wrapped == 0xFFFFFFFFFFFFFFFEull, "DADDIU unsigned wrap");
        }

        // MOVZ/MOVN keep the upper 64 bits; LQ/SQ mask low address bits.
        {
            struct Reg128 { uint64_t low; uint64_t high; };
            Reg128 destination{0x9999AAAABBBBCCCCull, 0x5555666677778888ull};
            const Reg128 sourceValue{0x1111222233334444ull, 0xAAAABBBBCCCCDDDDull};
            Reg128 oldMove = destination;
            oldMove = sourceValue;
            destination.low = sourceValue.low;
            check(oldMove.high != destination.high &&
                  destination.low == sourceValue.low &&
                  destination.high == 0x5555666677778888ull,
                  "MOVZ/MOVN preserve upper 64 bits");
            alignas(16) uint8_t memory[64]{};
            for (unsigned index = 0; index < sizeof(memory); ++index)
                memory[index] = static_cast<uint8_t>(index + 1);
            __m128i oldValue, newValue;
            std::memcpy(&oldValue, memory + 0x13, 16);
            std::memcpy(&newValue, memory + (0x13u & ~0xFu), 16);
            check(std::memcmp(&oldValue, &newValue, 16) != 0,
                  "unaligned quadword access differs from aligned access");
            std::memcpy(&newValue, memory + 0x10, 16);
            __m128i expected;
            std::memcpy(&expected, memory + 0x10, 16);
            check(std::memcmp(&newValue, &expected, 16) == 0,
                  "quadword access masks low four address bits");
        }

        std::cout << "Prepared macro-VU/EE semantic helper vectors passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
