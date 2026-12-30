#pragma once

#include <string_view>

namespace drakengard::config {

constexpr bool validPerfOverlay(std::string_view value) {
    return value == "off" || value == "simple" || value == "detailed" || value == "profiler";
}

} // namespace drakengard::config
