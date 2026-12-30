#pragma once

#include "frame_handoff.h"

#include <array>
#include <atomic>
#include <exception>
#include <mutex>
#include <memory>
#include <thread>

namespace drakengard {

class WindowPresentation {
public:
    static constexpr int SlotCount = FrameHandoff::SlotCount;

    WindowPresentation();
    ~WindowPresentation();
    WindowPresentation(const WindowPresentation&) = delete;
    WindowPresentation& operator=(const WindowPresentation&) = delete;

    void start();
    bool hasFreeSlot() const { return handoff_.hasFree(); }
    bool allSlotsFree() const { return handoff_.allFree(); }
    int acquireSlot() { return handoff_.acquire(); }
    void publishSlot(int slot, const FrameInfo& info);
    bool pollCompletion(FrameCompletion& completion) { return handoff_.pollCompletion(completion); }
    void setFramebufferSize(int width, int height);
    void requestStop();
    void shutdown();
    bool failed() const;
    void rethrowIfFailed() const;

private:
    struct Native;
    void worker();
    FrameHandoff handoff_;
    std::unique_ptr<Native> native_;
    std::thread worker_;
    std::array<std::atomic<void*>, SlotCount> producerFences_{};
    std::atomic<int> width_{1}, height_{1};
    mutable std::mutex failureMutex_;
    std::exception_ptr failure_;
    std::atomic<bool> started_{false};
};

} // namespace drakengard
