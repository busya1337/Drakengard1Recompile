#pragma once

#include "../iop_probe/dualshock2.h"

#include <cstdint>

namespace drakengard {

enum class GameInputView { Raw, Canonical };
enum class GameInputSelector { Held = 0, Pressed = 1, Repeat = 2 };

void gameInputPublish(uint32_t port, const VirtualPadInput& input);
uint32_t gameInputRead(GameInputView view, uint32_t port, GameInputSelector selector,
                       uint32_t frame = 0);
uint32_t gameInputReadByte(uint32_t port, uint32_t index);
void gameInputAdvance(uint32_t port);
void gameInputAccumulateMouse(float dx, float dy);
void gameInputResetMouse();
void gameInputTakeMouse(float& dx, float& dy);

} // namespace drakengard
