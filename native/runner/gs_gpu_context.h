#pragma once
#include <cstdlib>
#include <string_view>
#include <type_traits>
#include <utility>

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
void runOnRasterThread(void (*fn)(void*), void* context);
template<class F> void runGpuTask(F&& fn) {
    using Callable = std::remove_cvref_t<F>;
    Callable callable = std::forward<F>(fn);
    runOnRasterThread([](void* p) { (*static_cast<Callable*>(p))(); }, &callable);
}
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
