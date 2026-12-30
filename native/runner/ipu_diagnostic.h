#pragma once
#include <array>
#include <cstdlib>
#include <cstdint>
#include <iostream>

namespace drakengard {
inline bool eeIpuTraceEnabled() {
    return std::getenv("DRAKE_IPU_TRACE") != nullptr ||
           std::getenv("MOVIE_TRACE") != nullptr;
}

struct IpuYuvSummary {
    uint64_t fnv1a{14695981039346656037ull};
    std::array<uint8_t,3> minimum{255,255,255},maximum{};
    uint64_t samples{};
};

struct IpuMovieStats {
    uint64_t frameId{};
    uint32_t command{},pictureType{},macroblocks{};
    IpuYuvSummary decoded{},cscInput{};
    uint32_t decodedMacroblocks{},decodedPictureTypes{};
    uint64_t rgbaFnv1a{14695981039346656037ull},nonBlackPixels{};
};
}

inline void diagnoseEeIpuWrite(uint32_t address,uint32_t value) {
    static const bool traceEnabled=drakengard::eeIpuTraceEnabled();
    if (!traceEnabled) return;
    unsigned slot;
    if (address>=0x10002000u && address<0x10002040u) slot=(address-0x10002000u)/4;
    else if (address>=0x10007000u && address<0x10007020u) slot=16+(address-0x10007000u)/4;
    else if (address>=0x1000b000u && address<0x1000b080u) slot=24+(address-0x1000b000u)/4;
    else if (address>=0x1000b400u && address<0x1000b480u) slot=56+(address-0x1000b400u)/4;
    else return;
    static std::array<uint64_t,88> counts{}; // EE executor only.
    const auto count=++counts[slot];
    if (count<=64 && (count<=16 || (count&(count-1))==0))
        std::cerr << "[ee-ipu-write] address=0x" << std::hex << address << " value=0x" << value
                  << std::dec << " count=" << count << '\n';
}
