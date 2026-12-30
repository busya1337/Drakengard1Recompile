#include "../runner/native_iop_ram.h"
#include "ps2x/iop/iop_subsystem.h"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace
{
    using namespace ps2x::iop;
    void require(bool condition, int line)
    {
        if (!condition) throw std::runtime_error("IOP HLE test failed at line " + std::to_string(line));
    }
#define require(...) require((__VA_ARGS__), __LINE__)

    class Host final : public IopHost
    {
    public:
        bool readGuest(uint32_t, void *, size_t) const override { return false; }
        bool writeGuest(uint32_t, const void *, size_t) override { return false; }
        bool zeroGuest(uint32_t, size_t) override { return false; }
        bool normalizeGuestAddress(uint32_t, uint32_t &) const override { return false; }
        uint32_t allocateIopHandle(IopHandleKind) override { return 1; }
        uint32_t allocateGuest(uint32_t, uint32_t) override { return 0; }
        void freeGuest(uint32_t) override {}
        void audioCommand(uint32_t, uint32_t, GuestBuffer, GuestBuffer) override {}
        std::string hostPath(HostPathKind) const override { return {}; }
        std::string translateGuestPath(std::string_view) const override { return {}; }
        uint64_t openHostFile(std::string_view) override { return 0; }
        bool hostFileSize(uint64_t, uint64_t &) const override { return false; }
        bool readHostFile(uint64_t, uint64_t, void *, size_t, size_t &) override { return false; }
        void closeHostFile(uint64_t) override {}
        int32_t memoryCard(const MemoryCardRequest &) override { return 0; }
        bool hasGuestFunction(uint32_t) const override { return false; }
        bool invokeGuestFunction(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t *) override { return false; }
        void log(LogLevel, std::string_view) override {}
    };

    void ramTests()
    {
        static drakengard::NativeIopRam ram;
        const uint32_t alignments[] = {1, 2, 4, 8, 16, 64, 4096};
        for (auto alignment : alignments)
        {
            const auto address = ram.allocate(37, alignment);
            require(address && address >= 0x20000u && address % alignment == 0);
            require(ram.freeBlock(address));
            require(!ram.freeBlock(address));
        }
        require(!ram.allocate(1, 3) && !ram.allocate(0));
        require(ram.contains(0x1fffffu, 1) && !ram.contains(0x1fffffu, 2));
        require(!ram.contains(0x200000u, 1) && ram.contains(0x200000u, 0));
        require(ram.contains(0x80000000u, 1) && !ram.contains(0xa0000000u, 1));
        require(ram.read(0, nullptr, 0) && ram.write(0, nullptr, 0) && ram.zero(0x200000u, 0));
        std::array<uint8_t, 4> bytes{1, 2, 3, 4}, copy{};
        const auto address = ram.allocate(bytes.size(), 16);
        require(ram.write(address, bytes.data(), bytes.size()));
        require(ram.read(address, copy.data(), copy.size()) && copy == bytes);
        require(ram.zero(address, bytes.size()));
        require(ram.read(address, copy.data(), copy.size()) && copy == std::array<uint8_t, 4>{});
        require(!ram.read(0x1fffffu, copy.data(), 2));
        require(!ram.write(0x1fffffu, bytes.data(), 2));
        require(ram.freeBlock(address));
        for (int i = 0; i < 1000; ++i)
        {
            auto a = ram.allocate(128, 64);
            require(a && ram.freeBlock(a));
        }
        require(ram.allocate(0x1e0000u) == 0x20000u);
    }

    void subsystemTests()
    {
        Host host;
        IopSubsystem iop(host);
        auto snapshot = iop.debugSnapshot();
        require(snapshot.emulatorCycles == 0 && snapshot.emulatorInstructions == 0 && snapshot.emulatorLoadedModules == 0);
        iop.runEeCycles(5000000);
        snapshot = iop.debugSnapshot();
        require(snapshot.emulatorCycles == 0 && snapshot.emulatorInstructions == 0);
        auto missing = iop.loadModule("cdrom0:\\MODULES\\NONEXISTENT.IRX;1");
        require(missing.moduleId <= 0 && iop.debugSnapshot().emulatorInstructions == 0);
        auto mcserv = iop.loadModule("rom0:MCSERV");
        require(mcserv.moduleId > 0);
        require(iop.canBindRpc(0x80000400u));
        RpcRequest request{};
        request.sid = 0xdeadbeefu;
        require(!iop.handleRpc(request).handled);
        const auto address = iop.allocateMemory(80, 16);
        require(address && address % 16 == 0 && iop.isMemoryRange(address, 80));
        std::array<uint8_t, 4> bytes{9, 8, 7, 6}, copy{};
        require(iop.writeMemory(address, bytes.data(), bytes.size()));
        require(iop.readMemory(address, copy.data(), copy.size()) && copy == bytes);
        require(iop.zeroMemory(address, bytes.size()));
        require(iop.readMemory(address, copy.data(), copy.size()) && copy == std::array<uint8_t, 4>{});
        require(iop.freeMemory(address) && !iop.freeMemory(address));
        require(iop.debugSnapshot().emulatorInstructions == 0);
        require(iop.loadModuleBuffer(0x1000u).handled == false);
    }
}

int main()
{
    ramTests();
    subsystemTests();
}
