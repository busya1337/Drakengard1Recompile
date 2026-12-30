#include "game_input.h"

#include <array>
#include <cmath>
#include <mutex>

namespace drakengard {
namespace {
struct InputState {
    uint32_t current{}, pressed{}, repeat{}, repeatMask{};
    uint32_t holdFrames{}, repeatCounter{};
};
struct PortState {
    VirtualPadInput latest{};
    VirtualPadInput latched{};
    InputState raw, canonical;
    uint32_t publishedRaw{}, publishedCanonical{};
    uint32_t pendingRaw{}, pendingCanonical{};
    uint32_t cachePrev{}, cacheVal{12};
};
std::mutex mutex;
std::array<PortState, 2> ports;
float mouseDx{}, mouseDy{};

uint32_t canonicalMask(const VirtualPadInput& input) {
    if (!input.connected) return 0;
    const uint32_t pressed = (~input.buttons) & 0xffffu;
    uint32_t result{};
    if (pressed & 0x4008u) result |= 0x10u;
    if (pressed & 0x0010u) result |= 0x01u;
    if (pressed & 0x0008u) result |= 0x40u;
    if (pressed & 0x0020u) result |= 0x08u;
    if (pressed & 0x0040u) result |= 0x02u;
    if (pressed & 0x0080u) result |= 0x04u;
    if (pressed & 0x1000u) result |= 0x20u;
    if (input.axes[2] < 0x58u) result |= 0x04u;
    if (input.axes[2] >= 0xa9u) result |= 0x08u;
    if (input.axes[3] < 0x58u) result |= 0x01u;
    if (input.axes[3] >= 0xa9u) result |= 0x02u;
    return result;
}

void advance(InputState& state, uint32_t next, uint32_t pending) {
    const uint32_t old = state.current;
    if (old != next) {
        state.current = next;
        state.pressed = ((old ^ next) & next) | pending;
        state.holdFrames = state.repeatCounter = state.repeatMask = 0;
        state.repeat = state.pressed;
        return;
    }
    state.pressed = pending;
    if (next) {
        ++state.holdFrames;
        state.repeatMask = 0;
        if (state.holdFrames > 22) {
            if (state.repeatCounter % 4 == 0) state.repeatMask = old;
            ++state.repeatCounter;
        }
    } else {
        state.holdFrames = state.repeatCounter = state.repeatMask = 0;
    }
    state.repeat = state.pressed | state.repeatMask;
}
}

void gameInputPublish(uint32_t port, const VirtualPadInput& input) {
    if (port >= ports.size()) return;
    std::lock_guard lock(mutex);
    auto& p = ports[port];
    const uint32_t rawDown = input.connected ? (~input.buttons & 0xffffu) : 0;
    const uint32_t canonicalDown = canonicalMask(input);
    if (input.cancelPending || !input.connected) {
        p.pendingRaw = p.pendingCanonical = 0;
    } else {
        // The game-step latch is a bitmask: repeated presses merge, not queue.
        p.pendingRaw |= rawDown & ~p.publishedRaw;
        p.pendingCanonical |= canonicalDown & ~p.publishedCanonical;
    }
    p.publishedRaw = rawDown;
    p.publishedCanonical = canonicalDown;
    p.latest = input;
}

uint32_t gameInputRead(GameInputView view, uint32_t port, GameInputSelector selector, uint32_t frame) {
    if (port >= ports.size()) return 0;
    std::lock_guard lock(mutex);
    auto& p = ports[port];
    if (frame) {
        if (static_cast<int32_t>(frame) < static_cast<int32_t>(p.cacheVal)) p.cacheVal = frame;
        if (p.cachePrev != frame) return 0;
    }
    if (static_cast<uint32_t>(selector) > 2) return 0;
    const auto& state = view == GameInputView::Raw ? p.raw : p.canonical;
    switch (selector) {
    case GameInputSelector::Held: return state.current;
    case GameInputSelector::Pressed: return state.pressed;
    case GameInputSelector::Repeat: return state.repeat;
    }
    return 0;
}

uint32_t gameInputReadByte(uint32_t port, uint32_t index) {
    if (port >= ports.size() || index >= 16) return 0;
    std::lock_guard lock(mutex);
    const auto& input = ports[port].latched;
    if (index < 4) return input.connected ? input.axes[index] : 0x7f;
    return input.connected ? input.pressure[index - 4] : 0xff;
}

void gameInputAdvance(uint32_t port) {
    if (port >= ports.size()) return;
    std::lock_guard lock(mutex);
    auto& p = ports[port];
    p.latched = p.latest;
    const uint32_t raw = p.latched.connected ? (~p.latched.buttons & 0xffffu) : 0;
    const uint32_t canonical = canonicalMask(p.latched);
    const uint32_t pendingRaw = p.pendingRaw, pendingCanonical = p.pendingCanonical;
    p.pendingRaw = p.pendingCanonical = 0;
    advance(p.raw, raw, pendingRaw);
    advance(p.canonical, canonical, pendingCanonical);
    p.cachePrev = p.cacheVal;
    p.cacheVal = 12;
}

void gameInputAccumulateMouse(float dx, float dy) {
    std::lock_guard lock(mutex);
    mouseDx += dx;
    mouseDy += dy;
}

void gameInputResetMouse() {
    std::lock_guard lock(mutex);
    mouseDx = mouseDy = 0;
}

void gameInputTakeMouse(float& dx, float& dy) {
    std::lock_guard lock(mutex);
    dx = mouseDx;
    dy = mouseDy;
    mouseDx = mouseDy = 0;
}

} // namespace drakengard
