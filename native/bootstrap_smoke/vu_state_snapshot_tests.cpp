#include "runtime/ps2_vu1.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/ps2_memory.h"
#include <array>
#include <bit>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <vector>

namespace {
void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(2);
    }
}
std::vector<std::vector<uint8_t>> packets;
}
GS::GS() = default;
void GS::processGIFPacket(const uint8_t* data, uint32_t size) {
    packets.emplace_back(data, data + size);
}
void PS2Memory::submitGifPacket(GifPathId, const uint8_t*, uint32_t, bool, bool) {
    std::abort();
}
namespace {
void word(std::ostream& out, uint64_t value, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) out.put(static_cast<char>(value >> (8 * i)));
}
void snapshot(std::ostream& out, const VU1State& s,
              const std::array<uint8_t, 16384>& memory) {
    auto u32 = [&](uint32_t x) { word(out, x, 4); };
    auto f32 = [&](float x) { u32(std::bit_cast<uint32_t>(x)); };
    for (const auto& reg : s.vf) for (float lane : reg) f32(lane);
    for (int32_t reg : s.vi) u32(static_cast<uint32_t>(reg));
    for (float lane : s.acc) f32(lane);
    f32(s.q); f32(s.p); f32(s.i);
    u32(s.r); u32(s.pc); u32(s.mac); u32(s.clip); u32(s.status);
    word(out, s.cycles, 8);
    word(out, s.ebit, 1); word(out, s.haltAfterDelaySlot, 1);
    word(out, s.dBitEnabled, 1); word(out, s.tBitEnabled, 1);
    word(out, s.stoppedByD, 1); word(out, s.stoppedByT, 1);
    u32(s.top); u32(s.itop); word(out, s.branchPending, 1);
    u32(s.branchTarget); u32(s.branchDelay);
    out.write(reinterpret_cast<const char*>(memory.data()), memory.size());
    u32(static_cast<uint32_t>(packets.size()));
    for (const auto& packet : packets) {
        u32(static_cast<uint32_t>(packet.size()));
        out.write(reinterpret_cast<const char*>(packet.data()), packet.size());
    }
}
struct KickResult { uint64_t cycles; std::vector<std::vector<uint8_t>> packets; };
KickResult runImageKick(uint64_t tag, bool split) {
    constexpr uint32_t nop = 0x000002ffu, lowerNop = 0x8000033cu;
    std::array<uint32_t, 14> program{
        0x800016fcu, nop, // XGKICK VI2
        lowerNop, nop, lowerNop, nop, lowerNop, nop, lowerNop, nop,
        lowerNop, nop | 0x40000000u, lowerNop, nop
    };
    std::array<uint8_t, 16384> memory{};
    std::memcpy(memory.data() + 1600, &tag, sizeof(tag));
    const std::array<uint8_t, 16> payload{
        0x10,0x21,0x32,0x43,0x54,0x65,0x76,0x87,
        0x98,0xa9,0xba,0xcb,0xdc,0xed,0xfe,0x0f
    };
    std::memcpy(memory.data() + 1616, payload.data(), payload.size());
    VU1Interpreter vu(VU1Interpreter::Unit::VU1);
    GS gs;
    vu.state().vi[2] = 100;
    packets.clear();
    vu.execute(reinterpret_cast<uint8_t*>(program.data()), sizeof(program), memory.data(),
               memory.size(), gs, nullptr, 0, 0, 0, split ? 1 : 40);
    if (split)
        vu.resume(reinterpret_cast<uint8_t*>(program.data()), sizeof(program), memory.data(),
                  memory.size(), gs, nullptr, 0, 0, 39);
    return {vu.state().cycles, packets};
}
}
int main(int argc, char** argv) {
    if (argc != 2) { std::cerr << "Provide snapshot output path\n"; return 1; }
    std::ofstream out(argv[1], std::ios::binary);
    if (!out) return 1;
    const auto image = runImageKick(0x1800000000008001ull, false);
    const auto image2 = runImageKick(0x1c00000000008001ull, false);
    const auto image2Split = runImageKick(0x1c00000000008001ull, true);
    const std::vector<uint8_t> expectedImage2{
        0x01,0x80,0x00,0x00,0x00,0x00,0x00,0x1c,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x10,0x21,0x32,0x43,0x54,0x65,0x76,0x87,
        0x98,0xa9,0xba,0xcb,0xdc,0xed,0xfe,0x0f
    };
    require(image.packets.size() == 1, "FLG=2 reference XGKICK did not submit one packet");
    require(image2.packets.size() == 1, "IMAGE2 XGKICK did not submit one EOP packet");
    require(image2.packets[0] == expectedImage2,
            "IMAGE2 XGKICK packet bytes differ from the synthetic input");
    require(image.cycles == image2.cycles && image2.cycles == image2Split.cycles &&
            image2.packets == image2Split.packets,
            "IMAGE2 XGKICK timing changed or split transfer diverged from whole transfer");
    constexpr uint32_t nop = 0x000002ffu, lowerNop = 0x8000033cu;
    // Integer dependencies, masked vector writes, stores, and a one-tag PATH1 kick.
    const std::array<uint32_t, 26> program{
        0x10010002u, nop,
        0x090f0800u, nop,
        0x0bef0801u, nop,
        lowerNop, 0x01e21068u,
        lowerNop, 0x01031868u,
        0x03e00800u, nop,
        0x800016fcu, nop, // XGKICK VI2
        lowerNop, nop, lowerNop, nop, lowerNop, nop, lowerNop, nop,
        lowerNop, nop | 0x40000000u,
        lowerNop, nop // E-bit delay slot
    };
    auto code = program;
    auto* codeBytes = reinterpret_cast<uint8_t*>(code.data());
    for (unsigned budget = 1; budget <= 40; ++budget) {
        auto vu = std::make_unique<VU1Interpreter>(VU1Interpreter::Unit::VU1);
        auto gs = std::make_unique<GS>();
        std::array<uint8_t, 16384> memory{};
        // GIF tag EOP, NLOOP=0. Integer load input at qword 2.
        memory[1601] = 0x80;
        memory[32] = 0xbc; memory[33] = 0x8a;
        for (unsigned i = 0; i < 4; ++i) {
            vu->state().vf[2][i] = float(i + 2);
            vu->state().vf[3][i] = float(i + 7);
        }
        vu->state().vi[2] = 100;
        packets.clear();
        vu->execute(codeBytes, sizeof(code), memory.data(), memory.size(), *gs, nullptr, 0, 7, 9, budget);
        word(out, budget, 4);
        snapshot(out, vu->state(), memory);
        if (budget == 40) {
            const auto& s = vu->state();
            require(s.cycles < budget && !s.ebit && !s.haltAfterDelaySlot &&
                    !s.stoppedByD && !s.stoppedByT, "VU did not finish normally before timeout");
            require(s.vi[0] == 0 && s.vi[1] == 2 && s.vi[2] == 100 &&
                    s.vi[15] == static_cast<int16_t>(0x8abc), "Unexpected integer registers");
            const std::array<float, 4> expected{14, 6, 8, 10};
            for (unsigned lane = 0; lane < 4; ++lane)
                require(s.vf[1][lane] == expected[lane], "Unexpected VF1");
            require(s.mac == 0 && (s.status & 0xfu) == 0, "Unexpected arithmetic flags");
            const auto expectedBytes = std::bit_cast<std::array<uint8_t, 16>>(expected);
            for (unsigned i = 0; i < 16; ++i) {
                require(memory[i] == expectedBytes[i], "Unexpected vector store");
                const uint8_t integerByte = (i % 4 == 0) ? 0xbc : (i % 4 == 1) ? 0x8a : 0;
                require(memory[48 + i] == integerByte, "Unexpected integer store");
            }
            std::vector<uint8_t> tag(16, 0);
            tag[1] = 0x80;
            require(packets.size() == 1 && packets[0] == tag, "Unexpected XGKICK packet");
        }
    }
    // Exercise every control-bit combination at a NOP paired with an integer
    // operation, including immediate, halt and split-budget paths.
    for (auto unit : {VU1Interpreter::Unit::VU0, VU1Interpreter::Unit::VU1}) {
        for (unsigned flags = 0; flags < 32; ++flags) {
            for (unsigned budget : {1u, 2u, 5u, 32u}) {
                auto vu = std::make_unique<VU1Interpreter>(unit);
                auto gs = std::make_unique<GS>();
                auto variant = program;
                variant[1] = nop | (flags << 27);
                variant[3] = 0x01e212feu; // Special 0x2e, adjacent to the NOP encoding.
                variant[5] = nop | (7u << 11) | (13u << 16) | (0xau << 21);
                vu->state().dBitEnabled = true;
                vu->state().tBitEnabled = true;
                vu->state().vi[2] = 100;
                std::array<uint8_t, 16384> memory{};
                memory[1601] = 0x80;
                packets.clear();
                auto* bytes = reinterpret_cast<uint8_t*>(variant.data());
                vu->execute(bytes, sizeof(variant), memory.data(), memory.size(), *gs, nullptr, 0, 7, 9, budget);
                snapshot(out, vu->state(), memory);
                vu->resume(bytes, sizeof(variant), memory.data(), memory.size(), *gs, nullptr, 7, 9, 8);
                snapshot(out, vu->state(), memory);
            }
        }
    }
    out.close();
    return out ? 0 : 1;
}
