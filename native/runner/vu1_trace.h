#pragma once

// Fixed binary format for recorded VU1 microprogram runs, replayed by
// native/tools/vu1_replay. Each record has the following little-endian layout
// (all integers unsigned 32-bit unless noted; floats are IEEE-754 bit patterns):
//
//   magic          u32   0x44563156 ("V1VD" bytes in a file; distinct from upstream VU1R)
//   resume         u32   0 = MSCAL execute(), 1 = MSCNT resume()
//   startPC        u32
//   top            u32
//   itop           u32
//   maxCycles      u32
//   hasCode        u32   0 or 1
//   [code]         16384 bytes, present when hasCode != 0 (full VU1 code memory,
//                        emitted when memory.getVU1CodeGeneration() changed)
//   stateBefore    655 bytes VU1State snapshot (layout below)
//   dataBefore     16384 bytes VU1 data memory
//   stateAfter     655 bytes VU1State snapshot
//   dataAfter      16384 bytes VU1 data memory
//   packetCount    u32
//   packets        packetCount * (u32 size + size bytes), PATH1 packet bytes as
//                  completed by XGKICK (see drakengard::vu1TraceOnPacket)
//
// VU1State snapshot (655 bytes):
//   vf[32][4]      128 * f32
//   vi[16]          16 * s32
//   acc[4]           4 * f32
//   q, p, i          3 * f32
//   r, pc, mac, clip, status   5 * u32
//   cycles           u64
//   ebit, haltAfterDelaySlot, dBitEnabled, tBitEnabled, stoppedByD, stoppedByT
//                    6 * u8 (0 or 1)
//   top, itop        2 * u32
//   branchPending    u8 (0 or 1)
//   branchTarget    u32
//   branchDelay     u32
//
// Packet observer hook: this file defines drakengard::vu1TraceOnPacket(), a
// thread-safe no-op unless a recorder installs a sink. To capture PATH1 packets
// in the production runner, the generated VU core must call it from
// VU1Interpreter::finishXgkick() after the active check and before the MTVU
// producer / submitGifPacket branches. That is a one-line call
//   drakengard::vu1TraceOnPacket(m_xgkick.packet.data(), m_xgkick.totalBytes);
// plus including this header from the prepared core (see vu1_recording.h).
// Without that hook, recorded runs contain zero packets; the replay tool
// still verifies state, data memory and cycle counts, and reports packet
// differences if the replayed run produced any.

#include "runtime/ps2_vu1.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

struct Vu1TraceRecord
{
    static constexpr uint32_t kMagic = 0x44563156u;
    static constexpr uint32_t kMemorySize = 16u * 1024u;
    static constexpr uint32_t kStateBytes = 655u;
    static constexpr uint32_t kMaxPackets = 1024u;
    static constexpr uint32_t kMaxPacketBytes = 65536u;

    uint32_t resume = 0;
    uint32_t startPC = 0;
    uint32_t top = 0;
    uint32_t itop = 0;
    uint32_t maxCycles = 0;
    std::vector<uint8_t> code;
    VU1State stateBefore{};
    std::vector<uint8_t> dataBefore;
    VU1State stateAfter{};
    std::vector<uint8_t> dataAfter;
    std::vector<std::vector<uint8_t>> packets;
};

enum class Vu1TraceReadResult
{
    Ok,
    EndOfFile,
    Error
};

namespace drakengard
{
    struct Vu1TracePacketSink
    {
        std::vector<std::vector<uint8_t>> packets;
        size_t maxPackets = Vu1TraceRecord::kMaxPackets;
        size_t maxPacketBytes = Vu1TraceRecord::kMaxPacketBytes;
        size_t dropped = 0;
    };

    inline std::mutex &vu1TracePacketMutex() noexcept
    {
        static std::mutex mutex;
        return mutex;
    }

    inline Vu1TracePacketSink *&vu1TraceActiveSink() noexcept
    {
        static Vu1TracePacketSink *sink = nullptr;
        return sink;
    }

    // Thread-safe; safe to call from the MTVU worker thread. No-op when no
    // recorder is active. Never throws.
    inline void vu1TraceOnPacket(const uint8_t *data, uint32_t size) noexcept
    {
        if (!data || size == 0u)
            return;
        std::lock_guard<std::mutex> lock(vu1TracePacketMutex());
        Vu1TracePacketSink *sink = vu1TraceActiveSink();
        if (!sink)
            return;
        if (size > sink->maxPacketBytes || sink->packets.size() >= sink->maxPackets)
        {
            ++sink->dropped;
            return;
        }
        try
        {
            sink->packets.emplace_back(data, data + size);
        }
        catch (...)
        {
            ++sink->dropped;
        }
    }

    class Vu1TracePacketSinkScope
    {
        Vu1TracePacketSink *previous = nullptr;

    public:
        explicit Vu1TracePacketSinkScope(Vu1TracePacketSink &sink) noexcept
        {
            std::lock_guard<std::mutex> lock(vu1TracePacketMutex());
            previous = vu1TraceActiveSink();
            vu1TraceActiveSink() = &sink;
        }
        ~Vu1TracePacketSinkScope()
        {
            std::lock_guard<std::mutex> lock(vu1TracePacketMutex());
            vu1TraceActiveSink() = previous;
        }
        Vu1TracePacketSinkScope(const Vu1TracePacketSinkScope &) = delete;
        Vu1TracePacketSinkScope &operator=(const Vu1TracePacketSinkScope &) = delete;
    };
} // namespace drakengard

namespace vu1_trace_detail
{
    inline void putU32(std::vector<uint8_t> &out, uint32_t value)
    {
        out.push_back(static_cast<uint8_t>(value));
        out.push_back(static_cast<uint8_t>(value >> 8));
        out.push_back(static_cast<uint8_t>(value >> 16));
        out.push_back(static_cast<uint8_t>(value >> 24));
    }

    inline void putU64(std::vector<uint8_t> &out, uint64_t value)
    {
        putU32(out, static_cast<uint32_t>(value));
        putU32(out, static_cast<uint32_t>(value >> 32));
    }

    inline void putF32(std::vector<uint8_t> &out, float value)
    {
        uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        putU32(out, bits);
    }

    inline void serializeState(std::vector<uint8_t> &out, const VU1State &state)
    {
        const size_t start = out.size();
        for (const auto &reg : state.vf)
            for (float lane : reg)
                putF32(out, lane);
        for (int32_t reg : state.vi)
            putU32(out, static_cast<uint32_t>(reg));
        for (float lane : state.acc)
            putF32(out, lane);
        putF32(out, state.q);
        putF32(out, state.p);
        putF32(out, state.i);
        putU32(out, state.r);
        putU32(out, state.pc);
        putU32(out, state.mac);
        putU32(out, state.clip);
        putU32(out, state.status);
        putU64(out, state.cycles);
        out.push_back(state.ebit ? 1u : 0u);
        out.push_back(state.haltAfterDelaySlot ? 1u : 0u);
        out.push_back(state.dBitEnabled ? 1u : 0u);
        out.push_back(state.tBitEnabled ? 1u : 0u);
        out.push_back(state.stoppedByD ? 1u : 0u);
        out.push_back(state.stoppedByT ? 1u : 0u);
        putU32(out, state.top);
        putU32(out, state.itop);
        out.push_back(state.branchPending ? 1u : 0u);
        putU32(out, state.branchTarget);
        putU32(out, state.branchDelay);
        if (out.size() - start != Vu1TraceRecord::kStateBytes)
            std::abort();
    }

    inline bool readBytes(FILE *in, void *data, size_t size)
    {
        return size == 0u || std::fread(data, 1, size, in) == size;
    }

    inline bool readU32(FILE *in, uint32_t &value)
    {
        uint8_t bytes[4];
        if (!readBytes(in, bytes, 4))
            return false;
        value = static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8) |
                (static_cast<uint32_t>(bytes[2]) << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
        return true;
    }

    inline bool readU64(FILE *in, uint64_t &value)
    {
        uint32_t low = 0, high = 0;
        if (!readU32(in, low) || !readU32(in, high))
            return false;
        value = static_cast<uint64_t>(low) | (static_cast<uint64_t>(high) << 32);
        return true;
    }

    inline bool readF32(FILE *in, float &value)
    {
        uint32_t bits = 0;
        if (!readU32(in, bits))
            return false;
        std::memcpy(&value, &bits, sizeof(value));
        return true;
    }

    inline bool deserializeState(FILE *in, VU1State &state)
    {
        for (auto &reg : state.vf)
            for (float &lane : reg)
                if (!readF32(in, lane))
                    return false;
        for (int32_t &reg : state.vi)
        {
            uint32_t value = 0;
            if (!readU32(in, value))
                return false;
            reg = static_cast<int32_t>(value);
        }
        for (float &lane : state.acc)
            if (!readF32(in, lane))
                return false;
        if (!readF32(in, state.q) || !readF32(in, state.p) || !readF32(in, state.i))
            return false;
        if (!readU32(in, state.r) || !readU32(in, state.pc) || !readU32(in, state.mac) ||
            !readU32(in, state.clip) || !readU32(in, state.status))
            return false;
        if (!readU64(in, state.cycles))
            return false;
        uint8_t flags[6]{};
        if (!readBytes(in, flags, sizeof(flags)))
            return false;
        state.ebit = flags[0] != 0u;
        state.haltAfterDelaySlot = flags[1] != 0u;
        state.dBitEnabled = flags[2] != 0u;
        state.tBitEnabled = flags[3] != 0u;
        state.stoppedByD = flags[4] != 0u;
        state.stoppedByT = flags[5] != 0u;
        if (!readU32(in, state.top) || !readU32(in, state.itop))
            return false;
        uint8_t branchPending = 0;
        if (!readBytes(in, &branchPending, 1) || !readU32(in, state.branchTarget) ||
            !readU32(in, state.branchDelay))
            return false;
        state.branchPending = branchPending != 0u;
        return true;
    }
} // namespace vu1_trace_detail

inline bool writeVu1TraceRecord(FILE *out, const Vu1TraceRecord &record)
{
    if (!out || (!record.code.empty() && record.code.size() != Vu1TraceRecord::kMemorySize) ||
        record.dataBefore.size() != Vu1TraceRecord::kMemorySize ||
        record.dataAfter.size() != Vu1TraceRecord::kMemorySize ||
        record.packets.size() > Vu1TraceRecord::kMaxPackets)
        return false;
    for (const auto &packet : record.packets)
        if (packet.size() > Vu1TraceRecord::kMaxPacketBytes)
            return false;

    std::vector<uint8_t> bytes;
    bytes.reserve(4096u);
    vu1_trace_detail::putU32(bytes, Vu1TraceRecord::kMagic);
    vu1_trace_detail::putU32(bytes, record.resume);
    vu1_trace_detail::putU32(bytes, record.startPC);
    vu1_trace_detail::putU32(bytes, record.top);
    vu1_trace_detail::putU32(bytes, record.itop);
    vu1_trace_detail::putU32(bytes, record.maxCycles);
    vu1_trace_detail::putU32(bytes, record.code.empty() ? 0u : 1u);
    auto flushBytes = [&]() -> bool
    {
        if (bytes.empty())
            return true;
        const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), out) == bytes.size();
        bytes.clear();
        return ok;
    };
    if (!flushBytes())
        return false;
    if (!record.code.empty() && std::fwrite(record.code.data(), 1, record.code.size(), out) != record.code.size())
        return false;

    vu1_trace_detail::serializeState(bytes, record.stateBefore);
    if (!flushBytes() || std::fwrite(record.dataBefore.data(), 1, record.dataBefore.size(), out) != record.dataBefore.size())
        return false;
    vu1_trace_detail::serializeState(bytes, record.stateAfter);
    if (!flushBytes() || std::fwrite(record.dataAfter.data(), 1, record.dataAfter.size(), out) != record.dataAfter.size())
        return false;
    vu1_trace_detail::putU32(bytes, static_cast<uint32_t>(record.packets.size()));
    for (const auto &packet : record.packets)
    {
        vu1_trace_detail::putU32(bytes, static_cast<uint32_t>(packet.size()));
        if (!flushBytes())
            return false;
        if (!packet.empty() && std::fwrite(packet.data(), 1, packet.size(), out) != packet.size())
            return false;
    }
    return flushBytes();
}

inline Vu1TraceReadResult readVu1TraceRecord(FILE *in, Vu1TraceRecord &record)
{
    if (!in)
        return Vu1TraceReadResult::Error;
    const int first = std::fgetc(in);
    if (first == EOF)
        return (std::feof(in) && !std::ferror(in)) ? Vu1TraceReadResult::EndOfFile : Vu1TraceReadResult::Error;
    std::ungetc(first, in);
    uint32_t magic = 0, hasCode = 0, packetCount = 0;
    if (!vu1_trace_detail::readU32(in, magic) || magic != Vu1TraceRecord::kMagic)
        return Vu1TraceReadResult::Error;
    record = Vu1TraceRecord{};
    if (!vu1_trace_detail::readU32(in, record.resume) ||
        !vu1_trace_detail::readU32(in, record.startPC) ||
        !vu1_trace_detail::readU32(in, record.top) ||
        !vu1_trace_detail::readU32(in, record.itop) ||
        !vu1_trace_detail::readU32(in, record.maxCycles) ||
        !vu1_trace_detail::readU32(in, hasCode) || hasCode > 1u)
        return Vu1TraceReadResult::Error;
    if (hasCode != 0u)
    {
        record.code.resize(Vu1TraceRecord::kMemorySize);
        if (!vu1_trace_detail::readBytes(in, record.code.data(), record.code.size()))
            return Vu1TraceReadResult::Error;
    }
    if (!vu1_trace_detail::deserializeState(in, record.stateBefore))
        return Vu1TraceReadResult::Error;
    record.dataBefore.resize(Vu1TraceRecord::kMemorySize);
    if (!vu1_trace_detail::readBytes(in, record.dataBefore.data(), record.dataBefore.size()))
        return Vu1TraceReadResult::Error;
    if (!vu1_trace_detail::deserializeState(in, record.stateAfter))
        return Vu1TraceReadResult::Error;
    record.dataAfter.resize(Vu1TraceRecord::kMemorySize);
    if (!vu1_trace_detail::readBytes(in, record.dataAfter.data(), record.dataAfter.size()))
        return Vu1TraceReadResult::Error;
    if (!vu1_trace_detail::readU32(in, packetCount) || packetCount > Vu1TraceRecord::kMaxPackets)
        return Vu1TraceReadResult::Error;
    record.packets.resize(packetCount);
    for (auto &packet : record.packets)
    {
        uint32_t size = 0;
        if (!vu1_trace_detail::readU32(in, size) || size > Vu1TraceRecord::kMaxPacketBytes)
            return Vu1TraceReadResult::Error;
        packet.resize(size);
        if (!vu1_trace_detail::readBytes(in, packet.data(), packet.size()))
            return Vu1TraceReadResult::Error;
    }
    return Vu1TraceReadResult::Ok;
}
