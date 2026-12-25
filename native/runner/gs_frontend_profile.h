#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <mutex>

namespace drakengard
{

inline bool gsFeProfileEnabled()
{
    static const bool enabled = [] {
        const char* value = std::getenv("DRAKENGARD_GS_FE_PROFILE");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    return enabled;
}

enum class GsFeCat : unsigned
{
    ArbiterSubmit,
    GifProcess,
    ProcessGif,
    VertexKick,
    BuildBatch,
    BackendSubmit,
    DebugRecord,
    GpuDraw,
    ClutLookup,
    ProcessLock,
    WritePacked,
    WriteUnlocked,
    Count
};

inline std::uint64_t ns[static_cast<unsigned>(GsFeCat::Count)]{};
inline std::uint64_t calls[static_cast<unsigned>(GsFeCat::Count)]{};
inline std::array<std::uint64_t, 16> packedDesc{};
inline std::array<std::uint64_t, 256> unlockedReg{};
inline std::uint64_t palettedCmds = 0;
inline std::uint64_t draws = 0;
inline std::chrono::steady_clock::time_point intervalStart{};
inline std::recursive_mutex profileMutex;

inline void maybeReport()
{
    if (!gsFeProfileEnabled())
        return;
    std::lock_guard<std::recursive_mutex> lock(profileMutex);
    const auto now = std::chrono::steady_clock::now();
    if (intervalStart == std::chrono::steady_clock::time_point{})
    {
        intervalStart = now;
        return;
    }
    if (now - intervalStart < std::chrono::seconds(1))
        return;

    const auto ms = [](GsFeCat cat) {
        return static_cast<double>(ns[static_cast<unsigned>(cat)]) / 1e6;
    };
    const auto callCount = [](GsFeCat cat) {
        return calls[static_cast<unsigned>(cat)];
    };
    const auto printTop = [](const auto& counters) {
        auto remaining = counters;
        std::cerr << '[';
        bool first = true;
        for (unsigned rank = 0; rank < 6; ++rank)
        {
            std::size_t best = remaining.size();
            for (std::size_t i = 0; i < remaining.size(); ++i)
                if (remaining[i] > 0 && (best == remaining.size() || remaining[i] > remaining[best]))
                    best = i;
            if (best == remaining.size())
                break;
            if (!first)
                std::cerr << ',';
            std::cerr << best << ':' << remaining[best];
            remaining[best] = 0;
            first = false;
        }
        std::cerr << ']';
    };
    std::cerr << "[gs-fe-time]"
              << " arbiterSubmit_ms=" << ms(GsFeCat::ArbiterSubmit) << " calls=" << callCount(GsFeCat::ArbiterSubmit)
              << " gifProcess_ms=" << ms(GsFeCat::GifProcess) << " calls=" << callCount(GsFeCat::GifProcess)
              << " processGif_ms=" << ms(GsFeCat::ProcessGif) << " calls=" << callCount(GsFeCat::ProcessGif)
              << " vertexKick_ms=" << ms(GsFeCat::VertexKick) << " calls=" << callCount(GsFeCat::VertexKick)
              << " buildBatch_ms=" << ms(GsFeCat::BuildBatch) << " calls=" << callCount(GsFeCat::BuildBatch)
              << " backendSubmit_ms=" << ms(GsFeCat::BackendSubmit) << " calls=" << callCount(GsFeCat::BackendSubmit)
              << " debugRecord_ms=" << ms(GsFeCat::DebugRecord) << " calls=" << callCount(GsFeCat::DebugRecord)
              << " gpuDraw_ms=" << ms(GsFeCat::GpuDraw) << " calls=" << callCount(GsFeCat::GpuDraw)
              << " clutLookup_ms=" << ms(GsFeCat::ClutLookup) << " calls=" << callCount(GsFeCat::ClutLookup)
              << " processLock_ms=" << ms(GsFeCat::ProcessLock) << " calls=" << callCount(GsFeCat::ProcessLock)
              << " writePacked_ms=" << ms(GsFeCat::WritePacked) << " calls=" << callCount(GsFeCat::WritePacked)
              << " writeUnlocked_ms=" << ms(GsFeCat::WriteUnlocked) << " calls=" << callCount(GsFeCat::WriteUnlocked)
              << " packedTop=";
    printTop(packedDesc);
    std::cerr << " unlockedTop=";
    printTop(unlockedReg);
    std::cerr << " draws=" << draws << " palettedCmds=" << palettedCmds << '\n';

    for (unsigned i = 0; i < static_cast<unsigned>(GsFeCat::Count); ++i)
    {
        ns[i] = 0;
        calls[i] = 0;
    }
    packedDesc.fill(0);
    unlockedReg.fill(0);
    draws = 0;
    palettedCmds = 0;
    intervalStart = now;
}

class GsFeTimeScope
{
public:
    explicit GsFeTimeScope(GsFeCat cat) : m_cat(cat), m_enabled(gsFeProfileEnabled())
    {
        if (m_enabled)
            m_start = std::chrono::steady_clock::now();
    }

    ~GsFeTimeScope()
    {
        if (!m_enabled)
            return;
        const auto end = std::chrono::steady_clock::now();
        std::lock_guard<std::recursive_mutex> lock(profileMutex);
        if (intervalStart == std::chrono::steady_clock::time_point{})
            intervalStart = m_start;
        const auto elapsed = end - m_start;
        const auto index = static_cast<unsigned>(m_cat);
        ns[index] += static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
        ++calls[index];
        maybeReport();
    }

private:
    GsFeCat m_cat;
    bool m_enabled;
    std::chrono::steady_clock::time_point m_start{};
};

inline void GsFeNotePalettedCmd()
{
    if (!gsFeProfileEnabled())
        return;
    std::lock_guard<std::recursive_mutex> lock(profileMutex);
    ++palettedCmds;
}

inline void GsFeNoteDraw()
{
    if (!gsFeProfileEnabled())
        return;
    std::lock_guard<std::recursive_mutex> lock(profileMutex);
    ++draws;
}

inline void GsFeNotePacked(std::uint8_t regDesc)
{
    if (!gsFeProfileEnabled() || regDesc >= packedDesc.size())
        return;
    std::lock_guard<std::recursive_mutex> lock(profileMutex);
    ++packedDesc[regDesc];
}

inline void GsFeNoteUnlocked(std::uint8_t regAddr)
{
    if (!gsFeProfileEnabled())
        return;
    std::lock_guard<std::recursive_mutex> lock(profileMutex);
    ++unlockedReg[regAddr];
}

} // namespace drakengard
