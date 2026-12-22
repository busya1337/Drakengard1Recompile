#pragma once
#include <cstdlib>
#include <string_view>

namespace drakengard {
inline bool useGpuRaster() {
    static const bool enabled = [] {
        const auto* backend = std::getenv("DRAKENGARD_RENDERER");
        return !backend || std::string_view(backend) != "cpu";
    }();
    return enabled;
}

void initializeRasterDevice();
void* gpuProc(const char* name);
class GpuContextScope final {
    void* previousDc{};
    void* previousContext{};
    void* previousSurface{};
public:
    GpuContextScope();
    ~GpuContextScope();
    GpuContextScope(const GpuContextScope&) = delete;
    GpuContextScope& operator=(const GpuContextScope&) = delete;
};
}
