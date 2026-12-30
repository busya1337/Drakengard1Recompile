#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace drakengard {

struct Vif1ProfileCounters {
    uint64_t cmds{}, nop{}, stcycl{}, stmask{}, strow{}, stcol{}, mpg{}, mscal{}, mscnt{};
    uint64_t direct{}, directhl{}, directQw{}, unpack{}, unpackVectors{}, masked{}, other{};
    uint64_t path2Chunks{}, path2Qw{};
    std::array<std::array<uint64_t, 4>, 4> format{}, formatVectors{};
};

inline bool vif1ProfileEnabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("DRAKENGARD_VIF1_PROFILE");
        return value && std::strcmp(value, "1") == 0;
    }();
    return enabled;
}

inline Vif1ProfileCounters& vif1ProfileCounters() {
    static Vif1ProfileCounters counters;
    return counters;
}

inline void maybePrintVif1Profile() {
    using Clock = std::chrono::steady_clock;
    static auto lastReport = Clock::now();
    const auto now = Clock::now();
    if (now - lastReport < std::chrono::seconds(1))
        return;

    const auto& c = vif1ProfileCounters();
    std::cerr << "[vif1-unpack-profile] cmds=" << c.cmds
              << " nop=" << c.nop << " stcycl=" << c.stcycl << " stmask=" << c.stmask
              << " strow=" << c.strow << " stcol=" << c.stcol << " mpg=" << c.mpg
              << " mscal=" << c.mscal << " mscnt=" << c.mscnt
              << " direct=" << c.direct << " directhl=" << c.directhl << " directQw=" << c.directQw
              << " unpack=" << c.unpack << " vectors=" << c.unpackVectors << " masked=" << c.masked
              << " other=" << c.other;
    for (unsigned vl = 0; vl < 4; ++vl) {
        for (unsigned vn = 0; vn < 4; ++vn) {
            std::cerr << " fmt" << vl << vn << '=' << c.format[vl][vn]
                      << " fmtVectors" << vl << vn << '=' << c.formatVectors[vl][vn];
        }
    }
    std::cerr << " path2Chunks=" << c.path2Chunks << " path2Qw=" << c.path2Qw << '\n';
    vif1ProfileCounters() = {};
    lastReport = now;
}

inline void observeVif1Profile(uint32_t cmd) {
    if (!vif1ProfileEnabled())
        return;

    auto& c = vif1ProfileCounters();
    ++c.cmds;
    const uint32_t opcode = (cmd >> 24) & 0x7Fu;
    switch (opcode) {
    case 0x00: ++c.nop; break;
    case 0x01: ++c.stcycl; break;
    case 0x20: ++c.stmask; break;
    case 0x30: ++c.strow; break;
    case 0x31: ++c.stcol; break;
    case 0x4A: ++c.mpg; break;
    case 0x14:
    case 0x15: ++c.mscal; break;
    case 0x17: ++c.mscnt; break;
    case 0x50:
        ++c.direct;
        c.directQw += (cmd & 0xFFFFu) ? (cmd & 0xFFFFu) : 65536u;
        break;
    case 0x51:
        ++c.directhl;
        c.directQw += (cmd & 0xFFFFu) ? (cmd & 0xFFFFu) : 65536u;
        break;
    default:
        if ((opcode & 0x60u) == 0x60u) {
            const uint32_t vl = opcode & 3u;
            const uint32_t vn = (opcode >> 2) & 3u;
            const uint32_t num = (cmd >> 16) & 0xFFu;
            const uint32_t vectors = num ? num : 256u;
            ++c.unpack;
            c.unpackVectors += vectors;
            ++c.format[vl][vn];
            c.formatVectors[vl][vn] += vectors;
            if (opcode & 0x10u)
                ++c.masked;
        } else {
            ++c.other;
        }
        break;
    }
    maybePrintVif1Profile();
}

inline void observeVif1Path2Chunk(uint32_t qwords) {
    if (!vif1ProfileEnabled())
        return;

    auto& c = vif1ProfileCounters();
    ++c.path2Chunks;
    c.path2Qw += qwords;
    maybePrintVif1Profile();
}

struct Vif1CommandTimeCounters {
    uint64_t totalNs{}, totalCount{};
    std::array<uint64_t, 6> categoryNs{}, categoryCount{};
    uint64_t unpackCount{};
};

struct Vif1ClwlPair {
    uint8_t cl{}, wl{};
    uint64_t count{};
};

struct Vif1UnpackParamCounters {
    uint64_t fastHits{}, fastMisses{}, clEqWl{}, clNeWl{}, zeroExtend{}, mask{}, otherClwl{};
    std::array<uint64_t, 4> mode{};
    std::array<Vif1ClwlPair, 16> pairs{};
    uint32_t pairCount{};
};

inline Vif1CommandTimeCounters vif1CommandTimeCounters;
inline Vif1UnpackParamCounters vif1UnpackParamCounters;
inline auto vif1ProfileIntervalStart = std::chrono::steady_clock::now();

inline void observeVif1UnpackParams(uint32_t cl, uint32_t wl, uint32_t mode,
    bool maskEnable, bool zeroExtend, bool fast)
{
    if (!vif1ProfileEnabled())
        return;

    auto& c = vif1UnpackParamCounters;
    fast ? ++c.fastHits : ++c.fastMisses;
    cl == wl ? ++c.clEqWl : ++c.clNeWl;
    ++c.mode[mode & 3u];
    if (zeroExtend)
        ++c.zeroExtend;
    if (maskEnable)
        ++c.mask;

    const auto cl8 = static_cast<uint8_t>(cl > 255u ? 255u : cl);
    const auto wl8 = static_cast<uint8_t>(wl > 255u ? 255u : wl);
    for (uint32_t i = 0; i < c.pairCount; ++i) {
        auto& pair = c.pairs[i];
        if (pair.cl == cl8 && pair.wl == wl8) {
            ++pair.count;
            return;
        }
    }
    if (c.pairCount == c.pairs.size()) {
        ++c.otherClwl;
        return;
    }
    c.pairs[c.pairCount++] = {cl8, wl8, 1};
}

inline void vif1ProfileMaybeReport(std::chrono::steady_clock::time_point now) {
    if (now - vif1ProfileIntervalStart < std::chrono::seconds(1))
        return;

    const auto& t = vif1CommandTimeCounters;
    const auto& p = vif1UnpackParamCounters;
    const auto ms = [](uint64_t ns) { return static_cast<double>(ns) / 1'000'000.0; };
    std::cerr << "[vif1-cmd-time] total=" << ms(t.totalNs)
              << "ms nop=" << ms(t.categoryNs[0]) << "ms regs=" << ms(t.categoryNs[1])
              << "ms micro=" << ms(t.categoryNs[2]) << "ms direct=" << ms(t.categoryNs[3])
              << "ms unpack=" << ms(t.categoryNs[4]) << "ms other=" << ms(t.categoryNs[5])
              << "ms unpackCount=" << t.unpackCount
              << " fastHits=" << p.fastHits << " fastMisses=" << p.fastMisses
              << " clEqWl=" << p.clEqWl << " clNeWl=" << p.clNeWl
              << " mask=" << p.mask << " zext=" << p.zeroExtend;
    for (uint32_t i = 0; i < p.mode.size(); ++i)
        std::cerr << " m" << i << '=' << p.mode[i];
    std::cerr << " pairs=[";
    for (uint32_t i = 0; i < p.pairCount; ++i) {
        if (i)
            std::cerr << ',';
        const auto& pair = p.pairs[i];
        std::cerr << unsigned(pair.cl) << ':' << unsigned(pair.wl) << ':' << pair.count;
    }
    std::cerr << "] otherClwl=" << p.otherClwl << '\n';

    vif1CommandTimeCounters = {};
    vif1UnpackParamCounters = {};
    vif1ProfileIntervalStart = now;
}

class Vif1ProfileTimer {
public:
    explicit Vif1ProfileTimer(uint32_t cmd)
        : cmd_(cmd), enabled_(vif1ProfileEnabled()), start_(enabled_ ? Clock::now() : Clock::time_point{})
    {
    }

    ~Vif1ProfileTimer() {
        if (!enabled_)
            return;

        const auto now = Clock::now();
        const auto elapsed = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(now - start_).count());
        const uint32_t opcode = (cmd_ >> 24) & 0x7Fu;
        uint32_t category;
        switch (opcode) {
        case 0x00: category = 0; break;
        case 0x01:
        case 0x20:
        case 0x30:
        case 0x31:
        case 0x4A: category = 1; break;
        case 0x14:
        case 0x15:
        case 0x17: category = 2; break;
        case 0x50:
        case 0x51: category = 3; break;
        default: category = (opcode & 0x60u) == 0x60u ? 4u : 5u; break;
        }

        auto& c = vif1CommandTimeCounters;
        c.totalNs += elapsed;
        ++c.totalCount;
        c.categoryNs[category] += elapsed;
        ++c.categoryCount[category];
        if (category == 4)
            ++c.unpackCount;
        vif1ProfileMaybeReport(now);
    }

private:
    using Clock = std::chrono::steady_clock;
    uint32_t cmd_;
    bool enabled_;
    Clock::time_point start_;
};

} // namespace drakengard
