#include "runtime/ps2_vu1.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/ps2_memory.h"
#include "mtvu.h"
#include "vif1_worker.h"
#include "ps2_vu1_detail.h"
#include "runtime/ps2_address.h"

#include <array>
#include <atomic>
#include <cfenv>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
struct Submission {
    GifPathId path{};
    std::vector<uint8_t> bytes;
    bool flagA{}, flagB{};
    std::thread::id thread;
    int roundingMode{};
    const uint8_t* submitData{};
    const uint8_t* offerData{};
    uint32_t offerBytes{};
    drakengard::GsKickOrigin origin{};
};

std::mutex submissionsMutex;
std::vector<Submission> submissions;

void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

std::vector<Submission> takeSubmissions() {
    std::lock_guard lock(submissionsMutex);
    return submissions;
}

void clearSubmissions() {
    std::lock_guard lock(submissionsMutex);
    submissions.clear();
}

constexpr uint32_t kUpperNop = 0x000002ffu;
constexpr uint32_t kLowerNop = 0x8000033cu;
constexpr uint32_t kDBit = 0x10000000u;
constexpr uint32_t kTBit = 0x08000000u;
constexpr unsigned kPairs = 16;
using Program = std::array<uint32_t, kPairs * 2>;

Program makeProgram(unsigned kicks, uint32_t haltBit) {
    Program program{};
    for (unsigned pair = 0; pair < kPairs; ++pair) {
        program[pair * 2] = kLowerNop;
        program[pair * 2 + 1] = kUpperNop;
    }
    if (kicks >= 1)
        program[0] = 0x800016fcu; // XGKICK VI2
    if (kicks >= 2)
        program[2] = 0x800026fcu; // XGKICK VI4
    program[4 * 2 + 1] |= haltBit;
    program[12 * 2 + 1] |= 0x40000000u; // E-bit
    return program;
}

std::vector<uint8_t> makePacket(uint8_t seed) {
    constexpr uint64_t imageTag = 0x1c00000000028004ull; // IMAGE2, EOP, four payload qwords
    std::vector<uint8_t> packet(16u + 4u * 16u);
    std::memcpy(packet.data(), &imageTag, sizeof(imageTag));
    for (unsigned i = 16; i < packet.size(); ++i)
        packet[i] = static_cast<uint8_t>(seed + i - 16u);
    return packet;
}

void setPacket(uint8_t* data, uint32_t address, const std::vector<uint8_t>& packet) {
    std::memcpy(data + address, packet.data(), packet.size());
}

bool sameState(const VU1State& a, const VU1State& b) {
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

bool sameOrigin(const drakengard::GsKickOrigin& a, const drakengard::GsKickOrigin& b) {
    return a.known == b.known && a.submitPc == b.submitPc &&
           a.vuAddress == b.vuAddress && a.bytes == b.bytes &&
           a.issueCycle == b.issueCycle && a.submitCycle == b.submitCycle;
}

void compareRun(VU1Interpreter& reference, PS2Memory& referenceMemory,
                VU1Interpreter& mtvu, PS2Memory& mtvuMemory,
                const std::vector<Submission>& referencePackets,
                const std::vector<Submission>& mtvuPackets,
                const std::vector<std::vector<uint8_t>>& expectedPackets) {
    check(sameState(reference.state(), mtvu.state()), "MTVU VU state differs from inline execution");
    check(std::memcmp(referenceMemory.getVU1Data(), mtvuMemory.getVU1Data(), 16384u) == 0,
          "MTVU VU data memory differs from inline execution");
    check(std::memcmp(referenceMemory.getVU1Code(), mtvuMemory.getVU1Code(), PS2_VU1_CODE_SIZE) == 0,
          "MTVU VU code memory differs from inline execution");
    check(referencePackets.size() == expectedPackets.size(), "Inline XGKICK packet count differs");
    check(mtvuPackets.size() == referencePackets.size(), "MTVU XGKICK packet count differs");
    for (std::size_t i = 0; i < expectedPackets.size(); ++i) {
        check(referencePackets[i].path == GifPathId::Path1, "Inline XGKICK did not submit on Path1");
        check(mtvuPackets[i].path == GifPathId::Path1, "MTVU XGKICK did not submit on Path1");
        check(referencePackets[i].bytes == expectedPackets[i], "Inline XGKICK packet bytes/order differ");
        check(mtvuPackets[i].bytes == referencePackets[i].bytes, "MTVU XGKICK packet bytes/order differ");
        check(mtvuPackets[i].flagA == referencePackets[i].flagA &&
                  mtvuPackets[i].flagB == referencePackets[i].flagB,
              "MTVU XGKICK submission flags differ");
        check(referencePackets[i].roundingMode == FE_TOWARDZERO &&
                  mtvuPackets[i].roundingMode == FE_TOWARDZERO,
              "XGKICK submit did not run with FE_TOWARDZERO");
        check(mtvuPackets[i].roundingMode == referencePackets[i].roundingMode,
              "MTVU XGKICK submit rounding mode differs");
        check(referencePackets[i].offerData == referencePackets[i].submitData &&
                  mtvuPackets[i].offerData == mtvuPackets[i].submitData &&
                  referencePackets[i].offerBytes == referencePackets[i].bytes.size() &&
                  mtvuPackets[i].offerBytes == mtvuPackets[i].bytes.size(),
              "Path1 offer identity/size differs from the submitted packet");
        check(referencePackets[i].origin.known && mtvuPackets[i].origin.known &&
                  referencePackets[i].origin.bytes == referencePackets[i].bytes.size() &&
                  mtvuPackets[i].origin.bytes == mtvuPackets[i].bytes.size() &&
                  sameOrigin(referencePackets[i].origin, mtvuPackets[i].origin),
              "MTVU Path1 kick origin or cycle metadata differs");
    }
}

void setup(PS2Memory& memory, VU1Interpreter& vu, const Program& program,
           const std::vector<std::vector<uint8_t>>& packets) {
    std::memcpy(memory.getVU1Code(), program.data(), sizeof(program));
    vu.state().vi[2] = 100;
    vu.state().vi[4] = 112;
    if (!packets.empty())
        setPacket(memory.getVU1Data(), 1600, packets[0]);
    if (packets.size() > 1)
        setPacket(memory.getVU1Data(), 1792, packets[1]);
}

std::thread::id runWorker(PS2Memory& memory, const std::thread::id caller,
                          const std::function<void()>& operation) {
    check(drakengard::mtvuProducer == nullptr, "MTVU producer leaked onto the caller thread");
    const int callerRoundingMode = std::fegetround();
    std::thread::id worker;
    drakengard::runMtvu(memory, [&] {
        worker = std::this_thread::get_id();
        check(worker != caller, "MTVU operation ran on the caller thread");
        check(drakengard::mtvuProducer != nullptr, "MTVU producer was not active in the worker");
        const int workerRoundingMode = std::fegetround();
        operation();
        check(std::fegetround() == workerRoundingMode,
              "MTVU did not restore the worker thread's rounding mode");
    });
    check(worker != caller, "MTVU worker identity was not recorded");
    check(drakengard::mtvuProducer == nullptr, "MTVU producer remained active on the caller thread");
    check(std::fegetround() == callerRoundingMode,
          "MTVU changed the caller thread's floating-point rounding mode");
    return worker;
}

void runCase(unsigned kicks, bool split, uint32_t haltBit) {
    auto inlineMemory = std::make_unique<PS2Memory>();
    auto mtvuMemory = std::make_unique<PS2Memory>();
    auto inlineVu = std::make_unique<VU1Interpreter>(VU1Interpreter::Unit::VU1);
    auto mtvuVu = std::make_unique<VU1Interpreter>(VU1Interpreter::Unit::VU1);
    auto inlineGs = std::make_unique<GS>();
    auto mtvuGs = std::make_unique<GS>();
    const Program program = makeProgram(kicks, haltBit);
    std::vector<std::vector<uint8_t>> expectedPackets;
    if (kicks >= 1)
        expectedPackets.push_back(makePacket(0x10));
    if (kicks >= 2)
        expectedPackets.push_back(makePacket(0x80));
    setup(*inlineMemory, *inlineVu, program, expectedPackets);
    setup(*mtvuMemory, *mtvuVu, program, expectedPackets);
    inlineVu->state().dBitEnabled = mtvuVu->state().dBitEnabled = (haltBit & kDBit) != 0u;
    inlineVu->state().tBitEnabled = mtvuVu->state().tBitEnabled = (haltBit & kTBit) != 0u;

    constexpr unsigned partialBudget = 3;
    constexpr unsigned finishBudget = 128;
    const int inlineRoundingMode = std::fegetround();
    auto* inlineCode = inlineMemory->getVU1Code();
    auto* inlineData = inlineMemory->getVU1Data();
    clearSubmissions();
    inlineVu->execute(inlineCode, sizeof(program), inlineData, 16384u,
                      *inlineGs, inlineMemory.get(), 0, 7, 9, split ? partialBudget : finishBudget);
    check(std::fegetround() == inlineRoundingMode,
          "Inline VU execution did not restore the caller rounding mode");
    std::vector<Submission> inlinePartialPackets;
    VU1State inlinePartialState{};
    std::vector<uint8_t> inlinePartialData;
    if (split) {
        inlinePartialPackets = takeSubmissions();
        check(inlinePartialPackets.size() < expectedPackets.size(),
              "Inline XGKICK did not pause during partial delivery");
        inlinePartialState = inlineVu->state();
        inlinePartialData.assign(inlineData, inlineData + 16384u);
        inlineVu->resume(inlineCode, sizeof(program), inlineData, 16384u,
                         *inlineGs, inlineMemory.get(), 7, 9, finishBudget);
        check(std::fegetround() == inlineRoundingMode,
              "Inline VU resume did not restore the caller rounding mode");
    }
    const auto inlinePackets = takeSubmissions();
    if (!expectedPackets.empty())
        for (const auto& packet : inlinePackets)
            check(packet.thread == std::this_thread::get_id(),
                  "Inline XGKICK submit did not run on the caller thread");

    auto* mtvuCode = mtvuMemory->getVU1Code();
    auto* mtvuData = mtvuMemory->getVU1Data();
    clearSubmissions();
    const auto caller = std::this_thread::get_id();
    auto worker = runWorker(*mtvuMemory, caller, [&] {
        mtvuVu->execute(mtvuCode, sizeof(program), mtvuData, 16384u,
                        *mtvuGs, mtvuMemory.get(), 0, 7, 9,
                        split ? partialBudget : finishBudget);
    });
    if (split) {
        const auto partialPackets = takeSubmissions();
        check(partialPackets.size() < expectedPackets.size(),
              "MTVU XGKICK did not pause during partial delivery");
        check(sameState(inlinePartialState, mtvuVu->state()),
              "MTVU partial VU state differs from inline execution");
        check(std::memcmp(inlinePartialData.data(), mtvuData, inlinePartialData.size()) == 0,
              "MTVU partial VU memory differs from inline execution");
        check(partialPackets.size() == inlinePartialPackets.size(),
              "MTVU partial XGKICK packet count differs");
        for (std::size_t i = 0; i < partialPackets.size(); ++i)
            check(partialPackets[i].path == inlinePartialPackets[i].path &&
                      partialPackets[i].bytes == inlinePartialPackets[i].bytes,
                  "MTVU partial XGKICK delivery differs");
        worker = runWorker(*mtvuMemory, std::this_thread::get_id(), [&] {
            mtvuVu->resume(mtvuCode, sizeof(program), mtvuData, 16384u,
                           *mtvuGs, mtvuMemory.get(), 7, 9, finishBudget);
        });
    }
    const auto mtvuPackets = takeSubmissions();
    compareRun(*inlineVu, *inlineMemory, *mtvuVu, *mtvuMemory,
               inlinePackets, mtvuPackets, expectedPackets);
    for (const auto& packet : mtvuPackets) {
        check(packet.thread == caller, "MTVU Path1 submit did not run on the caller thread");
        check(packet.thread != worker, "MTVU Path1 submit unexpectedly ran on the producer worker");
    }
    if (haltBit != 0u) {
        const bool stoppedByD = (haltBit & kDBit) != 0u;
        const bool stoppedByT = (haltBit & kTBit) != 0u;
        check(inlineVu->state().dBitEnabled == stoppedByD &&
                  inlineVu->state().tBitEnabled == stoppedByT &&
                  inlineVu->state().stoppedByD == stoppedByD &&
                  inlineVu->state().stoppedByT == stoppedByT,
              "Inline D/T halt did not set the expected stop flags");
        check(mtvuVu->state().dBitEnabled == stoppedByD &&
                  mtvuVu->state().tBitEnabled == stoppedByT &&
                  mtvuVu->state().stoppedByD == stoppedByD &&
                  mtvuVu->state().stoppedByT == stoppedByT,
              "MTVU D/T halt did not match the inline stop flags");
    }
}

void vif1WorkerVu1Parity() {
    // The opt-in VIF1 worker thread runs VU1 microprograms off the EE thread.
    // Compare a dedicated-worker run with the inline EE run byte for byte.
    auto inlineMemory = std::make_unique<PS2Memory>();
    auto workerMemory = std::make_unique<PS2Memory>();
    auto inlineVu = std::make_unique<VU1Interpreter>(VU1Interpreter::Unit::VU1);
    auto workerVu = std::make_unique<VU1Interpreter>(VU1Interpreter::Unit::VU1);
    auto inlineGs = std::make_unique<GS>();
    auto workerGs = std::make_unique<GS>();
    const Program program = makeProgram(2, 0);
    const std::vector<std::vector<uint8_t>> expected{makePacket(0x10), makePacket(0x80)};
    setup(*inlineMemory, *inlineVu, program, expected);
    setup(*workerMemory, *workerVu, program, expected);

    clearSubmissions();
    inlineVu->execute(inlineMemory->getVU1Code(), sizeof(program), inlineMemory->getVU1Data(), 16384u,
                      *inlineGs, inlineMemory.get(), 0, 7, 9, 128);
    const auto inlinePackets = takeSubmissions();

    clearSubmissions();
    drakengard::Vif1Worker worker;
    worker.start();
    std::atomic<bool> ranOnWorker{false};
    worker.submit([&] {
        ranOnWorker.store(worker.onWorkerThread(), std::memory_order_release);
        workerVu->execute(workerMemory->getVU1Code(), sizeof(program), workerMemory->getVU1Data(), 16384u,
                          *workerGs, workerMemory.get(), 0, 7, 9, 128);
    });
    worker.waitIdle();
    worker.stop();
    check(ranOnWorker.load(std::memory_order_acquire), "VIF1 worker VU1 run did not execute on worker");
    const auto workerPackets = takeSubmissions();
    compareRun(*inlineVu, *inlineMemory, *workerVu, *workerMemory,
               inlinePackets, workerPackets, expected);

    check(drakengard::vif1ThreadAllowed(true, false, false), "VIF1 thread should allow opt-in alone");
    check(!drakengard::vif1ThreadAllowed(false, false, false), "VIF1 thread should stay off by default");
    check(!drakengard::vif1ThreadAllowed(true, true, false), "VIF1 thread must yield to DRAKENGARD_MTVU");
    check(!drakengard::vif1ThreadAllowed(true, false, true), "VIF1 thread must yield to diagnostics");
}
}

PS2Memory::PS2Memory()
    : m_rdram(nullptr), m_scratchpad(nullptr), iop_ram(nullptr),
      m_seenGifCopy(false), m_gsVRAM(nullptr)
{
    m_vu0Code = new uint8_t[4096]{};
    m_vu0Data = new uint8_t[4096]{};
    m_vu1Code = new uint8_t[16384]{};
    m_vu1Data = new uint8_t[16384]{};
}

PS2Memory::~PS2Memory() {
    delete[] m_vu0Code;
    delete[] m_vu0Data;
    delete[] m_vu1Code;
    delete[] m_vu1Data;
}

GS::GS() = default;
void GS::processGIFPacket(const uint8_t*, uint32_t) { std::abort(); }

void PS2Memory::submitGifPacket(GifPathId path, const uint8_t* data, uint32_t size,
                                bool flagA, bool flagB) {
    std::lock_guard lock(submissionsMutex);
    const auto& offer = drakengard::gsKickOrigins.offer;
    submissions.push_back({path, std::vector<uint8_t>(data, data + size),
                           flagA, flagB, std::this_thread::get_id(), std::fegetround(),
                           data, offer.data, offer.bytes, offer.origin});
}

void PS2Memory::write32(uint32_t address, uint32_t value) {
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

int main() {
    try {
        runCase(1, false, 0);       // XGKICK issued from execute
        runCase(1, true, 0);        // partial execute followed by resume
        runCase(2, false, 0);       // packet ordering across multiple kicks
        runCase(0, false, 0);       // no-kick path
        runCase(0, false, kDBit);   // D-bit halt
        runCase(0, false, kTBit);   // T-bit halt
        std::cout << "MTVU XGKICK execute/resume differential passed\n";
        vif1WorkerVu1Parity();
        std::cout << "VIF1 worker VU1 parity and opt-in policy passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
