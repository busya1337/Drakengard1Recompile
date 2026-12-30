#pragma once

#include "window_presentation.h"

#include <cstdint>

namespace drakengard {
struct WindowPresentation::Native {
    void start();
    void makeWorkerCurrent();
    void releaseWorker() noexcept;
    void stop() noexcept;
    void* fence();
    void flush();
    void waitFence(void*);
    void deleteFence(void*);
    void blit(uint64_t texture, int width, int height);
    void swap();
    uint64_t nowNs() const;
    struct Impl;
    Impl* impl{};
};
}
