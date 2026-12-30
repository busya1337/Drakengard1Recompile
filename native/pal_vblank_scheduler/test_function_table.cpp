#include "ps2_runtime.h"

extern const uint32_t g_ps2RecompiledFunctionTableBase = 0x00110000u;
extern const uint32_t g_ps2RecompiledFunctionTableEnd = 0x00120000u;
extern const uint32_t g_ps2RecompiledFunctionTableSlotCount =
    (g_ps2RecompiledFunctionTableEnd - g_ps2RecompiledFunctionTableBase) >> 2u;
PS2Runtime::RecompiledFunction g_ps2RecompiledFunctionTable[g_ps2RecompiledFunctionTableSlotCount] = {};
