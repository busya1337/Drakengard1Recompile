#pragma once
#include <algorithm>
#include <cstdint>
#include <span>

namespace drakengard {
inline bool handleEzSoundRpc(uint32_t function, std::span<const uint8_t> request,
                             std::span<uint8_t> response) {
    if (function > 1) return false;
    if (function == 0 && request.size() >= 8 && response.size() >= 4)
        std::copy_n(request.begin() + 4, 4, response.begin());
    return true;
}
}
