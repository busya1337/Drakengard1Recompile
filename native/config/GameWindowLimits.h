#pragma once

namespace drakengard::config {

inline bool validGameWindowSize(int width, int height) {
    return (width == 0 && height == 0) ||
           (width >= 1 && width <= 16384 && height >= 1 && height <= 16384);
}

} // namespace drakengard::config
