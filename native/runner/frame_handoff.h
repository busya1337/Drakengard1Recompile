#pragma once

#include <array>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>

namespace drakengard {

struct FrameInfo {
    uint64_t sequence{}, textureId{};
    bool liveDrawn{}, hostTextureValid{};
    float displayWidth{}, displayHeight{};
    uint64_t presentStartNs{};
    uint64_t liveTick{}, hostRequest{}, hostSource{};
    bool hostValid{}, hostProgressive{};
    uint64_t frameStartNs{}, uploadEndNs{}, drawStartNs{}, drawEndNs{};
};

struct FrameCompletion {
    FrameInfo info;
    uint64_t completedNs{};
};

class FrameHandoff {
public:
    static constexpr int SlotCount = 3;
    struct ReadyFrame { int slot; FrameInfo info; };

    int acquire() {
        std::lock_guard lock(mutex_);
        for (int i = 0; i < SlotCount; ++i) {
            if (states_[i] == State::Free) {
                states_[i] = State::Filling;
                return i;
            }
        }
        return -1;
    }

    std::optional<int> commit(int slot, const FrameInfo& info) {
        std::lock_guard lock(mutex_);
        if (!valid(slot) || states_[slot] != State::Filling) return std::nullopt;
        infos_[slot] = info;
        std::optional<int> superseded;
        if (ready_ >= 0) {
            superseded = ready_;
            states_[ready_] = State::Free;
            ++supersededCount_;
        }
        ready_ = slot;
        states_[slot] = State::Ready;
        cv_.notify_one();
        return superseded;
    }

    bool takeReady(ReadyFrame& out) {
        std::lock_guard lock(mutex_);
        return takeReadyLocked(out);
    }

    bool waitTake(ReadyFrame& out) {
        std::unique_lock lock(mutex_);
        cv_.wait(lock, [&] { return ready_ >= 0 || stopRequested_; });
        if (stopRequested_) return false;
        return takeReadyLocked(out);
    }

    void finish(int slot, uint64_t completedNs) {
        std::lock_guard lock(mutex_);
        if (!valid(slot) || states_[slot] != State::Presenting) return;
        completions_.push_back({infos_[slot], completedNs});
        states_[slot] = State::Free;
    }

    bool pollCompletion(FrameCompletion& out) {
        std::lock_guard lock(mutex_);
        if (completions_.empty()) return false;
        out = completions_.front();
        completions_.pop_front();
        return true;
    }

    bool hasFree() const { std::lock_guard lock(mutex_); return freeCountLocked() != 0; }
    bool allFree() const { std::lock_guard lock(mutex_); return freeCountLocked() == SlotCount; }
    int freeCount() const { std::lock_guard lock(mutex_); return freeCountLocked(); }
    uint64_t supersededCount() const { std::lock_guard lock(mutex_); return supersededCount_; }
    void requestStop() {
        std::lock_guard lock(mutex_);
        stopRequested_ = true;
        cv_.notify_all();
    }
    bool stopRequested() const { std::lock_guard lock(mutex_); return stopRequested_; }

private:
    enum class State { Free, Filling, Ready, Presenting };
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::array<State, SlotCount> states_{};
    std::array<FrameInfo, SlotCount> infos_{};
    std::deque<FrameCompletion> completions_;
    int ready_{-1};
    uint64_t supersededCount_{};
    bool stopRequested_{};

    static bool valid(int slot) { return slot >= 0 && slot < SlotCount; }
    int freeCountLocked() const {
        int count = 0;
        for (auto state : states_) count += state == State::Free;
        return count;
    }
    bool takeReadyLocked(ReadyFrame& out) {
        if (ready_ < 0) return false;
        out = {ready_, infos_[ready_]};
        states_[ready_] = State::Presenting;
        ready_ = -1;
        return true;
    }
};

} // namespace drakengard
