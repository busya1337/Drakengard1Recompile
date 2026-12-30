#include "runtime/gs/gs_frontend.h"
#include "runtime/gs/ps2_gif_arbiter.h"
#include "runtime/ps2_memory.h"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace {
void check(bool value, const char* message) {
    if (!value) {
        std::cerr << message << '\n';
        std::exit(2);
    }
}

void put64(std::vector<uint8_t>& packet, size_t offset, uint64_t value) {
    for (unsigned i = 0; i < 8; ++i)
        packet[offset + i] = static_cast<uint8_t>(value >> (i * 8));
}
void put64(uint8_t* memory, size_t offset, uint64_t value) {
    for (unsigned i = 0; i < 8; ++i)
        memory[offset + i] = static_cast<uint8_t>(value >> (i * 8));
}

std::vector<uint8_t> uploadPacket(uint64_t imageTag) {
    std::vector<uint8_t> packet(112u);
    put64(packet, 0u, (1ull << 60u) | 4u); // PACKED, NLOOP=4, NREG=1
    put64(packet, 8u, 0x0Eu);             // A+D register descriptor
    constexpr std::array<uint8_t, 4> regs{0x50u, 0x51u, 0x52u, 0x53u};
    constexpr std::array<uint64_t, 4> values{1ull << 48u, 0u, 4u | (1ull << 32u), 0u};
    for (size_t i = 0; i < regs.size(); ++i) {
        put64(packet, 16u + i * 16u, values[i]);
        put64(packet, 24u + i * 16u, regs[i]);
    }
    put64(packet, 80u, imageTag);
    constexpr std::array<uint8_t, 16> pixels{
        0x10,0x21,0x32,0x43,0x54,0x65,0x76,0x87,
        0x98,0xa9,0xba,0xcb,0xdc,0xed,0xfe,0x0f
    };
    for (size_t i = 0; i < pixels.size(); ++i)
        packet[96u + i] = pixels[i];
    return packet;
}

std::array<uint32_t, 4> uploadThroughPath1(uint64_t imageTag) {
    GS gs;
    std::vector<uint8_t> vram(4u * 1024u * 1024u);
    gs.init(vram.data(), static_cast<uint32_t>(vram.size()), nullptr);
    GifArbiter arbiter([&](const uint8_t* data, uint32_t size) {
        gs.processGIFPacket(data, size);
    });
    const auto packet = uploadPacket(imageTag);
    arbiter.submit(GifPathId::Path1, packet.data(), static_cast<uint32_t>(packet.size()), false);
    arbiter.drain();
    check(gs.nativeImageUploadCount() == 1u, "GIF packet did not use native image upload");
    return {gs.ReadVram(0u, 0u, 1u, 0u, 0u), gs.ReadVram(0u, 0u, 1u, 1u, 0u),
            gs.ReadVram(0u, 0u, 1u, 2u, 0u), gs.ReadVram(0u, 0u, 1u, 3u, 0u)};
}

std::vector<uint64_t> path3ImageBeforeDirectHl(uint64_t imageTag) {
    std::array<uint8_t, 16> directHl{};
    std::array<uint8_t, 32> image{};
    put64(directHl.data(), 0u, 0x8000u);
    put64(image.data(), 0u, imageTag);
    std::vector<uint64_t> order;
    GifArbiter arbiter([&](const uint8_t* data, uint32_t) {
        uint64_t tag = 0;
        for (unsigned i = 0; i < 8; ++i)
            tag |= static_cast<uint64_t>(data[i]) << (i * 8u);
        order.push_back(tag);
    });
    arbiter.submit(GifPathId::Path2, directHl.data(), directHl.size(), true);
    arbiter.submit(GifPathId::Path3, image.data(), image.size());
    arbiter.drain();
    return order;
}

std::array<uint32_t, 4> uploadThroughEeDma(uint64_t imageTag) {
    constexpr uint32_t tadr = 0x1000u;
    PS2Memory memory;
    check(memory.initialize(), "EE DMA test memory initialization failed");
    uint8_t* const ram = memory.getRDRAM();
    auto dmaTag = [&](uint32_t offset, uint16_t qwc, uint8_t id) {
        put64(ram, offset, static_cast<uint64_t>(qwc) | (static_cast<uint64_t>(id) << 28u));
    };
    dmaTag(tadr, 5u, 1u);
    put64(ram, tadr + 16u, (1ull << 60u) | 4u);
    put64(ram, tadr + 24u, 0x0Eu);
    constexpr std::array<uint8_t, 4> regs{0x50u, 0x51u, 0x52u, 0x53u};
    constexpr std::array<uint64_t, 4> values{1ull << 48u, 0u, 4u | (1ull << 32u), 0u};
    for (size_t i = 0; i < regs.size(); ++i) {
        put64(ram, tadr + 32u + i * 16u, values[i]);
        put64(ram, tadr + 40u + i * 16u, regs[i]);
    }
    dmaTag(tadr + 96u, 1u, 1u);
    put64(ram, tadr + 112u, imageTag);
    dmaTag(tadr + 128u, 1u, 7u);
    constexpr std::array<uint8_t, 16> pixels{
        0x10,0x21,0x32,0x43,0x54,0x65,0x76,0x87,
        0x98,0xa9,0xba,0xcb,0xdc,0xed,0xfe,0x0f
    };
    std::copy(pixels.begin(), pixels.end(), ram + tadr + 144u);

    GS gs;
    std::vector<uint8_t> vram(4u * 1024u * 1024u);
    gs.init(vram.data(), static_cast<uint32_t>(vram.size()), nullptr);
    check(memory.tryProcessNativeGifImageUploadChain(gs, tadr, 0x104u),
          "EE DMA native image upload rejected the GIF format");
    check(memory.dmaStartCount() == 1u && memory.gifCopyCount() == 1u &&
          memory.consumeCompletedDmacCauses() == std::vector<uint32_t>{2u} &&
          gs.nativeImageUploadCount() == 1u,
          "EE DMA IMAGE/IMAGE2 upload completion accounting changed");
    return {gs.ReadVram(0u, 0u, 1u, 0u, 0u), gs.ReadVram(0u, 0u, 1u, 1u, 0u),
            gs.ReadVram(0u, 0u, 1u, 2u, 0u), gs.ReadVram(0u, 0u, 1u, 3u, 0u)};
}
}

int main() {
    const auto image = uploadThroughPath1(0x1800000000008001ull);
    const auto image2 = uploadThroughPath1(0x1c00000000008001ull);
    check(image == image2, "IMAGE2 did not reach the image upload path like IMAGE");
    check(image == std::array<uint32_t, 4>{
        0x43322110u, 0x87766554u, 0xcbbaa998u, 0x0ffeeddcu
    }, "IMAGE2 backend upload pixels differ from the expected payload");

    for (const uint64_t tag : {0x1800000000008001ull, 0x1c00000000008001ull}) {
        const auto order = path3ImageBeforeDirectHl(tag);
        check(order == std::vector<uint64_t>{tag, 0x8000u},
              "PATH3 IMAGE/IMAGE2 did not arbitrate before PATH2 DIRECTHL");
    }

    const auto dmaImage = uploadThroughEeDma(0x1800000000008001ull);
    const auto dmaImage2 = uploadThroughEeDma(0x1c00000000008001ull);
    check(dmaImage == dmaImage2, "EE DMA IMAGE2 upload differs from IMAGE");
    check(dmaImage == image, "EE DMA image pixels differ from PATH1 arbiter upload");
}
