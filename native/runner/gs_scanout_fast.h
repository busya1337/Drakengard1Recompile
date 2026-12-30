#pragma once

#include "gs_cpu_fastpath.h"
#include <cstdint>
#include <cstring>
#include <vector>

namespace drakengard {

inline bool copyFrameToHostRgbaCt32Fast(const uint8_t* vram, uint32_t base, uint32_t fbw, uint32_t width,
                                        uint32_t height, uint32_t originX, uint32_t originY, bool preserveAlpha,
                                        std::vector<uint8_t>& outPixels) {
    constexpr uint32_t kHostFrameWidth = 640u;
    constexpr uint32_t kHostFrameHeight = 512u;
    if (!vram || (originX & 7u) != 0u || (originY & 7u) != 0u || (width & 7u) != 0u ||
        originX > kHostFrameWidth ||
        width > kHostFrameWidth - originX || originY > kHostFrameHeight || height > kHostFrameHeight - originY)
        return false;

    constexpr uint32_t kChunkBytes = 8u;
    constexpr uint32_t kVramSize = static_cast<uint32_t>(GSMem::MEMORY_SIZE);
    constexpr uint32_t kVramMask = kVramSize - 1u;
    for (uint32_t by = 0; by < height; by += 8u) {
        const uint32_t sourceY = originY + by;
        for (uint32_t bx = 0; bx < width; bx += 8u) {
            const uint32_t sourceX = originX + bx;
            const uint32_t sourceBlockByte = fastAddressByteC32(base, fbw, sourceX, sourceY);
            for (uint32_t ly = 0; ly < 8u && by + ly < height; ++ly) {
                const auto& columns = kGsColumnTable32[ly];
                uint8_t* destination = outPixels.data() + ((by + ly) * kHostFrameWidth + bx) * 4u;
                for (uint32_t pair = 0; pair < 4u; ++pair) {
                    const uint32_t sourceByte =
                        (sourceBlockByte + static_cast<uint32_t>(columns[pair * 2u]) * 4u) & kVramMask;
                    uint8_t* chunkDestination = destination + pair * kChunkBytes;
                    if (sourceByte <= kVramSize - kChunkBytes) {
                        std::memcpy(chunkDestination, vram + sourceByte, kChunkBytes);
                    } else {
                        const uint32_t bytesToEnd = kVramSize - sourceByte;
                        std::memcpy(chunkDestination, vram + sourceByte, bytesToEnd);
                        std::memcpy(chunkDestination + bytesToEnd, vram, kChunkBytes - bytesToEnd);
                    }
                    if (!preserveAlpha) {
                        chunkDestination[3] = 255u;
                        chunkDestination[7] = 255u;
                    }
                }
            }
        }
    }
    return true;
}

} // namespace drakengard
