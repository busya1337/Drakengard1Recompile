#pragma once

#include <cstdint>
#include <atomic>
#include "ConfigManager.h"

struct R5900Context;
class PS2Runtime;

namespace drakengard {
void configureTestMenu(bool enabled, config::ConfigManager* config = nullptr);
bool testMenuEnabled();
bool testMenuBindingCaptureActive();
bool testMenuGameTick(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void testMenuDrawOverlay();
}
