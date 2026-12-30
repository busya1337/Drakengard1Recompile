#include "direct_input.h"

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <iostream>
#include <mutex>
#include <atomic>
#include <chrono>

#include "game_input.h"
#include "ps2_runtime_macros.h"
#include "ps2_runtime.h"

namespace {
uint32_t readLe32(const uint8_t* bytes, uint32_t address) {
    return uint32_t(bytes[address]) | (uint32_t(bytes[address + 1]) << 8) |
        (uint32_t(bytes[address + 2]) << 16) | (uint32_t(bytes[address + 3]) << 24);
}
}

namespace drakengard {
namespace {
uint32_t mouseCamera{};
float mouseYaw{}, mousePitch{};
float tickDx{}, tickDy{};
bool tickPending{};
uint64_t mouseTick{};
uint64_t lastDecayTick{};
DirectInputSettings settings;
std::mutex settingsMutex;
std::atomic<int64_t> lastGroundCameraApplyNs{};
std::atomic<bool> groundCameraControlActive{};
std::atomic<bool> mouseLookResetRequested{};

void consumeMouseLookReset() {
    if (!mouseLookResetRequested.exchange(false, std::memory_order_acq_rel)) return;
    gameInputResetMouse();
    tickDx = tickDy = 0;
    tickPending = false;
    mouseYaw = mousePitch = 0;
    mouseCamera = 0;
    mouseTick = lastDecayTick = 0;
    lastGroundCameraApplyNs.store(0, std::memory_order_relaxed);
    groundCameraControlActive.store(false, std::memory_order_relaxed);
}

float decayMouseOffset(float value, float rate, uint64_t ticks) {
    return value * std::pow(1.0f - rate, static_cast<float>(ticks));
}

int64_t steadyNowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool enabled() {
    static const bool result = [] {
        const char* value = std::getenv("DRAKENGARD_LEGACY_PAD");
        return !value || value[0] != '1' || value[1] != '\0';
    }();
    return result;
}

}

void configureDirectInput(const DirectInputSettings& configured) {
    std::lock_guard lock(settingsMutex);
    settings.mouseSensitivity = std::isfinite(configured.mouseSensitivity) &&
        configured.mouseSensitivity > 0.0f
        ? std::clamp(configured.mouseSensitivity, 0.0001f, 1.0f) : 0.003f;
    settings.mouseInvertX = configured.mouseInvertX;
    settings.mouseInvertY = configured.mouseInvertY;
    settings.mouseCenterRate = std::isfinite(configured.mouseCenterRate)
        ? std::clamp(configured.mouseCenterRate, 0.0f, 1.0f) : 0.01f;
}

void directInputAccumulateMouse(float dx, float dy) {
    if (!enabled()) return;
    gameInputAccumulateMouse(dx, dy);
}

void directInputResetMouseAccumulation() {
    gameInputResetMouse();
}

void directInputResetMouseLook() {
    directInputRequestMouseLookReset();
}

void directInputRequestMouseLookReset() {
    gameInputResetMouse();
    mouseLookResetRequested.store(true, std::memory_order_release);
}

bool directInputCameraControlActive() {
    constexpr int64_t timeoutNs = 750'000'000;
    const int64_t last = lastGroundCameraApplyNs.load(std::memory_order_relaxed);
    return enabled() && groundCameraControlActive.load(std::memory_order_relaxed) &&
        last != 0 && steadyNowNs() - last <= timeoutNs;
}

void directInputMouseTick(uint8_t* rdram, R5900Context* ctx) {
    consumeMouseLookReset();
    if (!enabled() || !rdram || !ctx) return;
    gameInputTakeMouse(tickDx, tickDy);
    tickPending = true;
    ++mouseTick;
}

void directInputApplyMouseLook(uint8_t* rdram, R5900Context* ctx) {
    consumeMouseLookReset();
    if (!enabled() || !rdram || !ctx) return;
    DirectInputSettings current;
    { std::lock_guard lock(settingsMutex); current = settings; }
    constexpr uint32_t suppression = 0x00346f90u;
    if (!directInputRamRangeValid(suppression, 4)) return;
    uint32_t camera = GPR_U32(ctx, 17);
    if (!camera) camera = mouseCamera ? mouseCamera : 0x003b1ad0u;
    if (!directInputRamRangeValid(camera, 0x174)) return;
    if (camera != mouseCamera) {
        mouseCamera = camera;
        mouseYaw = mousePitch = 0;
        lastDecayTick = mouseTick;
    }
    const bool scripted = readLe32(rdram, suppression) != 0 ||
        readLe32(rdram, camera + 0x140) != 0;
    groundCameraControlActive.store(!scripted, std::memory_order_relaxed);
    lastGroundCameraApplyNs.store(steadyNowNs(), std::memory_order_relaxed);
    const uint64_t elapsed = mouseTick - lastDecayTick;
    if (elapsed) {
        mouseYaw = decayMouseOffset(mouseYaw, current.mouseCenterRate, elapsed);
        mousePitch = decayMouseOffset(mousePitch, current.mouseCenterRate, elapsed);
        lastDecayTick = mouseTick;
    }
    const uint32_t freeze = readLe32(rdram, camera + 0x170);
    if (tickPending) {
        if (!scripted) {
            mouseYaw += tickDx * current.mouseSensitivity * (current.mouseInvertX ? -1.0f : 1.0f);
            if (!freeze) mousePitch = std::clamp(mousePitch +
                tickDy * current.mouseSensitivity * (current.mouseInvertY ? -1.0f : 1.0f), -0.6f, 0.6f);
        }
        tickDx = tickDy = 0;
        tickPending = false;
    }
    if (freeze) mousePitch = 0;
    if (!scripted) {
        ctx->f[21] += mouseYaw;
        if (!freeze) ctx->f[20] += mousePitch;
    }
}

bool directInputBypassPadRead(uint8_t* rdram, R5900Context* ctx) {
    if (!enabled() || !rdram || !ctx) return false;
    const uint32_t buffer = GPR_U32(ctx, 5);
    if (!directInputRamRangeValid(buffer, 2)) return false;
    rdram[buffer] = 0;
    rdram[buffer + 1] = 0x79;
    SET_GPR_U32(ctx, 2, 1);
    ctx->pc = GPR_U32(ctx, 31);
    return true;
}

namespace {
bool inputPort(uint32_t object, uint32_t& port) {
    if (object == 0x00346850u) { port = 0; return true; }
    if (object == 0x003468f0u) { port = 1; return true; }
    return false;
}
void returnToRa(R5900Context* ctx) {
    ctx->pc = GPR_U32(ctx, 31);
}
}

bool directInputUpdatePad(uint8_t*, R5900Context* ctx) {
    if (!enabled() || !ctx) return false;
    uint32_t port{};
    if (!inputPort(GPR_U32(ctx, 16), port)) return false;
    gameInputAdvance(port);
    return true;
}

bool directInputQueryCanonical(uint8_t*, R5900Context* ctx) {
    if (!enabled() || !ctx) return false;
    uint32_t port{};
    if (!inputPort(GPR_U32(ctx, 4), port)) return false;
    SET_GPR_U32(ctx, 2, gameInputRead(GameInputView::Canonical, port,
        static_cast<GameInputSelector>(GPR_U32(ctx, 5)), GPR_U32(ctx, 6)));
    returnToRa(ctx);
    return true;
}

bool directInputQueryRaw(uint8_t*, R5900Context* ctx) {
    if (!enabled() || !ctx) return false;
    uint32_t port{};
    if (!inputPort(GPR_U32(ctx, 4), port)) return false;
    SET_GPR_U32(ctx, 2, gameInputRead(GameInputView::Raw, port,
        static_cast<GameInputSelector>(GPR_U32(ctx, 5)), GPR_U32(ctx, 6)));
    returnToRa(ctx);
    return true;
}

bool directInputReadByte(uint8_t*, R5900Context* ctx) {
    if (!enabled() || !ctx) return false;
    uint32_t port{};
    const uint32_t index = GPR_U32(ctx, 5);
    if (!inputPort(GPR_U32(ctx, 4), port) || index >= 16) return false;
    SET_GPR_U32(ctx, 2, gameInputReadByte(port, index));
    returnToRa(ctx);
    return true;
}
}
