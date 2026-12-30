#include "runtime/ps2_vu1.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/ps2_memory.h"
#include "../runner/vu_upper_operands.h"
#include <array>
#include <bit>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>

// These programs contain no GIF instructions. Trap unexpected collaborators.
GS::GS() = default;
void GS::processGIFPacket(const uint8_t*,uint32_t) { std::abort(); }
void PS2Memory::submitGifPacket(GifPathId,const uint8_t*,uint32_t,bool,bool) { std::abort(); }
namespace {
void check(bool value) { if(!value)throw std::runtime_error("Micro VU VF0 regression"); }
struct Result {
    std::array<float,4> stored,vf1,acc;
    uint32_t mac,status;
    uint64_t cycles;
    bool operator==(const Result&) const = default;
};
Result run(uint32_t upper,VU1Interpreter::Unit unit,std::array<float,4> input={2,3,4,5}, bool split=false,
           std::array<float,4> rhs={}, std::array<float,4> acc={}) {
    auto vu=std::make_unique<VU1Interpreter>(unit); auto gs=std::make_unique<GS>();
    std::array<uint8_t,16384> data{};
    // Lower SQ.xyzw VF0,0(VI0), E-bit upper, then a NOP delay slot.
    const std::array<uint32_t,4> words{0x03e00000u,upper|0x40000000u,0x8000033cu,0x000002ffu};
    std::array<uint8_t,16> code{}; std::memcpy(code.data(),words.data(),code.size());
    std::memcpy(vu->state().vf[1],input.data(),16);
    std::memcpy(vu->state().vf[2],rhs.data(),16);
    std::memcpy(vu->state().acc,acc.data(),16);
    vu->execute(code.data(),code.size(),data.data(),data.size(),*gs,nullptr,0,0,0,split ? 1 : 32);
    if (split)
        vu->resume(code.data(),code.size(),data.data(),data.size(),*gs,nullptr,0,0,31);
    Result r{};std::memcpy(r.stored.data(),data.data(),16);
    std::memcpy(r.vf1.data(),vu->state().vf[1],16);std::memcpy(r.acc.data(),vu->state().acc,16);
    r.mac=vu->state().mac;r.status=vu->state().status;r.cycles=vu->state().cycles;return r;
}

uint64_t runIntegerDependencies(VU1Interpreter::Unit unit, bool split) {
    auto vu = std::make_unique<VU1Interpreter>(unit);
    auto gs = std::make_unique<GS>();
    constexpr uint32_t nop = 0x000002ffu;
    const std::array<uint32_t,10> words{
        0x10010002u, nop,                  // IADDIU VI1, VI0, 2
        0x090f0800u, nop,                  // ILW.x VI15, 0(VI1)
        0x0bef0801u, nop,                  // ISW.xyzw VI15, 1(VI1)
        0x10007801u, nop | 0x40000000u,    // IADDIU VI0, VI15, 1 with E-bit
        0x8000033cu, nop
    };
    std::array<uint8_t,sizeof(words)> code{};
    std::memcpy(code.data(), words.data(), code.size());
    std::array<uint8_t,16384> data{};
    constexpr uint32_t input = 0x8abcu;
    std::memcpy(data.data() + 32, &input, sizeof(input));
    vu->execute(code.data(), code.size(), data.data(), data.size(), *gs, nullptr, 0, 0, 0, split ? 2 : 32);
    if (split)
        vu->resume(code.data(), code.size(), data.data(), data.size(), *gs, nullptr, 0, 0, 30);
    std::array<uint32_t,4> stored{};
    std::memcpy(stored.data(), data.data() + 48, sizeof(stored));
    check(stored == std::array<uint32_t,4>{input,input,input,input});
    check(vu->state().vi[0] == 0 && vu->state().vi[1] == 2 && vu->state().vi[15] == static_cast<int16_t>(input));
    return vu->state().cycles;
}

uint64_t runVectorWrites(VU1Interpreter::Unit unit, bool split) {
    auto vu = std::make_unique<VU1Interpreter>(unit);
    auto gs = std::make_unique<GS>();
    constexpr uint32_t upperNop = 0x000002ffu;
    constexpr uint32_t lowerNop = 0x8000033cu;
    const std::array<uint32_t,8> words{
        lowerNop, 0x01e21068u,              // ADD.xyzw VF1, VF2, VF2
        lowerNop, 0x01031868u,              // ADD.x VF1, VF3, VF3
        0x03e00800u, upperNop | 0x40000000u, // SQ.xyzw VF1, 0(VI0), E-bit
        lowerNop, upperNop
    };
    std::array<uint8_t,sizeof(words)> code{};
    std::memcpy(code.data(), words.data(), code.size());
    std::array<uint8_t,16384> data{};
    const std::array<float,4> first{2,3,4,5};
    const std::array<float,4> second{7,8,9,10};
    std::memcpy(vu->state().vf[2], first.data(), sizeof(first));
    std::memcpy(vu->state().vf[3], second.data(), sizeof(second));
    vu->execute(code.data(), code.size(), data.data(), data.size(), *gs, nullptr, 0, 0, 0, split ? 2 : 32);
    if (split)
        vu->resume(code.data(), code.size(), data.data(), data.size(), *gs, nullptr, 0, 0, 30);
    std::array<float,4> stored{};
    std::memcpy(stored.data(), data.data(), sizeof(stored));
    check(stored == std::array<float,4>{14,6,8,10});
    return vu->state().cycles;
}

void testFullDestFmacFlags(VU1Interpreter::Unit unit) {
    constexpr std::array<float,4> ones{1,1,1,1};
    constexpr std::array<uint32_t,4> laneBits{8u,4u,2u,1u};
    const auto instruction = [](uint8_t fd, uint8_t op, uint8_t mask = 0x0fu) {
        return (static_cast<uint32_t>(mask) << 21) | (2u << 16) | (1u << 11) |
               (static_cast<uint32_t>(fd) << 6) | op;
    };

    // MUL.xyzw VF1,VF1,VF2: preserve normal results and check reversed MAC signs.
    for (uint32_t exponent : {1u,253u}) {
        for (uint32_t signs = 0; signs < 16u; ++signs) {
            std::array<uint32_t,4> raw{};
            uint32_t expectedMac = 0u;
            for (std::size_t lane = 0; lane < raw.size(); ++lane) {
                raw[lane] = (exponent << 23) | 0x00012345u |
                            ((signs & (1u << lane)) ? 0x80000000u : 0u);
                if ((signs & (1u << lane)) != 0u)
                    expectedMac |= laneBits[lane] << 4;
            }
            const auto values = std::bit_cast<std::array<float,4>>(raw);
            const auto result = run(instruction(1u, 0x2Au), unit, values, false, ones);
            check(std::bit_cast<std::array<uint32_t,4>>(result.vf1) == raw);
            check(result.mac == expectedMac);
            check(result.status == (signs == 0u ? 0u : 0x82u));
        }
    }

    for (std::size_t lane = 0; lane < laneBits.size(); ++lane) {
        auto zeroInput = ones;
        zeroInput[lane] = 0.0f;
        const auto zero = run(instruction(1u, 0x2Au), unit, zeroInput, false, ones);
        check(zero.mac == laneBits[lane] && zero.status == 0x41u);
    }

    // VF0 writeback is discarded while the operation's flags still commit.
    const std::array<uint32_t,4> vf0Raw{
        0xFF812345u, 0x7F012345u, 0xFF812345u, 0x7F012345u};
    const auto vf0Input = std::bit_cast<std::array<float,4>>(vf0Raw);
    const auto discarded = run(instruction(0u, 0x2Au), unit, vf0Input, false, ones);
    check(discarded.stored == std::array<float,4>{0,0,0,1});
    check(std::bit_cast<std::array<uint32_t,4>>(discarded.vf1) == vf0Raw);
    check(discarded.mac == 0xA0u && discarded.status == 0x82u);

    // Exponents 0, 254, and 255 take the original normalization path.
    const std::array<uint32_t,4> boundaryRaw{
        0x80000001u, 0x7F000000u, 0xFF812345u, 0x00800000u};
    const auto boundaryInput = std::bit_cast<std::array<float,4>>(boundaryRaw);
    const auto boundary = run(instruction(1u, 0x2Au), unit, boundaryInput, false, ones);
    check(std::bit_cast<std::array<uint32_t,4>>(boundary.vf1) ==
          std::array<uint32_t,4>{0x80000000u,0x7F000000u,0xFF7FFFFFu,0x00800000u});
    check(boundary.mac == 0xA8u && boundary.status == 0xC3u);

    // MADD: the product is negative, but the accumulated result is positive.
    const std::array<float,4> negativeOnes{-1,-1,-1,-1};
    const std::array<float,4> twos{2,2,2,2};
    const auto madd = run(instruction(1u, 0x29u), unit, negativeOnes, false, ones, twos);
    check(madd.vf1 == std::array<float,4>{1,1,1,1});
    check(madd.mac == 0u && madd.status == 0x80u);

    // Signed-zero products yield +1 from ACC=+1; product Z/S are sticky only.
    constexpr auto signedZeros = std::bit_cast<std::array<float,4>>(
        std::array<uint32_t,4>{0x80000000u, 0u, 0x80000000u, 0u});
    const auto zeroMadd = run(instruction(1u, 0x29u), unit, signedZeros, false, ones, ones);
    check(zeroMadd.vf1 == ones && zeroMadd.mac == 0u && zeroMadd.status == 0xc0u);

    // Only X is active; inactive negative-zero products must not add sticky S.
    constexpr auto maskedZeros = std::bit_cast<std::array<float,4>>(
        std::array<uint32_t,4>{0u, 0x80000000u, 0x80000000u, 0x80000000u});
    const auto maskedZeroMadd = run(instruction(1u, 0x29u, 0x08u), unit,
                                    maskedZeros, false, ones, ones);
    check(maskedZeroMadd.vf1[0] == 1.0f && maskedZeroMadd.mac == 0u &&
          maskedZeroMadd.status == 0x40u);

    // Float-min * 0.5 is exact nonzero underflow; ACC keeps the final result normal.
    const float minNormal = std::bit_cast<float>(uint32_t{0x00800000u});
    const std::array<float,4> minNormals{minNormal, minNormal, minNormal, minNormal};
    const std::array<float,4> halves{0.5f, 0.5f, 0.5f, 0.5f};
    const auto underflowMadd = run(instruction(1u, 0x29u), unit,
                                   minNormals, false, halves, ones);
    check(underflowMadd.vf1 == ones && underflowMadd.mac == 0u &&
          underflowMadd.status == 0x140u);

    // Toward-zero rounds the halfway product down to subnormal, reporting U/Z.
    const float belowOne = std::bit_cast<float>(uint32_t{0x3f7fffffu});
    const std::array<float,4> belowOnes{belowOne, belowOne, belowOne, belowOne};
    const auto halfwayMadd = run(instruction(1u, 0x29u), unit,
                                 minNormals, false, belowOnes, ones);
    check(halfwayMadd.vf1 == ones && halfwayMadd.mac == 0u &&
          halfwayMadd.status == 0x140u);

    const auto exactMinMadd = run(instruction(1u, 0x29u), unit,
                                  minNormals, false, ones, ones);
    check(exactMinMadd.vf1 == ones && exactMinMadd.mac == 0u &&
          exactMinMadd.status == 0u);
}

void testVuUpperOperandNormalization() {
    constexpr std::array<uint32_t,4> fractions{0u,1u,0x003fffffu,0x007fffffu};
    constexpr std::array<uint32_t,2> signs{0u,0x80000000u};
    for (uint32_t exponent = 0u; exponent < 256u; ++exponent) {
        for (const uint32_t sign : signs) {
            std::array<uint32_t,4> raw{};
            for (std::size_t lane = 0; lane < raw.size(); ++lane)
                raw[lane] = sign | (exponent << 23) | fractions[lane];
            const auto values = std::bit_cast<std::array<float,4>>(raw);
            const drakengard::VuUpperLanes lanes{values.data()};
            for (std::size_t lane = 0; lane < raw.size(); ++lane) {
                const uint32_t expected = std::bit_cast<uint32_t>(
                    drakengard::normalizeVuOperand(values[lane]));
                check(std::bit_cast<uint32_t>(lanes[static_cast<unsigned>(lane)]) == expected);
                const drakengard::VuUpperScalar scalar{values[lane]};
                check(std::bit_cast<uint32_t>(static_cast<float>(scalar)) == expected);
            }
        }
    }
}

int64_t rawMinMaxKey(uint32_t bits) {
    const int64_t magnitude = static_cast<int64_t>(bits & 0x7fffffffu);
    return (bits & 0x80000000u) != 0u ? -magnitude : magnitude;
}

void testVuUpperRawMinMaxAbs(VU1Interpreter::Unit unit) {
    using WordLanes = std::array<uint32_t,4>;
    const auto encode = [](unsigned op, unsigned ft, unsigned fs, unsigned fd) {
        return (0xfu << 21) | (ft << 16) | (fs << 11) | (fd << 6) | op;
    };
    struct VectorCase { WordLanes left, right; };
    const VectorCase vectorCases[] = {
        {{0x00000001u, 0x80000001u, 0x7f800000u, 0xff800000u},
         {0x00000000u, 0x80000002u, 0x7f7fffffu, 0xff7fffffu}},
        {{0x007fffffu, 0x7fc12345u, 0xffc12345u, 0x80000000u},
         {0x00800000u, 0xffc12345u, 0x7fc12345u, 0x00000000u}},
    };
    for (const auto& test : vectorCases) {
        const auto lhs = std::bit_cast<std::array<float,4>>(test.left);
        const auto rhs = std::bit_cast<std::array<float,4>>(test.right);
        for (unsigned op : {0x2bu, 0x2fu}) {
            WordLanes expected{};
            for (unsigned lane = 0; lane < 4u; ++lane) {
                const int64_t l = rawMinMaxKey(test.left[lane]);
                const int64_t r = rawMinMaxKey(test.right[lane]);
                expected[lane] = op == 0x2bu ? (l > r ? test.left[lane] : test.right[lane])
                                             : (l < r ? test.left[lane] : test.right[lane]);
            }
            const auto result = run(encode(op, 2, 1, 1), unit, lhs, false, rhs);
            check(std::bit_cast<WordLanes>(result.vf1) == expected);
        }
    }

    const WordLanes bcLeft{0x00000001u, 0x80000001u, 0x7fc12345u, 0xffc12345u};
    const WordLanes bcRight{0x00000000u, 0x80000002u, 0x7f7fffffu, 0xff7fffffu};
    for (unsigned lane = 0; lane < 4u; ++lane) {
        for (unsigned op : {0x10u + lane, 0x14u + lane}) {
            WordLanes expected{};
            for (unsigned c = 0; c < 4u; ++c) {
                const int64_t l = rawMinMaxKey(bcLeft[c]);
                const int64_t r = rawMinMaxKey(bcRight[lane]);
                expected[c] = op < 0x14u ? (l > r ? bcLeft[c] : bcRight[lane])
                                         : (l < r ? bcLeft[c] : bcRight[lane]);
            }
            const auto result = run(encode(op, 2, 1, 1), unit,
                                    std::bit_cast<std::array<float,4>>(bcLeft), false,
                                    std::bit_cast<std::array<float,4>>(bcRight));
            check(std::bit_cast<WordLanes>(result.vf1) == expected);
        }
    }

    const WordLanes absInput{0x80000001u, 0x7f800000u, 0xff800003u, 0x80000000u};
    WordLanes absExpected{};
    for (unsigned lane = 0; lane < 4u; ++lane)
        absExpected[lane] = absInput[lane] & 0x7fffffffu;
    const auto absResult = run(0x01e109fdu, unit,
                               std::bit_cast<std::array<float,4>>(absInput));
    check(std::bit_cast<WordLanes>(absResult.vf1) == absExpected);
}
}
int main() {
  try {
    testVuUpperOperandNormalization();
    const std::array<float,4> constant{0,0,0,1};
    for(auto unit:{VU1Interpreter::Unit::VU0,VU1Interpreter::Unit::VU1}) {
        using WordLanes = std::array<uint32_t,4>;
        const WordLanes raw{0x80000001u,0x7f800000u,0xff800003u,0x00800000u};
        const auto operands = std::bit_cast<std::array<float,4>>(raw);
        // MAX/MINI.xyzw VF1,VF1,VF1 preserve raw bits; NOP leaves their bits intact.
        check(std::bit_cast<WordLanes>(run(0x01e1086bu,unit,operands).vf1) == raw);
        check(std::bit_cast<WordLanes>(run(0x01e1086fu,unit,operands).vf1) == raw);
        check(std::bit_cast<WordLanes>(run(0x000002ffu,unit,operands).vf1) == raw);
        testVuUpperRawMinMaxAbs(unit);
        // ITOF0.xyzw VF1,VF1 reads the original integer lane bits.
        const auto words = std::bit_cast<std::array<float,4>>(WordLanes{1u,0xffffffffu,0x80000000u,0u});
        check(run(0x01e1093cu,unit,words).vf1 == std::array<float,4>{1,-1,-2147483648.0f,0});
        check(run(0x000002ffu,unit).stored==constant); // NOP control.
        auto nonzero=run(0x01e10868u,unit); // ADD VF1,VF1,VF1.
        check(nonzero.stored==constant && nonzero.vf1==std::array<float,4>{4,6,8,10});
        check(run(0x01e10868u,unit,{2,3,4,5},true)==nonzero);
        check(runIntegerDependencies(unit, false) == runIntegerDependencies(unit, true));
        check(runVectorWrites(unit, false) == runVectorWrites(unit, true));
        check(run(0x01e10828u,unit).stored==constant); // Same-pair ADD VF0 + SQ VF0.
        auto flags=run(0x01e10828u,unit,{-2,0,3,0.5f});
        check(flags.stored==constant && flags.mac==0x84u && (flags.status&0xc3u)==0xc3u);
        auto masked=run(0x01810828u,unit,{-2,0,3,0.5f}); // Only X/Y participate.
        check(masked.stored==constant && masked.mac==0x84u);
        auto acc=run(0x01e1083cu,unit); // ADDAX ACC,VF1,VF1x.
        check(acc.stored==constant && acc.acc==std::array<float,4>{4,5,6,7});
        testFullDestFmacFlags(unit);
    }
    std::cout<<"VU0/VU1 same-pair VF0 store, flags, masks, VF1 and ACC controls passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr<<error.what()<<'\n'; return 1;
  }
}
