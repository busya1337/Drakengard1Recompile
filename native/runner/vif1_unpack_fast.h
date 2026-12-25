#pragma once

#include "runtime/ps2_memory.h"

#include <cstdint>
#include <cstring>

namespace drakengard {

inline bool vif1FastUnpack(const VIFRegisters &regs, uint32_t writeVectorCount,
    uint32_t sourceVectorCount, uint32_t vuAddr, uint32_t cl, uint32_t wl,
    bool maskEnable, bool zeroExtend, uint8_t vl, uint8_t vn,
    uint8_t *vuData, const uint8_t *src)
{
    const uint32_t key = (static_cast<uint32_t>(vl) << 4u) | vn;
    if (!vuData || !src || maskEnable || cl != wl ||
        writeVectorCount != sourceVectorCount || writeVectorCount == 0u ||
        vuAddr > 1024u || writeVectorCount > 1024u - vuAddr ||
        (key != 0x03u && key != 0x11u && key != 0x12u && key != 0x23u))
        return false;

    const uint32_t mode = regs.mode & 3u;
    const bool add = mode == 1u || mode == 2u;
    uint32_t row[4] = {regs.row[0], regs.row[1], regs.row[2], regs.row[3]};

    if (key == 0x03u) {
        if (!add) {
            std::memcpy(vuData + vuAddr * 16u, src, writeVectorCount * 16u);
            return true;
        }

        for (uint32_t i = 0; i < writeVectorCount; ++i) {
            uint32_t words[4];
            std::memcpy(words, src + i * 16u, sizeof(words));
            for (uint32_t field = 0; field < 4u; ++field) {
                words[field] += row[field];
                if (mode == 2u)
                    row[field] = words[field];
            }
            std::memcpy(vuData + (vuAddr + i) * 16u, words, sizeof(words));
        }
    } else if (key == 0x11u) {
        for (uint32_t i = 0; i < writeVectorCount; ++i) {
            const uint8_t *srcVec = src + i * 4u;
            uint32_t words[4];
            std::memcpy(words, vuData + (vuAddr + i) * 16u, sizeof(words));
            for (uint32_t field = 0; field < 2u; ++field) {
                uint16_t raw;
                std::memcpy(&raw, srcVec + field * 2u, sizeof(raw));
                words[field] = zeroExtend ? static_cast<uint32_t>(raw) :
                    static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(raw)));
            }
            for (uint32_t field = 0; field < 4u; ++field) {
                if (add) {
                    words[field] += row[field];
                    if (mode == 2u)
                        row[field] = words[field];
                }
            }
            std::memcpy(vuData + (vuAddr + i) * 16u, words, sizeof(words));
        }
    } else if (key == 0x12u) {
        for (uint32_t i = 0; i < writeVectorCount; ++i) {
            const uint8_t *srcVec = src + i * 6u;
            uint32_t words[4];
            std::memcpy(words, vuData + (vuAddr + i) * 16u, sizeof(words));
            for (uint32_t field = 0; field < 3u; ++field) {
                uint16_t raw;
                std::memcpy(&raw, srcVec + field * 2u, sizeof(raw));
                words[field] = zeroExtend ? static_cast<uint32_t>(raw) :
                    static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(raw)));
            }
            for (uint32_t field = 0; field < 4u; ++field) {
                if (add) {
                    words[field] += row[field];
                    if (mode == 2u)
                        row[field] = words[field];
                }
            }
            std::memcpy(vuData + (vuAddr + i) * 16u, words, sizeof(words));
        }
    } else {
        for (uint32_t i = 0; i < writeVectorCount; ++i) {
            const uint8_t *srcVec = src + i * 4u;
            uint32_t words[4];
            for (uint32_t field = 0; field < 4u; ++field) {
                const uint8_t raw = srcVec[field];
                words[field] = zeroExtend ? static_cast<uint32_t>(raw) :
                    static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(raw)));
            }
            for (uint32_t field = 0; field < 4u; ++field) {
                if (add) {
                    words[field] += row[field];
                    if (mode == 2u)
                        row[field] = words[field];
                }
            }
            std::memcpy(vuData + (vuAddr + i) * 16u, words, sizeof(words));
        }
    }

    if (mode == 2u) {
        for (uint32_t field = 0; field < 4u; ++field)
            const_cast<VIFRegisters &>(regs).row[field] = row[field];
    }
    return true;
}

} // namespace drakengard
