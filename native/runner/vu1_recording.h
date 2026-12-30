#pragma once

// Opt-in VU1 run recorder for native/tools/vu1_replay. Nothing is opened or
// recorded unless DRAKENGARD_VU1_RECORD names an output file:
//
//   DRAKENGARD_VU1_RECORD=<file>      enable recording to <file>
//   DRAKENGARD_VU1_RECORD_AT=<sec>    skip runs until <sec> after recorder init (default 0)
//   DRAKENGARD_VU1_RECORD_COUNT=<n>   number of runs to record (default 4000)
//   DRAKENGARD_VU1_RECORD_PC=<pc>     only record MSCAL runs starting at <pc> (accepts 0x..)
//
// Integration: wrap each VU1 execute()/resume() call:
//
//   drakengard::runVu1Recorded(m_vu1, m_memory, false, startPC, top, itop, 65536, [&] {
//       drakengard::runMtvu(m_memory, [&] {
//           m_vu1.execute(m_memory.getVU1Code(), PS2_VU1_CODE_SIZE,
//                         m_memory.getVU1Data(), PS2_VU1_DATA_SIZE,
//                         m_gs, &m_memory, startPC, top, itop, 65536);
//       });
//   });
//
// and pass true/0 for resume()/MSCNT. PATH1 packets are observed through
// drakengard::vu1TraceOnPacket() in vu1_trace.h; the generated VU core needs
// the one-line hook documented there (in finishXgkick, after the active check
// and before the MTVU producer and submitGifPacket branches). Without the hook,
// records still carry code/state/data/cycles and zero packets.

#include "vu1_trace.h"
#include "runtime/ps2_memory.h"

#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace drakengard
{
    class Vu1Recorder
    {
    public:
        static Vu1Recorder &instance()
        {
            static Vu1Recorder recorder;
            return recorder;
        }

        template <typename Body>
        void run(VU1Interpreter &vu1, PS2Memory &memory, bool resume, uint32_t startPC,
                 uint32_t top, uint32_t itop, uint32_t maxCycles, Body &&body)
        {
            if (!m_out || m_remaining == 0u || m_inRun ||
                (m_onlyPc >= 0 && (resume || startPC != static_cast<uint32_t>(m_onlyPc))) ||
                (m_startAt > 0.0 &&
                 std::chrono::duration<double>(Clock::now() - m_start).count() < m_startAt))
            {
                body();
                return;
            }
            uint8_t *code = memory.getVU1Code();
            uint8_t *data = memory.getVU1Data();
            if (!code || !data)
            {
                std::fprintf(stderr, "[vu1-record] VU1 memory unavailable, skipping run\n");
                body();
                return;
            }

            m_inRun = true;
            struct RunGuard
            {
                bool &flag;
                ~RunGuard() { flag = false; }
            } guard{m_inRun};

            Vu1TraceRecord record;
            record.resume = resume ? 1u : 0u;
            record.startPC = startPC;
            record.top = top;
            record.itop = itop;
            record.maxCycles = maxCycles;
            const uint64_t generation = memory.getVU1CodeGeneration();
            if (!m_wroteCode || generation != m_codeGeneration)
            {
                record.code.assign(code, code + Vu1TraceRecord::kMemorySize);
                m_codeGeneration = generation;
                m_wroteCode = true;
            }
            record.stateBefore = vu1.state();
            record.dataBefore.assign(data, data + Vu1TraceRecord::kMemorySize);

            Vu1TracePacketSink sink;
            {
                Vu1TracePacketSinkScope packetScope(sink);
                body();
            }
            if (sink.dropped != 0u)
                std::fprintf(stderr, "[vu1-record] dropped %zu PATH1 packet(s) (limit %u packets / %u bytes)\n",
                             sink.dropped, Vu1TraceRecord::kMaxPackets, Vu1TraceRecord::kMaxPacketBytes);
            record.packets = std::move(sink.packets);
            record.stateAfter = vu1.state();
            record.dataAfter.assign(data, data + Vu1TraceRecord::kMemorySize);

            if (!writeVu1TraceRecord(m_out, record) || std::fflush(m_out) != 0)
            {
                std::fprintf(stderr, "[vu1-record] write failed, closing recording\n");
                finish(false);
                return;
            }
            ++m_written;
            if (--m_remaining == 0u)
                finish(true);
        }

    private:
        using Clock = std::chrono::steady_clock;

        Vu1Recorder()
        {
            m_start = Clock::now();
            const char *path = std::getenv("DRAKENGARD_VU1_RECORD");
            if (!path || !*path)
                return;
            if (const char *text = std::getenv("DRAKENGARD_VU1_RECORD_AT"))
            {
                if (!makeDouble(text, true, m_startAt))
                {
                    std::fprintf(stderr, "[vu1-record] invalid DRAKENGARD_VU1_RECORD_AT=%s\n", text);
                    return;
                }
            }
            if (const char *text = std::getenv("DRAKENGARD_VU1_RECORD_COUNT"))
            {
                if (!makeUnsigned(text, 10, m_remaining) || m_remaining == 0u)
                {
                    std::fprintf(stderr, "[vu1-record] invalid DRAKENGARD_VU1_RECORD_COUNT=%s\n", text);
                    return;
                }
            }
            if (const char *text = std::getenv("DRAKENGARD_VU1_RECORD_PC"))
            {
                uint32_t pc = 0;
                if (!makeUnsigned(text, 0, pc))
                {
                    std::fprintf(stderr, "[vu1-record] invalid DRAKENGARD_VU1_RECORD_PC=%s\n", text);
                    return;
                }
                m_onlyPc = static_cast<int64_t>(pc);
            }
            m_out = std::fopen(path, "wb");
            if (!m_out)
            {
                std::fprintf(stderr, "[vu1-record] cannot open %s for writing\n", path);
                return;
            }
            std::fprintf(stderr, "[vu1-record] writing up to %u run(s) to %s\n", m_remaining, path);
        }

        ~Vu1Recorder()
        {
            if (m_out)
                std::fclose(m_out);
        }

        Vu1Recorder(const Vu1Recorder &) = delete;
        Vu1Recorder &operator=(const Vu1Recorder &) = delete;

        static bool makeDouble(const char *text, bool allowZero, double &out)
        {
            if (!text || !*text)
                return false;
            char *end = nullptr;
            const double value = std::strtod(text, &end);
            while (end && (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n'))
                ++end;
            if (end == text || !end || *end != '\0' || !std::isfinite(value) ||
                (allowZero ? value < 0.0 : value <= 0.0))
                return false;
            out = value;
            return true;
        }

        static bool makeUnsigned(const char *text, int base, uint32_t &out)
        {
            if (!text || !*text)
                return false;
            char *end = nullptr;
            errno = 0;
            const unsigned long long value = std::strtoull(text, &end, base);
            while (end && (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n'))
                ++end;
            if (end == text || !end || *end != '\0' || errno == ERANGE || value > 0xFFFFFFFFull)
                return false;
            out = static_cast<uint32_t>(value);
            return true;
        }

        void finish(bool complete)
        {
            if (!m_out)
                return;
            FILE *file = m_out;
            m_out = nullptr;
            if (std::fclose(file) != 0)
                std::fprintf(stderr, "[vu1-record] close failed\n");
            else if (complete)
                std::fprintf(stderr, "[vu1-record] done: wrote %llu run(s)\n",
                             static_cast<unsigned long long>(m_written));
        }

        FILE *m_out = nullptr;
        Clock::time_point m_start{};
        double m_startAt = 0.0;
        uint32_t m_remaining = 4000u;
        uint64_t m_written = 0u;
        int64_t m_onlyPc = -1;
        uint64_t m_codeGeneration = 0u;
        bool m_wroteCode = false;
        bool m_inRun = false;
    };

    template <typename Body>
    void runVu1Recorded(VU1Interpreter &vu1, PS2Memory &memory, bool resume, uint32_t startPC,
                        uint32_t top, uint32_t itop, uint32_t maxCycles, Body &&body)
    {
        Vu1Recorder::instance().run(vu1, memory, resume, startPC, top, itop, maxCycles,
                                    std::forward<Body>(body));
    }
} // namespace drakengard
