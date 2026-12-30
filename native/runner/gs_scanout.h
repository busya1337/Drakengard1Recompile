#pragma once
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>

namespace drakengard {

// Set by the display thread while it latches the corresponding CPU scanout.
inline thread_local uint64_t latchedHostScanoutMode = 0;
inline thread_local bool latchedHostProgressive = false;
inline thread_local bool latchedHostHasPixels = false;
inline thread_local uint32_t latchedHostFrameWidth = 0;
inline thread_local uint32_t latchedHostFrameHeight = 0;
inline thread_local uint32_t progressiveTargetTexture = 0;

inline uint32_t hostScanoutRowStep(uint64_t mode, bool progressive = false) {
    return !progressive && (mode & 3u) == 3u ? 2u : 1u;
}

// Half-height interlaced fields sample their rows about 0.6 field row apart.
// Offset the two parities around the shared center when bobbing them; sampling
// position shifts up for positive values and down for negative values.
inline float hostFieldSampleOffset(uint64_t mode, uint64_t tick, bool progressive = false) {
    if (progressive) return 0.0f;
    if ((mode & 3u) != 3u) return 0.0f;
    return (tick & 1u) ? -0.30f : 0.30f;
}

}

// INT+FFMD scans a half-height framebuffer into an interlaced display.
// PCSX2 v2.8.2 GSState::GSPCRTCRegs::SetRects rounds odd read heights up.
inline uint32_t gsScanoutReadHeight(uint32_t height,uint64_t smode2,bool progressive=false) {
    return !progressive && (smode2&3u)==3u ? height/2u+height%2u : height;
}

inline void expandGsFrameScanout(std::span<uint8_t> pixels,uint32_t stride,
                                uint32_t height,uint64_t smode2) {
    if ((smode2&3u)!=3u) return;
    if (!stride || uint64_t(stride)*height>pixels.size())
        throw std::runtime_error("GS scanout exceeds presentation storage");
    // Bottom-up permits expansion in place and never reads the other half of VRAM.
    for (uint32_t y=height;y-->0;) {
        const uint32_t source=y/2u;
        if (source!=y) std::memcpy(pixels.data()+size_t(y)*stride,
                                 pixels.data()+size_t(source)*stride,stride);
    }
}
