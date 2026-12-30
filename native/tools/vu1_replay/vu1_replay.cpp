// Replays VU1 microprogram runs recorded with DRAKENGARD_VU1_RECORD (see
// native/runner/vu1_trace.h) and compares interpreter state, VU1 data memory,
// PATH1 packets and cycle counts against the recording.
//
//   vu1_replay <trace> [repeat] [--ignore-flags] [--ignore-cycles]
//       repeat runs after the checked first pass and reports interpreter speed.
//       --ignore-flags ignores MAC/status arithmetic flags.
//       --ignore-cycles reports cycle differences without failing the run.
//   vu1_replay --self-test <dir>
//       records a small synthetic VU1 run sequence in-process with
//       drakengard::runVu1Recorded, replays it, checks the serialization
//       roundtrip (including packets) and exits non-zero on any mismatch.
//
// The replay runs the interpreter with PS2Memory = nullptr and observes packets
// through GS::processGIFPacket, which is where XGKICK submits when no memory is
// attached. Recorded packet capture in the runner needs the finishXgkick hook
// documented in vu1_trace.h; without it recorded traces have zero packets and
// any XGKICK run will report a packet mismatch.
#include "runtime/gs/gs_frontend.h"
#include "runtime/ps2_memory.h"
#include "runtime/ps2_vu1.h"
#include "vu1_recording.h"
#include "vu1_trace.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef NOGDI
#define NOGDI
#endif
#ifndef NOUSER
#define NOUSER
#endif
#include <windows.h>
#else
#include <time.h>
#endif

namespace {
std::vector<std::vector<uint8_t>> gPackets;
}

GS::GS() = default;
void GS::processGIFPacket(const uint8_t* data, uint32_t size) {
    gPackets.emplace_back(data, data + size);
}

// Minimal PS2Memory stubs for the standalone tool (the tool never boots a game).
PS2Memory::PS2Memory()
    : m_rdram(nullptr), m_scratchpad(nullptr), iop_ram(nullptr), m_seenGifCopy(false),
      m_gsVRAM(nullptr) {
    m_vu0Code = new uint8_t[PS2_VU0_CODE_SIZE]{};
    m_vu0Data = new uint8_t[PS2_VU0_DATA_SIZE]{};
    m_vu1Code = new uint8_t[PS2_VU1_CODE_SIZE]{};
    m_vu1Data = new uint8_t[PS2_VU1_DATA_SIZE]{};
}
PS2Memory::~PS2Memory() {
    delete[] m_vu0Code;
    delete[] m_vu0Data;
    delete[] m_vu1Code;
    delete[] m_vu1Data;
}
void PS2Memory::submitGifPacket(GifPathId, const uint8_t* data, uint32_t size, bool, bool) {
    gPackets.emplace_back(data, data + size);
}
void PS2Memory::write32(uint32_t address, uint32_t value) {
    if (address >= PS2_VU1_CODE_BASE && address + 4u <= PS2_VU1_CODE_BASE + PS2_VU1_CODE_SIZE) {
        std::memcpy(m_vu1Code + address - PS2_VU1_CODE_BASE, &value, 4u);
        markVU1CodeModified();
    } else if (address >= PS2_VU1_DATA_BASE && address + 4u <= PS2_VU1_DATA_BASE + PS2_VU1_DATA_SIZE) {
        std::memcpy(m_vu1Data + address - PS2_VU1_DATA_BASE, &value, 4u);
    } else {
        std::abort();
    }
}

namespace {
using Clock = std::chrono::steady_clock;

uint64_t threadCpuTicks() {
#if defined(_WIN32)
    ULONG64 cycles = 0;
    QueryThreadCycleTime(GetCurrentThread(), &cycles);
    return static_cast<uint64_t>(cycles);
#else
    timespec now{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
    return static_cast<uint64_t>(now.tv_sec) * 1000000000ull + static_cast<uint64_t>(now.tv_nsec);
#endif
}

std::string describeStateDifference(const VU1State& expected, const VU1State& actual,
                                    bool ignoreFlags) {
    std::string diff;
    char line[256];
    for (int reg = 0; reg < 32; ++reg) {
        if (std::memcmp(expected.vf[reg], actual.vf[reg], 16u) != 0) {
            uint32_t e[4], a[4];
            std::memcpy(e, expected.vf[reg], 16u);
            std::memcpy(a, actual.vf[reg], 16u);
            std::snprintf(line, sizeof(line),
                          " vf%d exp=%08x,%08x,%08x,%08x got=%08x,%08x,%08x,%08x", reg,
                          e[0], e[1], e[2], e[3], a[0], a[1], a[2], a[3]);
            diff += line;
        }
    }
    for (int reg = 0; reg < 16; ++reg) {
        if (expected.vi[reg] != actual.vi[reg]) {
            std::snprintf(line, sizeof(line), " vi%d exp=%d got=%d", reg, expected.vi[reg],
                          actual.vi[reg]);
            diff += line;
        }
    }
    auto scalar = [&](const char* name, const void* e, const void* a, size_t size) {
        if (std::memcmp(e, a, size) == 0)
            return;
        uint32_t ev = 0, av = 0;
        std::memcpy(&ev, e, size < 4u ? size : 4u);
        std::memcpy(&av, a, size < 4u ? size : 4u);
        if (size == 8u) {
            uint64_t e8 = 0, a8 = 0;
            std::memcpy(&e8, e, 8u);
            std::memcpy(&a8, a, 8u);
            std::snprintf(line, sizeof(line), " %s exp=%llx got=%llx", name,
                          static_cast<unsigned long long>(e8),
                          static_cast<unsigned long long>(a8));
        } else {
            std::snprintf(line, sizeof(line), " %s exp=%08x got=%08x", name, ev, av);
        }
        diff += line;
    };
    scalar("acc", expected.acc, actual.acc, 16u);
    scalar("q", &expected.q, &actual.q, 4u);
    scalar("p", &expected.p, &actual.p, 4u);
    scalar("i", &expected.i, &actual.i, 4u);
    scalar("r", &expected.r, &actual.r, 4u);
    scalar("pc", &expected.pc, &actual.pc, 4u);
    if (!ignoreFlags)
        scalar("mac", &expected.mac, &actual.mac, 4u);
    scalar("clip", &expected.clip, &actual.clip, 4u);
    if (!ignoreFlags)
        scalar("status", &expected.status, &actual.status, 4u);
    scalar("ebit", &expected.ebit, &actual.ebit, 1u);
    scalar("haltAfterDelaySlot", &expected.haltAfterDelaySlot, &actual.haltAfterDelaySlot, 1u);
    scalar("stoppedByD", &expected.stoppedByD, &actual.stoppedByD, 1u);
    scalar("stoppedByT", &expected.stoppedByT, &actual.stoppedByT, 1u);
    scalar("top", &expected.top, &actual.top, 4u);
    scalar("itop", &expected.itop, &actual.itop, 4u);
    scalar("branchPending", &expected.branchPending, &actual.branchPending, 1u);
    scalar("branchTarget", &expected.branchTarget, &actual.branchTarget, 4u);
    scalar("branchDelay", &expected.branchDelay, &actual.branchDelay, 4u);
    return diff;
}

struct ReplayStats {
    size_t records = 0;
    size_t mismatches = 0;
    size_t resumeMismatches = 0;
    size_t cycleMismatches = 0;
    uint64_t totalCycles = 0;
    long long firstMismatch = -1;
    std::string firstReason;
};

ReplayStats replayRecords(const std::vector<Vu1TraceRecord>& records, int repeat,
                          bool ignoreFlags, bool ignoreCycles) {
    ReplayStats stats;
    stats.records = records.size();
    GS gs;
    VU1Interpreter vu;
    std::vector<uint8_t> code(Vu1TraceRecord::kMemorySize, 0u);
    std::vector<uint8_t> data(Vu1TraceRecord::kMemorySize, 0u);
    double seconds = 0.0;
    uint64_t cpuTicks = 0;
    for (int pass = 0; pass < repeat; ++pass) {
        const auto start = Clock::now();
        const uint64_t startTicks = threadCpuTicks();
        for (size_t index = 0; index < records.size(); ++index) {
            const Vu1TraceRecord& record = records[index];
            if (!record.code.empty())
                code = record.code;
            const uint64_t cyclesBefore = vu.state().cycles;
            vu.state() = record.stateBefore;
            data = record.dataBefore;
            gPackets.clear();
            if (record.resume)
                vu.resume(code.data(), Vu1TraceRecord::kMemorySize, data.data(),
                          Vu1TraceRecord::kMemorySize, gs, nullptr, record.top, record.itop,
                          record.maxCycles);
            else
                vu.execute(code.data(), Vu1TraceRecord::kMemorySize, data.data(),
                           Vu1TraceRecord::kMemorySize, gs, nullptr, record.startPC, record.top,
                           record.itop, record.maxCycles);
            if (pass != 0)
                continue;
            const VU1State& actual = vu.state();
            const uint64_t expectedCycles = record.stateAfter.cycles - record.stateBefore.cycles;
            const uint64_t actualCycles = actual.cycles - cyclesBefore;
            stats.totalCycles += expectedCycles;
            std::string diff = describeStateDifference(record.stateAfter, actual, ignoreFlags);
            const bool dataDiffers = data != record.dataAfter;
            const bool packetsDiffer = gPackets != record.packets;
            const bool cyclesDiffer = !ignoreCycles && expectedCycles != actualCycles;
            std::string reason = diff;
            if (dataDiffers)
                reason += " data";
            if (packetsDiffer)
                reason += " packets";
            if (cyclesDiffer)
                reason += " cycles";
            if (reason.empty()) {
                if (expectedCycles != actualCycles && ignoreCycles && stats.cycleMismatches < 10)
                    std::printf("#%zu pc=0x%x cycles exp=%llu got=%llu (ignored)\n", index,
                                record.startPC, static_cast<unsigned long long>(expectedCycles),
                                static_cast<unsigned long long>(actualCycles));
                continue;
            }
            if (stats.firstMismatch < 0) {
                stats.firstMismatch = static_cast<long long>(index);
                stats.firstReason = reason;
            }
            if (record.resume)
                ++stats.resumeMismatches;
            else
                ++stats.mismatches;
            if (cyclesDiffer)
                ++stats.cycleMismatches;
            const size_t shown = stats.mismatches + stats.resumeMismatches;
            if (shown <= 10u) {
                std::printf("#%zu %s pc=0x%x:%s%s%s%s\n", index, record.resume ? "resume" : "mscal",
                            record.startPC, diff.c_str(), dataDiffers ? " data" : "",
                            packetsDiffer ? " packets" : "", cyclesDiffer ? " cycles" : "");
                if (packetsDiffer)
                    std::printf("   packets exp=%zu got=%zu\n", record.packets.size(),
                                gPackets.size());
                if (cyclesDiffer)
                    std::printf("   cycles exp=%llu got=%llu\n",
                                static_cast<unsigned long long>(expectedCycles),
                                static_cast<unsigned long long>(actualCycles));
                if (dataDiffers) {
                    for (size_t offset = 0; offset + 4u <= data.size(); offset += 4u) {
                        if (std::memcmp(&data[offset], &record.dataAfter[offset], 4u) != 0) {
                            uint32_t e = 0, a = 0;
                            std::memcpy(&e, &record.dataAfter[offset], 4u);
                            std::memcpy(&a, &data[offset], 4u);
                            std::printf("   first data diff at 0x%zx exp=%08x got=%08x\n", offset,
                                        e, a);
                            break;
                        }
                    }
                }
                if (packetsDiffer) {
                    const size_t count =
                        gPackets.size() < record.packets.size() ? gPackets.size()
                                                                : record.packets.size();
                    for (size_t packet = 0; packet < count; ++packet) {
                        if (gPackets[packet] != record.packets[packet]) {
                            size_t byte = 0;
                            while (byte < gPackets[packet].size() &&
                                   byte < record.packets[packet].size() &&
                                   gPackets[packet][byte] == record.packets[packet][byte])
                                ++byte;
                            std::printf("   first packet diff #%zu byte %zu (exp %zu bytes, got "
                                        "%zu bytes)\n",
                                        packet, byte, record.packets[packet].size(),
                                        gPackets[packet].size());
                            break;
                        }
                    }
                }
            }
        }
        if (pass != 0 || repeat == 1) {
            seconds += std::chrono::duration<double>(Clock::now() - start).count();
            cpuTicks += threadCpuTicks() - startTicks;
        }
    }
    const size_t totalMismatches = stats.mismatches + stats.resumeMismatches;
    std::printf("records=%zu mismatches=%zu resume-mismatches=%zu cycle-mismatches=%zu "
                "vu-cycles=%llu\n",
                stats.records, stats.mismatches, stats.resumeMismatches,
                stats.cycleMismatches, static_cast<unsigned long long>(stats.totalCycles));
    if (stats.firstMismatch >= 0)
        std::printf("first difference: record #%lld (%s)\n", stats.firstMismatch,
                    stats.firstReason.c_str());
    const int timedPasses = repeat > 1 ? repeat - 1 : 1;
    std::printf("time per pass=%.3f ms (%.2f ns per VU cycle)\n",
                seconds * 1000.0 / timedPasses,
                stats.totalCycles ? seconds * 1e9 / timedPasses / static_cast<double>(stats.totalCycles)
                                  : 0.0);
#if defined(_WIN32)
    std::printf("thread cpu per pass=%.3f Mcycles\n",
                static_cast<double>(cpuTicks) / 1e6 / timedPasses);
#else
    std::printf("thread cpu per pass=%.3f ms\n",
                static_cast<double>(cpuTicks) / 1e6 / timedPasses);
#endif
    (void)totalMismatches;
    return stats;
}

void setEnvVar(const char* name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

void unsetEnvVar(const char* name) {
#if defined(_WIN32)
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

bool selfTest(const std::string& directory) {
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) {
        std::fprintf(stderr, "self-test: cannot create %s\n", directory.c_str());
        return false;
    }
    const std::string tracePath = (std::filesystem::path(directory) / "synthetic_vu1.trace").string();
    std::remove(tracePath.c_str());
    setEnvVar("DRAKENGARD_VU1_RECORD", tracePath.c_str());
    setEnvVar("DRAKENGARD_VU1_RECORD_COUNT", "3");
    unsetEnvVar("DRAKENGARD_VU1_RECORD_AT");
    unsetEnvVar("DRAKENGARD_VU1_RECORD_PC");

    constexpr uint32_t nop = 0x000002ffu, lowerNop = 0x8000033cu;
    // Same integer/vector/store program as the VU snapshot test, with the
    // XGKICK pair replaced by a lower NOP so it produces no PATH1 packets
    // without the finishXgkick recorder hook.
    std::array<uint32_t, 26> program{
        0x10010002u, nop,           // 0/1
        0x090f0800u, nop,           // 2/3
        0x0bef0801u, nop,           // 4/5
        lowerNop, 0x01e21068u,      // 6/7
        lowerNop, 0x01031868u,      // 8/9
        0x03e00800u, nop,           // 10/11
        lowerNop, nop,              // 12/13 (was XGKICK VI2)
        lowerNop, nop,              // 14/15
        lowerNop, nop,              // 16/17
        lowerNop, nop,              // 18/19
        lowerNop, nop,              // 20/21
        lowerNop, nop | 0x40000000u,// 22/23 E-bit
        lowerNop, nop               // 24/25 delay slot
    };
    PS2Memory memory;
    std::memcpy(memory.getVU1Code(), program.data(), sizeof(program));
    const std::array<uint8_t, 16> seed{0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80,
                                       0x90, 0xa0, 0xb0, 0xc0, 0xd0, 0xe0, 0xf0, 0x01};
    std::memcpy(memory.getVU1Data() + 48, seed.data(), seed.size());
    memory.getVU1Data()[32] = 0xbc;
    memory.getVU1Data()[33] = 0x8a;
    GS gs;
    VU1Interpreter vu(VU1Interpreter::Unit::VU1);
    vu.reset();
    vu.state().vi[2] = 100;
    for (unsigned lane = 0; lane < 4; ++lane) {
        vu.state().vf[2][lane] = static_cast<float>(lane + 2);
        vu.state().vf[3][lane] = static_cast<float>(lane + 7);
    }
    drakengard::runVu1Recorded(vu, memory, false, 0, 7, 9, 8, [&] {
        vu.execute(memory.getVU1Code(), PS2_VU1_CODE_SIZE, memory.getVU1Data(),
                   PS2_VU1_DATA_SIZE, gs, &memory, 0, 7, 9, 8);
    });
    drakengard::runVu1Recorded(vu, memory, true, 0, 7, 9, 40, [&] {
        vu.resume(memory.getVU1Code(), PS2_VU1_CODE_SIZE, memory.getVU1Data(),
                  PS2_VU1_DATA_SIZE, gs, &memory, 7, 9, 40);
    });

    // Third record: one XGKICK PATH1 packet, captured through the vu_micro.cmake
    // vu1TraceOnPacket hook and replayed through GS::processGIFPacket.
    const std::array<uint32_t, 14> kickProgram{
        0x800016fcu, nop,           // XGKICK VI2
        lowerNop, nop,              // 2/3
        lowerNop, nop,              // 4/5
        lowerNop, nop,              // 6/7
        lowerNop, nop,              // 8/9
        lowerNop, nop | 0x40000000u,// 10/11 E-bit
        lowerNop, nop               // 12/13 delay slot
    };
    for (size_t index = 0; index < kickProgram.size(); ++index)
        memory.write32(PS2_VU1_CODE_BASE + static_cast<uint32_t>(index * 4u), kickProgram[index]);
    std::memset(memory.getVU1Data(), 0, PS2_VU1_DATA_SIZE);
    const uint64_t kickTag = 0x1c00000000008001ull;  // IMAGE2, EOP, four payload qwords
    std::memcpy(memory.getVU1Data() + 1600, &kickTag, sizeof(kickTag));
    const std::array<uint8_t, 16> kickPayload{
        0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 0x76, 0x87,
        0x98, 0xa9, 0xba, 0xcb, 0xdc, 0xed, 0xfe, 0x0f
    };
    std::memcpy(memory.getVU1Data() + 1616, kickPayload.data(), kickPayload.size());
    vu.reset();
    vu.state().vi[2] = 100;
    drakengard::runVu1Recorded(vu, memory, false, 0, 0, 0, 64, [&] {
        vu.execute(memory.getVU1Code(), PS2_VU1_CODE_SIZE, memory.getVU1Data(),
                   PS2_VU1_DATA_SIZE, gs, &memory, 0, 0, 0, 64);
    });
    unsetEnvVar("DRAKENGARD_VU1_RECORD");
    unsetEnvVar("DRAKENGARD_VU1_RECORD_COUNT");

    FILE* in = std::fopen(tracePath.c_str(), "rb");
    if (!in) {
        std::fprintf(stderr, "self-test: recorder did not create %s\n", tracePath.c_str());
        return false;
    }
    std::vector<Vu1TraceRecord> records;
    for (;;) {
        Vu1TraceRecord record;
        const Vu1TraceReadResult result = readVu1TraceRecord(in, record);
        if (result == Vu1TraceReadResult::EndOfFile)
            break;
        if (result == Vu1TraceReadResult::Error) {
            std::fclose(in);
            std::fprintf(stderr, "self-test: malformed trace record\n");
            return false;
        }
        records.push_back(std::move(record));
    }
    std::fclose(in);
    if (records.size() != 3u || records[0].resume != 0u || records[1].resume != 1u ||
        records[2].resume != 0u || records[0].code.size() != Vu1TraceRecord::kMemorySize ||
        !records[1].code.empty() || records[2].code.size() != Vu1TraceRecord::kMemorySize ||
        records[0].dataBefore.size() != Vu1TraceRecord::kMemorySize ||
        records[0].dataAfter.size() != Vu1TraceRecord::kMemorySize) {
        std::fprintf(stderr, "self-test: unexpected recorded trace shape\n");
        return false;
    }
    if (records[0].dataAfter == records[0].dataBefore) {
        std::fprintf(stderr, "self-test: synthetic program did not modify VU1 data memory\n");
        return false;
    }
    std::vector<uint8_t> expectedKick(16u, 0u);
    std::memcpy(expectedKick.data(), &kickTag, sizeof(kickTag));
    expectedKick.insert(expectedKick.end(), kickPayload.begin(), kickPayload.end());
    if (records[2].packets.size() != 1u || records[2].packets[0] != expectedKick) {
        std::fprintf(stderr, "self-test: XGKICK packet was not captured by vu1TraceOnPacket "
                             "(got %zu packet(s))\n", records[2].packets.size());
        return false;
    }
    const ReplayStats stats = replayRecords(records, 1, false, false);
    if (stats.mismatches != 0u || stats.resumeMismatches != 0u) {
        std::fprintf(stderr, "self-test: replay mismatches\n");
        return false;
    }

    // Packet serialization roundtrip, independent of the core hook.
    Vu1TraceRecord withPackets = records[0];
    withPackets.packets = {{0x10, 0x21, 0x32, 0x43}, std::vector<uint8_t>(32u, 0xa5u)};
    const std::string packetPath = tracePath + ".packets";
    FILE* out = std::fopen(packetPath.c_str(), "wb");
    if (!out || !writeVu1TraceRecord(out, withPackets) || std::fclose(out) != 0) {
        std::fprintf(stderr, "self-test: cannot write packet roundtrip trace\n");
        return false;
    }
    in = std::fopen(packetPath.c_str(), "rb");
    Vu1TraceRecord readBack;
    const Vu1TraceReadResult packetResult = in ? readVu1TraceRecord(in, readBack)
                                               : Vu1TraceReadResult::Error;
    if (in)
        std::fclose(in);
    if (packetResult != Vu1TraceReadResult::Ok || readBack.packets != withPackets.packets ||
        readBack.stateBefore.pc != withPackets.stateBefore.pc ||
        readBack.stateAfter.cycles != withPackets.stateAfter.cycles ||
        readBack.dataAfter != withPackets.dataAfter) {
        std::fprintf(stderr, "self-test: packet trace roundtrip failed\n");
        return false;
    }
    std::printf("vu1_replay self-test passed: %zu records recorded and replayed\n", records.size());
    return true;
}
} // namespace

int main(int argc, char** argv) {
    std::vector<const char*> args;
    bool ignoreFlags = false;
    bool ignoreCycles = false;
    for (int index = 1; index < argc; ++index) {
        if (std::strcmp(argv[index], "--ignore-flags") == 0)
            ignoreFlags = true;
        else if (std::strcmp(argv[index], "--ignore-cycles") == 0)
            ignoreCycles = true;
        else if (std::strcmp(argv[index], "--help") == 0 || std::strcmp(argv[index], "-h") == 0) {
            std::printf("usage: %s <trace> [repeat] [--ignore-flags] [--ignore-cycles]\n"
                        "       %s --self-test <dir>\n",
                        argv[0], argv[0]);
            return 0;
        } else
            args.push_back(argv[index]);
    }
    if (args.size() >= 2 && std::string_view(args[0]) == "--self-test")
        return selfTest(args[1]) ? 0 : 1;
    if (args.empty()) {
        std::fprintf(stderr, "usage: %s <trace> [repeat] [--ignore-flags] [--ignore-cycles]\n",
                     argv[0]);
        return 2;
    }
    const int repeat = args.size() > 1 ? std::atoi(args[1]) : 1;
    if (repeat < 1) {
        std::fprintf(stderr, "repeat must be >= 1\n");
        return 2;
    }
    FILE* in = std::fopen(args[0], "rb");
    if (!in) {
        std::fprintf(stderr, "cannot open %s\n", args[0]);
        return 2;
    }
    std::vector<Vu1TraceRecord> records;
    for (;;) {
        Vu1TraceRecord record;
        const Vu1TraceReadResult result = readVu1TraceRecord(in, record);
        if (result == Vu1TraceReadResult::EndOfFile)
            break;
        if (result == Vu1TraceReadResult::Error) {
            std::fclose(in);
            std::fprintf(stderr, "%s: malformed or truncated trace record after %zu record(s)\n",
                         args[0], records.size());
            return 2;
        }
        records.push_back(std::move(record));
    }
    std::fclose(in);
    if (records.empty()) {
        std::fprintf(stderr, "%s: no records\n", args[0]);
        return 2;
    }
    const ReplayStats stats = replayRecords(records, repeat, ignoreFlags, ignoreCycles);
    return (stats.mismatches == 0u && stats.resumeMismatches == 0u) ? 0 : 1;
}
