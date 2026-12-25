#include "direct_input.h"

#include <cstdlib>
#include <iostream>

#include "iop_bridge.h"
#include "pad_rpc.h"
#include "ps2_runtime_macros.h"
#include "ps2_runtime.h"

namespace drakengard {
namespace {
bool enabled() {
    static const bool result = [] {
        const char* value = std::getenv("DRAKENGARD_LEGACY_PAD");
        return !value || value[0] != '1' || value[1] != '\0';
    }();
    return result;
}

void fillPacket(uint8_t* packet, const VirtualPadInput& input) {
    packet[0] = 0;
    packet[1] = 0x79;
    const uint16_t buttons = input.connected ? input.buttons : 0xffff;
    packet[2] = static_cast<uint8_t>(buttons);
    packet[3] = static_cast<uint8_t>(buttons >> 8);
    for (size_t i = 0; i < 4; ++i)
        packet[4 + i] = input.connected ? input.axes[i] : 0x7f;
    for (size_t i = 0; i < 12; ++i)
        packet[8 + i] = input.connected ? input.pressure[i] : 0xff;
    for (size_t i = 20; i < 32; ++i) packet[i] = 0;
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

void directInputFillGeneric(uint8_t* rdram, R5900Context* ctx) {
    if (!enabled() || !rdram || !ctx) return;
    const uint32_t object = GPR_U32(ctx, 16);
    if (!directInputRamRangeValid(object, 0x30)) return;
    const uint32_t port = rdram[object] | (uint32_t(rdram[object + 1]) << 8) |
        (uint32_t(rdram[object + 2]) << 16) | (uint32_t(rdram[object + 3]) << 24);
    VirtualPadInput input = neutralPadInput();
    if (port == 0) getLastVirtualPadInput(input);
    uint8_t* packet = rdram + object + 0x10;
    fillPacket(packet, input);
    static bool logged = false;
    static uint16_t previous = 0xffff;
    if (port == 0 && !logged) {
        std::cerr << "[direct-input] active port=0 buttons=0x" << std::hex
                  << input.buttons << std::dec << '\n';
        logged = true;
        previous = input.buttons;
    } else if (port == 0 && input.buttons != previous) {
        static unsigned changes = 0;
        if (changes++ < 32)
            std::cerr << "[direct-input] buttons=0x" << std::hex << input.buttons
                      << std::dec << '\n';
        previous = input.buttons;
    }
}
}
