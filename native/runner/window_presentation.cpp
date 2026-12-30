#include "window_presentation.h"
#include "window_presentation_platform.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace drakengard {

WindowPresentation::WindowPresentation() = default;
WindowPresentation::~WindowPresentation() { shutdown(); }

void WindowPresentation::start() {
    bool expected = false;
    if (!started_.compare_exchange_strong(expected, true)) return;
    try {
        native_ = std::make_unique<Native>();
        native_->start();
        worker_ = std::thread(&WindowPresentation::worker, this);
    } catch (...) {
        started_.store(false);
        if (native_) native_->stop();
        native_.reset();
        throw;
    }
}

void WindowPresentation::publishSlot(int slot, const FrameInfo& info) {
    if (!started_.load(std::memory_order_acquire) || slot < 0 || slot >= SlotCount)
        throw std::logic_error("Window presentation slot is not active");
    auto* fence = native_->fence();
    if (!fence) throw std::runtime_error("Could not fence presentation texture");
    native_->flush();
    producerFences_[slot].store(fence, std::memory_order_release);
    if (const auto superseded = handoff_.commit(slot, info)) {
        if (auto* old = producerFences_[*superseded].exchange(nullptr, std::memory_order_acq_rel))
            native_->deleteFence(old);
    }
}

void WindowPresentation::setFramebufferSize(int width, int height) {
    width_.store(width, std::memory_order_relaxed);
    height_.store(height, std::memory_order_relaxed);
}

void WindowPresentation::requestStop() { handoff_.requestStop(); }

void WindowPresentation::worker() {
    try {
        native_->makeWorkerCurrent();
        drakengard::FrameHandoff::ReadyFrame ready{};
        while (handoff_.waitTake(ready)) {
            if (auto* fence = producerFences_[ready.slot].exchange(nullptr, std::memory_order_acq_rel)) {
                native_->waitFence(fence);
                native_->deleteFence(fence);
            }
            native_->blit(ready.info.textureId,
                width_.load(std::memory_order_relaxed), height_.load(std::memory_order_relaxed));
            const auto stall = std::getenv("DRAKENGARD_PRESENT_STALL_MS");
            if (stall && *stall) {
                char* end{};
                const auto ms = std::strtol(stall, &end, 10);
                if (end != stall && !*end && ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(ms));
            }
            native_->swap();
            handoff_.finish(ready.slot, native_->nowNs());
        }
    } catch (...) {
        {
            std::lock_guard lock(failureMutex_);
            failure_ = std::current_exception();
        }
        handoff_.requestStop();
    }
    native_->releaseWorker();
}

bool WindowPresentation::failed() const {
    std::lock_guard lock(failureMutex_);
    return failure_ != nullptr;
}

void WindowPresentation::rethrowIfFailed() const {
    std::lock_guard lock(failureMutex_);
    if (failure_) std::rethrow_exception(failure_);
}

void WindowPresentation::shutdown() {
    if (!started_.exchange(false)) return;
    requestStop();
    if (worker_.joinable()) worker_.join();
    if (native_) {
        for (auto& fence : producerFences_)
            if (auto* pending = fence.exchange(nullptr, std::memory_order_acq_rel))
                native_->deleteFence(pending);
        native_->stop();
        native_.reset();
    }
}

} // namespace drakengard
