#include "runtime/ps2_vu1.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/ps2_memory.h"
#include "runtime/ps2_address.h"
#include "vu_exec_plan.h"
#include "vu_upper_operands.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>

// The test uses the same code/data accessors and identity checks as the runner.
// Allocate only VU storage; unrelated device initialization is unnecessary.
PS2Memory::PS2Memory()
    : m_rdram(nullptr), m_scratchpad(nullptr), iop_ram(nullptr),
      m_seenGifCopy(false), m_gsVRAM(nullptr)
{
    m_vu0Code = new uint8_t[4096]{};
    m_vu0Data = new uint8_t[4096]{};
    m_vu1Code = new uint8_t[16384]{};
    m_vu1Data = new uint8_t[16384]{};
}

PS2Memory::~PS2Memory()
{
    delete[] m_vu0Code;
    delete[] m_vu0Data;
    delete[] m_vu1Code;
    delete[] m_vu1Data;
}

GS::GS() = default;
void GS::processGIFPacket(const uint8_t*, uint32_t) { std::abort(); }
void PS2Memory::submitGifPacket(GifPathId, const uint8_t*, uint32_t, bool, bool) { std::abort(); }
void PS2Memory::write32(uint32_t address, uint32_t value)
{
    if (address >= PS2_VU0_CODE_BASE && address + 4 <= PS2_VU0_CODE_BASE + PS2_VU0_CODE_SIZE) {
        std::memcpy(m_vu0Code + address - PS2_VU0_CODE_BASE, &value, 4);
        markVU0CodeModified();
    } else if (address >= PS2_VU1_CODE_BASE && address + 4 <= PS2_VU1_CODE_BASE + PS2_VU1_CODE_SIZE) {
        std::memcpy(m_vu1Code + address - PS2_VU1_CODE_BASE, &value, 4);
        markVU1CodeModified();
    } else {
        std::abort();
    }
}

namespace {
void require(bool condition, const char* message)
{
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(2);
    }
}

bool sameState(const VU1State& a, const VU1State& b)
{
    return std::memcmp(a.vf, b.vf, sizeof(a.vf)) == 0 &&
           std::memcmp(a.vi, b.vi, sizeof(a.vi)) == 0 &&
           std::memcmp(a.acc, b.acc, sizeof(a.acc)) == 0 &&
           std::memcmp(&a.q, &b.q, sizeof(a.q)) == 0 &&
           std::memcmp(&a.p, &b.p, sizeof(a.p)) == 0 &&
           std::memcmp(&a.i, &b.i, sizeof(a.i)) == 0 &&
           a.r == b.r && a.pc == b.pc && a.mac == b.mac &&
           a.clip == b.clip && a.status == b.status && a.cycles == b.cycles &&
           a.ebit == b.ebit && a.haltAfterDelaySlot == b.haltAfterDelaySlot &&
           a.dBitEnabled == b.dBitEnabled && a.tBitEnabled == b.tBitEnabled &&
           a.stoppedByD == b.stoppedByD && a.stoppedByT == b.stoppedByT &&
           a.top == b.top && a.itop == b.itop &&
           a.branchPending == b.branchPending && a.branchTarget == b.branchTarget &&
           a.branchDelay == b.branchDelay;
}

constexpr uint32_t upperNop = 0x000002ffu;
constexpr uint32_t lowerNop = 0x8000033cu;
constexpr unsigned pairCount = 24;
using Program = std::array<uint32_t, pairCount * 2>;

Program makeProgram(unsigned variant)
{
    Program program{};
    for (unsigned i = 0; i < pairCount; ++i) {
        program[i * 2] = lowerNop;
        program[i * 2 + 1] = upperNop;
    }
    if (variant == 1) {
        // Independent integer operations, masked VF writes and memory transfers.
        program[0] = 0x10010002u;
        program[2] = 0x090f0800u;
        program[4] = 0x0bef0801u;
        program[7] = 0x01e21068u;
        program[9] = 0x01031868u;
        program[10] = 0x03e00800u;
    }
    if (variant == 2) {
        for (unsigned i = 0; i < pairCount - 2; ++i) {
            // Write different VI registers from VI0, then read the previous
            // register to exercise the block's dependency boundary.
            const unsigned dst = 1 + (i % 14);
            const unsigned src = i % 4 == 3 ? dst - 1 : 0;
            program[i * 2] = (0x08u << 25) | (dst << 16) | (src << 11) | 3u;
        }
    }
    if (variant == 3) {
        for (unsigned i = 0; i < pairCount - 2; ++i) {
            const unsigned dst = 4 + (i % 12);
            const unsigned src = i % 4 == 3 ? dst - 1 : 2;
            const unsigned mask = i % 2 == 0 ? 0xf : 0x8;
            program[i * 2 + 1] = (mask << 21) | (3u << 16) | (src << 11) |
                                 (dst << 6) | 0x10u;
        }
    }
    program[(pairCount - 2) * 2 + 1] |= 0x40000000u;
    return program;
}

void runCase(VU1Interpreter::Unit unit, unsigned variant, unsigned budget, bool split)
{
    PS2Memory fastMemory, referenceMemory;
    auto* fastCode = unit == VU1Interpreter::Unit::VU1 ? fastMemory.getVU1Code() : fastMemory.getVU0Code();
    auto* refCode = unit == VU1Interpreter::Unit::VU1 ? referenceMemory.getVU1Code() : referenceMemory.getVU0Code();
    auto* fastData = unit == VU1Interpreter::Unit::VU1 ? fastMemory.getVU1Data() : fastMemory.getVU0Data();
    auto* refData = unit == VU1Interpreter::Unit::VU1 ? referenceMemory.getVU1Data() : referenceMemory.getVU0Data();
    auto program = makeProgram(variant);
    std::memcpy(fastCode, program.data(), sizeof(program));
    std::memcpy(refCode, program.data(), sizeof(program));
    VU1Interpreter fast(unit), reference(unit);
    GS fastGs, referenceGs;
    for (unsigned i = 0; i < 4; ++i) {
        fast.state().vf[2][i] = reference.state().vf[2][i] = float(i + 2);
        fast.state().vf[3][i] = reference.state().vf[3][i] = float(i + 7);
    }
    auto compare = [&] {
        require(sameState(fast.state(), reference.state()), "VU state differs");
        const unsigned dataSize = unit == VU1Interpreter::Unit::VU1 ? 16384 : 4096;
        require(std::memcmp(fastData, refData, dataSize) == 0, "VU memory differs");
    };
    auto execute = [&](bool optimized) {
        drakengard::vuFastBlockTest::enabled = optimized;
        auto& vu = optimized ? fast : reference;
        vu.execute(optimized ? fastCode : refCode, sizeof(program),
                   optimized ? fastData : refData,
                   unit == VU1Interpreter::Unit::VU1 ? 16384 : 4096,
                   optimized ? fastGs : referenceGs,
                   optimized ? &fastMemory : &referenceMemory, 0, 7, 9, budget);
    };
    execute(true);
    execute(false);
    compare();
    if (split) {
        // Modify an instruction without changing code size. Both caches must
        // notice the change at the next resume.
        const uint32_t replacement = 0x10020003u;
        const uint32_t address = (unit == VU1Interpreter::Unit::VU1 ? PS2_VU1_CODE_BASE : PS2_VU0_CODE_BASE) + 16 * 8;
        fastMemory.write32(address, replacement);
        referenceMemory.write32(address, replacement);
        for (unsigned n = 0; n < 64; ++n) {
            drakengard::vuFastBlockTest::enabled = true;
            fast.resume(fastCode, sizeof(program), fastData,
                        unit == VU1Interpreter::Unit::VU1 ? 16384 : 4096,
                        fastGs, &fastMemory, 7, 9, budget);
            drakengard::vuFastBlockTest::enabled = false;
            reference.resume(refCode, sizeof(program), refData,
                             unit == VU1Interpreter::Unit::VU1 ? 16384 : 4096,
                             referenceGs, &referenceMemory, 7, 9, budget);
            compare();
            if (fast.state().cycles >= 50) break;
        }
    }
}

void checkCodeInvalidation(VU1Interpreter::Unit unit)
{
    PS2Memory memory;
    GS gs;
    const bool vu1 = unit == VU1Interpreter::Unit::VU1;
    auto* code = vu1 ? memory.getVU1Code() : memory.getVU0Code();
    auto* data = vu1 ? memory.getVU1Data() : memory.getVU0Data();
    auto program = makeProgram(0);
    std::memcpy(code, program.data(), sizeof(program));
    VU1Interpreter vu(unit);
    drakengard::vuFastBlockTest::enabled = true;
    vu.execute(code, sizeof(program), data, vu1 ? 16384 : 4096, gs, &memory, 0, 7, 9, 2);
    require(vu.state().pc == 16, "Unexpected split point");
    const uint32_t instruction = 0x10020003u;
    memory.write32((vu1 ? PS2_VU1_CODE_BASE : PS2_VU0_CODE_BASE) + 16, instruction);
    vu.resume(code, sizeof(program), data, vu1 ? 16384 : 4096, gs, &memory, 7, 9, 32);
    require(vu.state().vi[2] == 3, "Modified microcode was not decoded");
}

void checkOutstandingWrite(VU1Interpreter::Unit unit, unsigned budget, bool acc, bool control = false)
{
    PS2Memory fastMemory, referenceMemory;
    GS fastGs, referenceGs;
    const bool vu1 = unit == VU1Interpreter::Unit::VU1;
    const unsigned dataSize = vu1 ? 16384 : 4096;
    auto* fastCode = vu1 ? fastMemory.getVU1Code() : fastMemory.getVU0Code();
    auto* refCode = vu1 ? referenceMemory.getVU1Code() : referenceMemory.getVU0Code();
    auto* fastData = vu1 ? fastMemory.getVU1Data() : fastMemory.getVU0Data();
    auto* refData = vu1 ? referenceMemory.getVU1Data() : referenceMemory.getVU0Data();
    auto program = makeProgram(0);
    if (acc) {
        program[1] = budget == 1
                         ? (0x01e1083cu & ~(0xfu << 21)) | (0x8u << 21) // Partial-lane ADDAX.
                         : 0x01e1083cu; // Full-mask ADDAX.
        program[5] = (0xfu << 21) | (3u << 16) | (2u << 11) | (4u << 6) | 0x29u; // MADD
    } else {
        if (!control)
            program[0] = (0xfu << 21) | (3u << 16); // LQ VF3, 0(VI0)
        program[5] = (0xfu << 21) | (2u << 16) | (3u << 11) | (4u << 6) | 0x2bu; // MAX
    }
    std::memcpy(fastCode, program.data(), sizeof(program));
    std::memcpy(refCode, program.data(), sizeof(program));
    const float data[4] = {11, 12, 13, 14};
    std::memcpy(fastData, data, sizeof(data));
    std::memcpy(refData, data, sizeof(data));
    auto fastStorage = std::make_unique<VU1Interpreter>(unit);
    auto referenceStorage = std::make_unique<VU1Interpreter>(unit);
    VU1Interpreter& fast = *fastStorage;
    VU1Interpreter& reference = *referenceStorage;
    for (unsigned i = 0; i < 4; ++i) {
        fast.state().vf[1][i] = reference.state().vf[1][i] = 1;
        fast.state().vf[2][i] = reference.state().vf[2][i] = 2;
        fast.state().vf[3][i] = reference.state().vf[3][i] = acc ? 3 : control ? 11 : 100;
        fast.state().acc[i] = reference.state().acc[i] = 100;
    }
    auto compare = [&] {
        require(sameState(fast.state(), reference.state()), "Outstanding write: VU state differs");
        require(std::memcmp(fastData, refData, dataSize) == 0, "Outstanding write: memory differs");
    };
    drakengard::vuFastBlockTest::enabled = true;
    fast.execute(fastCode, sizeof(program), fastData, dataSize, fastGs, &fastMemory, 0, 7, 9, 1);
    drakengard::vuFastBlockTest::enabled = false;
    reference.execute(refCode, sizeof(program), refData, dataSize, referenceGs, &referenceMemory, 0, 7, 9, 1);
    compare();
    require(fast.state().cycles == 1 && fast.state().pc == 8, "Unexpected hazard setup");
    if (acc && budget == 1)
        require(fast.state().acc[0] == 2 && fast.state().acc[1] == 100 &&
                fast.state().acc[2] == 100 && fast.state().acc[3] == 100,
                "Partial ACC writer changed the wrong lanes");

    const auto entries = drakengard::vuFastBlockTest::entries;
    drakengard::vuFastBlockTest::enabled = true;
    fast.resume(fastCode, sizeof(program), fastData, dataSize, fastGs, &fastMemory, 7, 9, budget);
    // At budget 2, any block must start at PC 8 and include the VF3 reader.
    // Longer resumes may legally enter a block after the hazard has cleared.
    if (!acc && budget == 2) {
        require(control ? drakengard::vuFastBlockTest::entries == entries + 1
                        : drakengard::vuFastBlockTest::entries == entries,
                control ? "Eligible VF block was not entered" : "Block entered with pending write");
        if (control)
            require(fast.state().pc == 24 && fast.state().cycles == 3, "Unexpected VF control block");
    }
    drakengard::vuFastBlockTest::enabled = false;
    reference.resume(refCode, sizeof(program), refData, dataSize, referenceGs, &referenceMemory, 7, 9, budget);
    compare();
    if (acc && budget == 1)
        require(fast.state().cycles == 2 && fast.state().pc == 16,
                "Unrelated pair did not stop at the second split budget");
    for (unsigned n = 0; n < 8; ++n) {
        drakengard::vuFastBlockTest::enabled = true;
        fast.resume(fastCode, sizeof(program), fastData, dataSize, fastGs, &fastMemory, 7, 9, 1);
        drakengard::vuFastBlockTest::enabled = false;
        reference.resume(refCode, sizeof(program), refData, dataSize, referenceGs, &referenceMemory, 7, 9, 1);
        compare();
        if (acc && budget == 1 && n == 0) {
            // kAccForwardLatency is 1: the full-ACC reader at cycle 2 must not stall.
            require(fast.state().cycles == 3 && fast.state().pc == 24,
                    "Full-ACC reader did not observe the expected forwarding cycle");
            require(fast.state().vf[4][0] == 8 && fast.state().vf[4][1] == 106 &&
                    fast.state().vf[4][2] == 106 && fast.state().vf[4][3] == 106,
                    "Full-ACC reader did not observe the partial ACC result");
        }
    }
    require(fast.state().vf[4][0] == (acc ? 8.0f : 11.0f), "Dependent result was not observed");
    const auto clearedEntries = drakengard::vuFastBlockTest::entries;
    drakengard::vuFastBlockTest::enabled = true;
    fast.resume(fastCode, sizeof(program), fastData, dataSize, fastGs, &fastMemory, 7, 9, 2);
    require(drakengard::vuFastBlockTest::entries > clearedEntries, "FastBlock not entered after hazard cleared");
    drakengard::vuFastBlockTest::enabled = false;
    reference.resume(refCode, sizeof(program), refData, dataSize, referenceGs, &referenceMemory, 7, 9, 2);
    compare();
}

struct FmacScheduleResult {
    VU1State state;
    std::array<uint8_t, 16384> data{};
    unsigned dataSize{};
};

FmacScheduleResult runFmacFlagDeadlines(VU1Interpreter::Unit unit, bool optimized, unsigned splitAt)
{
    PS2Memory memory;
    GS gs;
    const bool vu1 = unit == VU1Interpreter::Unit::VU1;
    const unsigned dataSize = vu1 ? 16384 : 4096;
    auto* code = vu1 ? memory.getVU1Code() : memory.getVU0Code();
    auto* data = vu1 ? memory.getVU1Data() : memory.getVU0Data();
    Program program = makeProgram(0);
    const auto fmac = [](unsigned fd) {
        return (0xfu << 21) | (3u << 16) | (2u << 11) | (fd << 6) | 0x2au;
    };
    program[1] = fmac(4); // MUL VF4,VF2,VF3
    program[2] = (0x40u << 25) | (3u << 16) | (2u << 11) | 0x3bcu; // DIV Q,VF2x,VF3x
    program[4] = (0x40u << 25) | 0x3bfu; // WAITQ
    program[5] = (0xfu << 21) | (3u << 16) | (4u << 11) | (5u << 6) | 0x2bu; // MAX reads VF4
    constexpr uint32_t clip = (3u << 16) | (2u << 11) | 0x3fu | (0x1fu << 4);
    for (unsigned pair = 3; pair < 18; ++pair)
        program[pair * 2 + 1] = pair % 2 == 0 ? fmac(6 + pair % 8) : clip;
    std::memcpy(code, program.data(), sizeof(program));

    auto storage = std::make_unique<VU1Interpreter>(unit);
    auto& vu = *storage;
    const std::array<float, 4> lhs{-2, 0, 3, 0.5f}, ones{1, 1, 1, 1};
    std::memcpy(vu.state().vf[2], lhs.data(), sizeof(lhs));
    std::memcpy(vu.state().vf[3], ones.data(), sizeof(ones));
    drakengard::vuFastBlockTest::enabled = optimized;
    if (splitAt) {
        vu.execute(code, sizeof(program), data, dataSize, gs, &memory, 0, 7, 9, splitAt);
        vu.resume(code, sizeof(program), data, dataSize, gs, &memory, 7, 9, 128);
    } else {
        vu.execute(code, sizeof(program), data, dataSize, gs, &memory, 0, 7, 9, 128);
    }
    drakengard::vuFastBlockTest::enabled = true;
    require(vu.state().cycles < 128 && !vu.state().ebit && !vu.state().haltAfterDelaySlot,
            "FMAC flag deadline program did not finish");
    require(vu.state().q == -2.0f && vu.state().mac == 0x84u &&
            (vu.state().status & 0xc3u) == 0xc3u,
            "FMAC flags or active WAITQ result were not committed");
    require(vu.state().vf[5][0] == 1.0f && vu.state().vf[5][1] == 1.0f &&
            vu.state().vf[5][2] == 3.0f && vu.state().vf[5][3] == 1.0f,
            "Dependent MAX did not observe the FMAC result");
    FmacScheduleResult result{};
    result.state = vu.state();
    result.dataSize = dataSize;
    std::memcpy(result.data.data(), data, dataSize);
    return result;
}

void checkFmacFlagDeadlines(VU1Interpreter::Unit unit)
{
    const auto same = [](const FmacScheduleResult& a, const FmacScheduleResult& b) {
        return sameState(a.state, b.state) && a.dataSize == b.dataSize &&
               std::memcmp(a.data.data(), b.data.data(), a.dataSize) == 0;
    };
    const auto fastWhole = runFmacFlagDeadlines(unit, true, 0);
    const auto referenceWhole = runFmacFlagDeadlines(unit, false, 0);
    require(same(fastWhole, referenceWhole), "FMAC flag deadline differs from reference");
    // Bracket the first FMAC deadline (4 cycles) and the DIV/WAITQ deadline (8).
    for (unsigned splitAt : {3u, 4u, 5u, 7u, 8u, 9u}) {
        const auto fastSplit = runFmacFlagDeadlines(unit, true, splitAt);
        const auto referenceSplit = runFmacFlagDeadlines(unit, false, splitAt);
        require(same(fastWhole, fastSplit) && same(referenceWhole, referenceSplit) &&
                same(fastSplit, referenceSplit),
                "FMAC flag FIFO wrap diverged across deadline split/resume");
    }
}

FmacScheduleResult runIndependentFmacs(VU1Interpreter::Unit unit, bool optimized,
                                       unsigned budget, bool split, uint32_t* firstBlockLength = nullptr)
{
    PS2Memory memory;
    GS gs;
    const bool vu1 = unit == VU1Interpreter::Unit::VU1;
    const unsigned dataSize = vu1 ? 16384 : 4096;
    auto* code = vu1 ? memory.getVU1Code() : memory.getVU0Code();
    auto* data = vu1 ? memory.getVU1Data() : memory.getVU0Data();
    Program program = makeProgram(0);
    const auto fmac = [](unsigned fd) {
        return (0xfu << 21) | (3u << 16) | (2u << 11) | (fd << 6) | 0x2au;
    };
    for (unsigned pair = 0; pair < 2; ++pair)
        program[pair * 2 + 1] = fmac(4u + (pair % 12u));
    constexpr uint32_t clip = (3u << 16) | (2u << 11) | 0x3fu | (0x1fu << 4);
    for (unsigned pair = 4; pair < pairCount; ++pair)
        program[pair * 2 + 1] = clip;
    std::memcpy(code, program.data(), sizeof(program));

    auto storage = std::make_unique<VU1Interpreter>(unit);
    auto& vu = *storage;
    const std::array<float, 4> lhs{-2, 0, 3, 0.5f}, ones{1, 1, 1, 1};
    std::memcpy(vu.state().vf[2], lhs.data(), sizeof(lhs));
    std::memcpy(vu.state().vf[3], ones.data(), sizeof(ones));
    drakengard::vuFastBlockTest::enabled = optimized;
    vu.execute(code, sizeof(program), data, dataSize, gs, &memory, 0, 7, 9, budget);
    if (firstBlockLength)
        *firstBlockLength = drakengard::vuFastBlockTest::longest;
    constexpr unsigned targetCycles = pairCount + 8;
    for (unsigned resume = 0; resume < 64 && vu.state().cycles < targetCycles; ++resume)
    {
        const unsigned remaining = targetCycles - static_cast<unsigned>(vu.state().cycles);
        vu.resume(code, sizeof(program), data, dataSize, gs, &memory, 7, 9,
                  split ? std::min(budget, remaining) : remaining);
    }
    drakengard::vuFastBlockTest::enabled = true;
    require(vu.state().cycles >= targetCycles, "Independent FMAC sequence did not reach comparison point");
    FmacScheduleResult result{};
    result.state = vu.state();
    result.dataSize = dataSize;
    std::memcpy(result.data.data(), data, dataSize);
    return result;
}

void checkIndependentFmacFastBlocks(VU1Interpreter::Unit unit)
{
    const auto same = [](const FmacScheduleResult& a, const FmacScheduleResult& b) {
        return sameState(a.state, b.state) && a.dataSize == b.dataSize &&
               std::memcmp(a.data.data(), b.data.data(), a.dataSize) == 0;
    };
    for (unsigned budget : {2u, 3u, 4u, 8u, 16u, 64u}) {
        const auto entries = drakengard::vuFastBlockTest::entries;
        drakengard::vuFastBlockTest::longest = 0;
        uint32_t firstBlockLength = 0;
        const auto fastWhole = runIndependentFmacs(unit, true, budget, false, &firstBlockLength);
        require(drakengard::vuFastBlockTest::entries > entries,
                "Independent FMAC sequence did not enter FastBlock");
        require(firstBlockLength == std::min(budget, 3u),
                "FMAC FastBlock crossed the flag-ready boundary");
        const auto referenceWhole = runIndependentFmacs(unit, false, budget, false);
        require(same(fastWhole, referenceWhole), "Independent FMAC state differs from reference");
        const auto fastSplit = runIndependentFmacs(unit, true, budget, true);
        const auto referenceSplit = runIndependentFmacs(unit, false, budget, true);
        require(same(fastWhole, fastSplit) && same(referenceWhole, referenceSplit) &&
                same(fastSplit, referenceSplit), "Independent FMAC split/resume differs from reference");
    }
}

FmacScheduleResult runFmacFlagReadBoundary(VU1Interpreter::Unit unit, bool optimized,
                                           unsigned budget, bool split)
{
    PS2Memory memory;
    GS gs;
    const bool vu1 = unit == VU1Interpreter::Unit::VU1;
    const unsigned dataSize = vu1 ? 16384 : 4096;
    auto* code = vu1 ? memory.getVU1Code() : memory.getVU0Code();
    auto* data = vu1 ? memory.getVU1Data() : memory.getVU0Data();
    Program program = makeProgram(0);
    const auto fmac = [](unsigned fd) {
        return (0xfu << 21) | (3u << 16) | (2u << 11) | (fd << 6) | 0x2au;
    };
    const auto fseq = [](unsigned it, uint32_t immediate) {
        return (0x14u << 25) | (it << 16) | (immediate & 0x7FFu);
    };
    program[1] = fmac(4);
    program[3 * 2] = fseq(1, 0x001u);
    program[4 * 2] = fseq(2, 0x3fDu);
    program[5 * 2] = fseq(3, 0x000u);
    std::memcpy(code, program.data(), sizeof(program));

    auto storage = std::make_unique<VU1Interpreter>(unit);
    auto& vu = *storage;
    const std::array<float, 4> lhs{-2, 0, 3, 0.5f}, ones{1, 1, 1, 1};
    std::memcpy(vu.state().vf[2], lhs.data(), sizeof(lhs));
    std::memcpy(vu.state().vf[3], ones.data(), sizeof(ones));
    vu.state().status = 0x20u;
    drakengard::vuFastBlockTest::enabled = optimized;
    vu.execute(code, sizeof(program), data, dataSize, gs, &memory, 0, 7, 9, budget);
    constexpr unsigned targetCycles = pairCount + 8;
    for (unsigned resume = 0; resume < 64 && vu.state().cycles < targetCycles; ++resume)
    {
        const unsigned remaining = targetCycles - static_cast<unsigned>(vu.state().cycles);
        vu.resume(code, sizeof(program), data, dataSize, gs, &memory, 7, 9,
                  split ? std::min(budget, remaining) : remaining);
    }
    drakengard::vuFastBlockTest::enabled = true;
    require(vu.state().cycles >= targetCycles, "FMAC flag-read sequence did not reach comparison point");
    FmacScheduleResult result{};
    result.state = vu.state();
    result.dataSize = dataSize;
    std::memcpy(result.data.data(), data, dataSize);
    return result;
}

void checkFmacFlagReadBoundary(VU1Interpreter::Unit unit)
{
    const auto same = [](const FmacScheduleResult& a, const FmacScheduleResult& b) {
        return sameState(a.state, b.state) && a.dataSize == b.dataSize &&
               std::memcmp(a.data.data(), b.data.data(), a.dataSize) == 0;
    };
    for (unsigned budget : {1u, 2u, 3u, 4u, 5u, 8u, 16u}) {
        const auto entries = drakengard::vuFastBlockTest::entries;
        const auto fastWhole = runFmacFlagReadBoundary(unit, true, budget, false);
        require(drakengard::vuFastBlockTest::entries > entries,
                "FMAC flag-read sequence did not enter FastBlock");
        const auto referenceWhole = runFmacFlagReadBoundary(unit, false, budget, false);
        require(same(fastWhole, referenceWhole), "FMAC flag-read state differs from reference");
        const auto fastSplit = runFmacFlagReadBoundary(unit, true, budget, true);
        const auto referenceSplit = runFmacFlagReadBoundary(unit, false, budget, true);
        require(same(fastWhole, fastSplit) && same(referenceWhole, referenceSplit) &&
                same(fastSplit, referenceSplit), "FMAC flag-read split/resume differs from reference");
    }
}

using WordLanes = std::array<uint32_t, 4>;

int64_t rawMinMaxKey(uint32_t bits) noexcept
{
    const int64_t magnitude = static_cast<int64_t>(bits & 0x7fffffffu);
    return (bits & 0x80000000u) != 0u ? -magnitude : magnitude;
}

uint32_t rawMaxBits(uint32_t a, uint32_t b) noexcept
{
    return rawMinMaxKey(a) > rawMinMaxKey(b) ? a : b;
}

uint32_t rawMinBits(uint32_t a, uint32_t b) noexcept
{
    return rawMinMaxKey(a) < rawMinMaxKey(b) ? a : b;
}

uint32_t encodeUpper(unsigned op, unsigned fd, unsigned ft, unsigned fs)
{
    return (0xfu << 21) | (ft << 16) | (fs << 11) | (fd << 6) | op;
}

WordLanes runUpperOpBits(VU1Interpreter::Unit unit, uint32_t upper,
                         const WordLanes& vsBits, const WordLanes& vtBits,
                         uint32_t iBits, unsigned resultReg, bool optimized)
{
    PS2Memory memory;
    GS gs;
    const bool vu1 = unit == VU1Interpreter::Unit::VU1;
    const unsigned dataSize = vu1 ? 16384 : 4096;
    auto* code = vu1 ? memory.getVU1Code() : memory.getVU0Code();
    auto* data = vu1 ? memory.getVU1Data() : memory.getVU0Data();
    Program program = makeProgram(0);
    program[1] = upper;
    std::memcpy(code, program.data(), sizeof(program));
    auto vu = std::make_unique<VU1Interpreter>(unit);
    std::memcpy(vu->state().vf[2], vsBits.data(), sizeof(vsBits));
    std::memcpy(vu->state().vf[3], vtBits.data(), sizeof(vtBits));
    std::memset(vu->state().vf[4], 0, sizeof(vu->state().vf[4]));
    std::memcpy(&vu->state().i, &iBits, sizeof(iBits));
    const bool previous = drakengard::vuFastBlockTest::enabled;
    drakengard::vuFastBlockTest::enabled = optimized;
    vu->execute(code, sizeof(program), data, dataSize, gs, &memory, 0, 7, 9, 128);
    drakengard::vuFastBlockTest::enabled = previous;
    WordLanes result{};
    std::memcpy(result.data(), vu->state().vf[resultReg], sizeof(result));
    return result;
}

void checkRawUpperHelpers()
{
    constexpr uint32_t patterns[] = {
        0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u,
        0x007fffffu, 0x807fffffu, 0x00800000u, 0x80800000u,
        0x3f800000u, 0xbf800000u, 0x7f7fffffu, 0xff7fffffu,
        0x7f800000u, 0xff800000u, 0x7fc12345u, 0xffc12345u,
        0x7fffffffu, 0xffffffffu};
    for (uint32_t a : patterns) {
        const float fa = std::bit_cast<float>(a);
        require(std::bit_cast<uint32_t>(drakengard::vuAbsRaw(fa)) == (a & 0x7fffffffu),
                "Raw ABS helper changed magnitude bits");
        for (uint32_t b : patterns) {
            const float fb = std::bit_cast<float>(b);
            require(std::bit_cast<uint32_t>(drakengard::vuMaxRaw(fa, fb)) == rawMaxBits(a, b),
                    "Raw MAX helper ordering mismatch");
            require(std::bit_cast<uint32_t>(drakengard::vuMiniRaw(fa, fb)) == rawMinBits(a, b),
                    "Raw MINI helper ordering mismatch");
        }
    }
}

void checkRawUpperOps(VU1Interpreter::Unit unit)
{
    const auto check = [&](uint32_t upper, const WordLanes& vs, const WordLanes& vt,
                           uint32_t iBits, const WordLanes& expected, const char* message) {
        const auto fast = runUpperOpBits(unit, upper, vs, vt, iBits, 4, true);
        const auto reference = runUpperOpBits(unit, upper, vs, vt, iBits, 4, false);
        require(fast == expected && reference == expected && fast == reference, message);
    };

    struct VectorCase {
        WordLanes a;
        WordLanes b;
    };
    const VectorCase vectorCases[] = {
        {{0x00000001u, 0x80000001u, 0x7f800000u, 0xff800000u},
         {0x00000000u, 0x80000002u, 0x7f7fffffu, 0xff7fffffu}},
        {{0x007fffffu, 0x7fc12345u, 0xffc12345u, 0x80000001u},
         {0x00800000u, 0xffc12345u, 0x7fc12345u, 0x00000001u}},
        {{0x00000000u, 0x80000000u, 0x7fffffffu, 0xffffffffu},
         {0x80000000u, 0x00000000u, 0x7f800000u, 0x7f800000u}},
        {{0xbf800000u, 0xc0000000u, 0x3f800000u, 0x80000001u},
         {0x80000000u, 0x00000000u, 0x40000000u, 0x80000002u}},
    };
    const auto entries = drakengard::vuFastBlockTest::entries;
    for (const auto& test : vectorCases) {
        for (unsigned op : {0x2bu, 0x2fu}) {
            WordLanes expected{};
            for (unsigned lane = 0; lane < 4u; ++lane)
                expected[lane] = op == 0x2bu ? rawMaxBits(test.a[lane], test.b[lane])
                                             : rawMinBits(test.a[lane], test.b[lane]);
            check(encodeUpper(op, 4, 3, 2), test.a, test.b, 0, expected,
                  "Raw vector MAX/MINI mismatch");
        }
    }

    const WordLanes bcScalars{0x00000001u, 0x80000001u, 0x7fc12345u, 0xffc12345u};
    const WordLanes bcVectors{0x00000000u, 0x80000002u, 0x7f7fffffu, 0xff7fffffu};
    for (unsigned lane = 0; lane < 4u; ++lane) {
        for (unsigned op : {0x10u + lane, 0x14u + lane}) {
            WordLanes expected{};
            for (unsigned c = 0; c < 4u; ++c)
                expected[c] = op < 0x14u ? rawMaxBits(bcVectors[c], bcScalars[lane])
                                         : rawMinBits(bcVectors[c], bcScalars[lane]);
            check(encodeUpper(op, 4, 3, 2), bcVectors, bcScalars, 0, expected,
                  "Raw MAXbc/MINIbc mismatch");
        }
    }

    const WordLanes iVectors{0x00000000u, 0x80000002u, 0x7f7fffffu, 0xff7fffffu};
    for (uint32_t scalar : {0x00000000u, 0x00000001u, 0x80000001u,
                            0x7f800000u, 0x7fc12345u, 0xffc12345u}) {
        for (unsigned op : {0x1du, 0x1fu}) {
            WordLanes expected{};
            for (unsigned c = 0; c < 4u; ++c)
                expected[c] = op == 0x1du ? rawMaxBits(iVectors[c], scalar)
                                          : rawMinBits(iVectors[c], scalar);
            check(encodeUpper(op, 4, 3, 2), iVectors, WordLanes{}, scalar, expected,
                  "Raw MAXi/MINIi mismatch");
        }
    }

    const WordLanes absInputs[] = {
        {0x00000001u, 0x80000001u, 0xffc12345u, 0x80000000u},
        {0x7f800000u, 0xffffffffu, 0x007fffffu, 0x807fffffu},
    };
    constexpr uint32_t absInstruction = (0xfu << 21) | (4u << 16) | (2u << 11) | 0x1fdu;
    for (const auto& input : absInputs) {
        WordLanes expected{};
        for (unsigned lane = 0; lane < 4u; ++lane)
            expected[lane] = input[lane] & 0x7fffffffu;
        check(absInstruction, input, WordLanes{}, 0, expected,
              "Raw ABS did not clear only the sign bit");
    }
    require(drakengard::vuFastBlockTest::entries > entries,
            "Raw upper op tests did not enter FastBlock");
}
}

int main()
{
    checkRawUpperHelpers();
    for (auto unit : {VU1Interpreter::Unit::VU0, VU1Interpreter::Unit::VU1}) {
        checkFmacFlagDeadlines(unit);
        checkIndependentFmacFastBlocks(unit);
        checkFmacFlagReadBoundary(unit);
        checkRawUpperOps(unit);
        checkCodeInvalidation(unit);
        for (unsigned budget = 2; budget <= 8; ++budget)
            for (unsigned scenario = 0; scenario < 3; ++scenario)
                if (scenario != 2 || budget == 2)
                    checkOutstandingWrite(unit, budget, scenario == 1, scenario == 2);
        checkOutstandingWrite(unit, 1, true);
        for (unsigned variant : {0u, 1u, 2u, 3u}) {
            const auto initialEntries = drakengard::vuFastBlockTest::entries;
            for (unsigned budget : {1u, 2u, 15u, 16u, 17u, 64u})
                for (bool split : {false, true})
                    runCase(unit, variant, budget, split);
            if (variant != 2)
                require(drakengard::vuFastBlockTest::entries > initialEntries,
                        "FastBlock was not entered for this unit and program");
        }
    }
    require(drakengard::vuFastBlockTest::entries != 0, "FastBlock was never entered");
    require(drakengard::vuFastBlockTest::longest == 16, "Full-length FastBlock was never entered");
    std::cout << "FastBlock entries: " << drakengard::vuFastBlockTest::entries << '\n';
}
