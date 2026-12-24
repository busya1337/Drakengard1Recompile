#include "ps2_runtime_macros.h"
#include "../runner/reference_trace.h"
#include <array>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace {
uint32_t loads{}, stores{}, lastSpecial{};
unsigned addressCalls{};
uint32_t lastAddress{}, addressBase{0x100};
void require(bool ok) { if (!ok) throw std::runtime_error("trace macro contract failed"); }
uint32_t nextAddress() {
    ++addressCalls;
    lastAddress = addressBase + addressCalls * 0x20u;
    return lastAddress;
}
}

uint8_t PS2Runtime::Load8(uint8_t*, R5900Context*, uint32_t address) { ++loads; lastSpecial = address; return 0x71; }
uint16_t PS2Runtime::Load16(uint8_t*, R5900Context*, uint32_t address) { ++loads; lastSpecial = address; return 0x7273; }
uint32_t PS2Runtime::Load32(uint8_t*, R5900Context*, uint32_t address) { ++loads; lastSpecial = address; return 0xfeedface; }
uint64_t PS2Runtime::Load64(uint8_t*, R5900Context*, uint32_t address) { ++loads; lastSpecial = address; return 0x1122334455667788ull; }
__m128i PS2Runtime::Load128(uint8_t*, R5900Context*, uint32_t address) { ++loads; lastSpecial = address; return _mm_set1_epi32(0x12345678); }
void PS2Runtime::Store8(uint8_t*, R5900Context*, uint32_t address, uint8_t) { ++stores; lastSpecial = address; }
void PS2Runtime::Store16(uint8_t*, R5900Context*, uint32_t address, uint16_t) { ++stores; lastSpecial = address; }
void PS2Runtime::Store32(uint8_t*, R5900Context*, uint32_t address, uint32_t) { ++stores; lastSpecial = address; }
void PS2Runtime::Store64(uint8_t*, R5900Context*, uint32_t address, uint64_t) { ++stores; lastSpecial = address; }
void PS2Runtime::Store128(uint8_t*, R5900Context*, uint32_t address, __m128i) { ++stores; lastSpecial = address; }

int main(int argc, char** argv) {
    const bool disabled = argc == 2 && std::string(argv[1]) == "--no-trace-check";
    if (argc > 2 || (argc == 2 && !disabled)) return 2;
    std::vector<uint8_t> ram(PS2_RAM_SIZE);
    R5900Context context{};
    std::aligned_storage_t<sizeof(PS2Runtime), alignof(PS2Runtime)> storage{};
    auto* runtime = reinterpret_cast<PS2Runtime*>(&storage);
    auto* rdram = ram.data();

    ram[0x120] = 0x5a;
    const uint16_t initial16 = 0x1234;
    const uint32_t initial32 = 0x12345678;
    const uint64_t initial64 = 0x123456789abcdef0ull;
    const __m128i initial128 = _mm_set1_epi32(0x24682468);
    std::memcpy(ram.data() + 0x140, &initial16, sizeof(initial16));
    std::memcpy(ram.data() + 0x160, &initial32, sizeof(initial32));
    std::memcpy(ram.data() + 0x180, &initial64, sizeof(initial64));
    std::memcpy(ram.data() + 0x1a0, &initial128, sizeof(initial128));
    auto* ctx = &context;
    require(READ8(nextAddress()) == 0x5a);
    require(addressCalls == 1);
    require(READ16(nextAddress()) == initial16);
    require(addressCalls == 2);
    require(READ32(nextAddress()) == initial32);
    require(addressCalls == 3);
    require(READ64(nextAddress()) == initial64);
    require(addressCalls == 4);
    const __m128i read128 = READ128(nextAddress());
    require(std::memcmp(&read128, &initial128, sizeof(read128)) == 0);
    require(addressCalls == 5);

    addressCalls = 0;
    addressBase = 0x500;
    WRITE8(nextAddress(), uint8_t(0x31)); auto at = lastAddress; require(READ8(at) == 0x31);
    WRITE16(nextAddress(), uint16_t(0x3233)); at = lastAddress; require(READ16(at) == 0x3233);
    WRITE32(nextAddress(), uint32_t(0x34353637)); at = lastAddress; require(READ32(at) == 0x34353637);
    WRITE64(nextAddress(), uint64_t(0x4142434445464748ull)); at = lastAddress; require(READ64(at) == 0x4142434445464748ull);
    const auto value128 = _mm_set1_epi32(0x55555555);
    WRITE128(nextAddress(), value128); at = lastAddress;
    const auto verify128 = READ128(at);
    require(std::memcmp(&verify128, &value128, sizeof(value128)) == 0);
    require(addressCalls == 5);
    require(READ32(0x10000000u) == 0xfeedfaceu);
    WRITE32(0x10000000u, 42u);
    require(loads == 1 && stores == 1 && lastSpecial == 0x10000000u);
    const auto writes_before = drakengard::eeWriteHistory().count;
    WRITE32(0x138u, 0x11223344u);
    WRITE32(0x140u, 0x11223344u);
    WRITE32(0x150u, 0x11223344u);
    require(READ32(0x140u) == 0x11223344u);
    require(drakengard::eeWriteHistory().count > writes_before);
    if (disabled) {
        require(!drakengard::trace::active());
    } else {
        require(drakengard::trace::active());
        require(drakengard::trace::wordReads[0x140u / 4].load() > 0);
        require(drakengard::trace::byteWritten[0x140u].load() != 0);
    }
    drakengard::trace::checkpoint(9);
    drakengard::trace::closeTrace();
    return 0;
}
