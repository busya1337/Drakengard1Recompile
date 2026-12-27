#include "runtime/ps2_vu1.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/ps2_memory.h"
#include "runtime/ps2_address.h"
#include "vu_exec_plan.h"

#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>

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
        // Differential only: pending flags can also prevent block entry.
        program[1] = 0x01e1083cu; // ADDAX ACC, VF1, VF1x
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
    VU1Interpreter fast(unit), reference(unit);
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
    for (unsigned n = 0; n < 8; ++n) {
        drakengard::vuFastBlockTest::enabled = true;
        fast.resume(fastCode, sizeof(program), fastData, dataSize, fastGs, &fastMemory, 7, 9, 1);
        drakengard::vuFastBlockTest::enabled = false;
        reference.resume(refCode, sizeof(program), refData, dataSize, referenceGs, &referenceMemory, 7, 9, 1);
        compare();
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
}

int main()
{
    for (auto unit : {VU1Interpreter::Unit::VU0, VU1Interpreter::Unit::VU1}) {
        checkCodeInvalidation(unit);
        for (unsigned budget = 2; budget <= 8; ++budget)
            for (unsigned scenario = 0; scenario < 3; ++scenario)
                if (scenario != 2 || budget == 2)
                    checkOutstandingWrite(unit, budget, scenario == 1, scenario == 2);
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
