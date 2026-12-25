#pragma once

#include <cstdint>

struct R5900Context;

namespace drakengard {
inline constexpr uint32_t DirectInputEeRamSize = 0x02000000u;
constexpr bool directInputRamRangeValid(uint32_t address, uint32_t size) {
    return address <= DirectInputEeRamSize && size <= DirectInputEeRamSize - address;
}

bool directInputBypassPadRead(uint8_t* rdram, R5900Context* ctx);
void directInputFillGeneric(uint8_t* rdram, R5900Context* ctx);
void directInputAccumulateMouse(float dx, float dy);
void directInputResetMouseAccumulation();
void directInputMouseTick(uint8_t* rdram, R5900Context* ctx);
void directInputApplyMouseLook(uint8_t* rdram, R5900Context* ctx);
}
