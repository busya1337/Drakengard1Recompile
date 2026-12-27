#pragma once

#include <string_view>

namespace drakengard::config {

inline bool validAspect(std::string_view aspect) {
    return aspect == "16:9" || aspect == "4:3";
}

inline bool validGpuScale(int scale) { return scale == 1 || scale == 2; }

inline bool validGameWindowSize(int width, int height) {
    return (width == 0 && height == 0) ||
           (width >= 1 && width <= 16384 && height >= 1 && height <= 16384);
}

} // namespace drakengard::config
