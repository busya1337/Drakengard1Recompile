#pragma once

#include <cstdint>

struct R5900Context;
class PS2Runtime;

namespace drakengard {
void configureTestMenu(bool enabled);
bool testMenuEnabled();
bool testMenuGameTick(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void testMenuDrawOverlay();
}
