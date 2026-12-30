#pragma once

#include <cstdint>

struct R5900Context;

namespace drakengard {
inline constexpr uint32_t DirectInputEeRamSize = 0x02000000u;
struct DirectInputSettings {
    float mouseSensitivity{0.003f};
    bool mouseInvertX{false};
    bool mouseInvertY{true};
    float mouseCenterRate{0.01f};
};
constexpr bool directInputRamRangeValid(uint32_t address, uint32_t size) {
    return address <= DirectInputEeRamSize && size <= DirectInputEeRamSize - address;
}

void configureDirectInput(const DirectInputSettings& settings);
bool directInputBypassPadRead(uint8_t* rdram, R5900Context* ctx);
bool directInputUpdatePad(uint8_t* rdram, R5900Context* ctx);
bool directInputQueryCanonical(uint8_t* rdram, R5900Context* ctx);
bool directInputQueryRaw(uint8_t* rdram, R5900Context* ctx);
bool directInputReadByte(uint8_t* rdram, R5900Context* ctx);
void directInputAccumulateMouse(float dx, float dy);
void directInputResetMouseAccumulation();
void directInputResetMouseLook();
void directInputRequestMouseLookReset();
bool directInputCameraControlActive();
void directInputMouseTick(uint8_t* rdram, R5900Context* ctx);
void directInputApplyMouseLook(uint8_t* rdram, R5900Context* ctx);
}
