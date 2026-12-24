#pragma once

#include <cstdint>

struct R5900Context;
class PS2Runtime;

namespace drakengard {
bool testMenuGameTick(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void testMenuDrawOverlay();
}
