#include "../runner/reference_trace.h"
#include "../iop_probe/ee_sif_dma.h"
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <array>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

void tracePeerRead();
static void require(bool condition) { if (!condition) throw std::runtime_error("reference trace smoke failure"); }
static void env(const char* key, const std::string& value) {
#ifdef _WIN32
    _putenv_s(key, value.c_str());
#else
    setenv(key, value.c_str(), 1);
#endif
}
static void put32(std::vector<uint8_t>& bytes, size_t at, uint32_t value) {
    for (unsigned i = 0; i != 4; ++i) bytes[at + i] = uint8_t(value >> (i * 8));
}
static void importScannerTest() {
    using namespace drakengard::trace;
    std::vector<uint8_t> image(0x200);
    put32(image, 0x40, 0x41e00000u);
    put32(image, 0x48, 0x10000u); put32(image, 0x4c, 0x1234u); put32(image, 0x50, 0x5678u);
    put32(image, 0x54, 0x03e00008u); put32(image, 0x58, 0x24000007u);
    put32(image, 0x5c, 0x08000040u); put32(image, 0x60, 0x2400000cu);
    put32(image, 0x64, 0x03e00008u); put32(image, 0x68, 0x2400001fu);
    const auto read = [&image](uint32_t at) {
        return uint32_t(image[at]) | uint32_t(image[at + 1]) << 8 |
               uint32_t(image[at + 2]) << 16 | uint32_t(image[at + 3]) << 24;
    };
    auto stubs = scanImportTablesInRange(0, image.size(), image.size(), read);
    require(stubs.size() == 3);
    require(stubs[0].ordinal == 7 && stubs[1].ordinal == 12 && stubs[2].ordinal == 31);
    require(stubs[0].linkTarget == 0 && stubs[1].linkTarget == 0x100);
    for (const auto& stub : stubs)
        require(stub.libLo == 0x1234 && stub.libHi == 0x5678 && stub.version == 0x10000 && stub.table == 0x40);
    std::vector<ImportStubInfo> rejected;
    require(!readImportTableStubs(0x80, image.size(), read, rejected));
    require(!readImportTableStubs(0x100, image.size(), read, rejected));
    put32(image, 0x100, 0x41e00000u);
    put32(image, 0x108, 1); put32(image, 0x10c, 2); put32(image, 0x110, 3);
    put32(image, 0x114, 0x03e00008u); put32(image, 0x118, 0x24010001u);
    require(!readImportTableStubs(0x100, image.size(), read, rejected) && rejected.empty());
    put32(image, 0x100, 0x41e00000u);
    put32(image, 0x114, 0x03e00008u); put32(image, 0x118, 0x24000001u);
    require(!readImportTableStubs(0x100, 0x11c, read, rejected) && rejected.empty());
    require(!readImportTableStubs(0x100, 0x11a, read, rejected) && rejected.empty());
}
static void importCacheTest() {
    using namespace drakengard::trace;
    std::vector<uint8_t> image(0x200);
    put32(image, 0x40, 0x41e00000u);
    put32(image, 0x48, 0x10000u); put32(image, 0x4c, 0x1111u); put32(image, 0x50, 0x2222u);
    put32(image, 0x54, 0x03e00008u); put32(image, 0x58, 0x24000007u);
    put32(image, 0x5c, 0x03e00008u); put32(image, 0x60, 0x24000013u);
    const auto read = [&image](uint32_t at) {
        return uint32_t(image[at]) | uint32_t(image[at + 1]) << 8 |
               uint32_t(image[at + 2]) << 16 | uint32_t(image[at + 3]) << 24;
    };
    const auto find = [&image, &read](uint32_t target, ImportStubInfo& match) {
        const auto stubs = scanImportTablesInRange(0, image.size(), image.size(), read);
        const auto found = std::find_if(stubs.begin(), stubs.end(),
            [target](const auto& stub) { return stub.address == target; });
        if (found == stubs.end()) return false;
        match = *found;
        return true;
    };
    auto cache = resolveBranchImport({}, 0x20, 0x54, read, find);
    require(cache.valid == 1 && cache.ordinal == 7 && cache.libLo == 0x1111 && cache.libHi == 0x2222);
    cache = resolveBranchImport(cache, 0x20, 0x100, read, find);
    require(cache.valid == 2 && cache.ordinal == 0 && cache.libLo == 0 && cache.libHi == 0);
    cache = resolveBranchImport(cache, 0x20, 0x5c, read, find);
    require(cache.valid == 1 && cache.ordinal == 19 && cache.libLo == 0x1111 && cache.libHi == 0x2222);
    put32(image, 0x5c, 0x24020001u);
    put32(image, 0x60, 0);
    cache = resolveBranchImport(cache, 0x20, 0x5c, read, find);
    require(cache.valid == 2 && cache.ordinal == 0 && cache.libLo == 0 && cache.libHi == 0);
}
static void mutableImportCacheTest() {
    using namespace drakengard::trace;
    constexpr uint32_t targetA = 0x40, targetB = 0x80;
    std::vector<uint32_t> ram(0x100 / 4);
    const auto read = [&ram](uint32_t address) {
        const size_t word = address / 4;
        return word < ram.size() ? ram[word] : 0u;
    };
    std::vector<ImportStubInfo> known;
    const auto find = [&known](uint32_t target, ImportStubInfo& match) {
        const auto found = std::find_if(known.begin(), known.end(),
            [target](const auto& stub) { return stub.address == target; });
        if (found == known.end()) return false;
        match = *found;
        return true;
    };

    ram[targetA / 4] = 0x00851021u;
    ram[targetA / 4 + 1] = 0;
    auto cache = resolveBranchImport({}, 0x20, targetA, read, find);
    require(cache.valid != 1);
    cache = resolveBranchImport(cache, 0x20, targetA, read, find);
    require(cache.valid != 1);
    ram[targetA / 4] = 0x08000000u | (0x12340u >> 2);
    ram[targetA / 4 + 1] = 0x24000017u;
    known.push_back({targetA, 23, 0, 0xaau, 0xbbu, 0, 0});
    cache = resolveBranchImport(cache, 0x20, targetA, read, find);
    require(cache.valid == 1 && cache.ordinal == 23 && cache.libLo == 0xaa && cache.libHi == 0xbb);

    ram[targetB / 4] = 0x03e00008u;
    ram[targetB / 4 + 1] = 0x24000005u;
    known.push_back({targetB, 5, 0, 0xccu, 0xddu, 0, 0});
    auto positive = resolveBranchImport({}, 0x24, targetB, read, find);
    require(positive.valid == 1 && positive.ordinal == 5);
    require(resolveBranchImport(positive, 0x24, targetB, read, find).valid == 1);
    ram[targetB / 4] = 0x00851021u;
    require(resolveBranchImport(positive, 0x24, targetB, read, find).valid != 1);

    ram[targetA / 4] = 0;
    ram[targetA / 4 + 1] = 0;
    auto negative = resolveBranchImport({}, 0x28, targetA, read, find);
    require(negative.valid != 1);
    ram[targetA / 4] = 0x03e00008u;
    ram[targetA / 4 + 1] = 0x24000017u;
    require(resolveBranchImport(negative, 0x28, targetA, read, find).valid == 1);
}

int main(int argc, char** argv) {
    using namespace drakengard::trace;
    if (argc == 1) {
        require(!active());
        importScannerTest();
        importCacheTest();
        mutableImportCacheTest();
        rememberStub(0x34560u, 0x11u, 0x22u, 7u);
        require(knownStub(0x34560u).ordinal == 7u);
        rememberStub(0x34560u, 0x33u, 0x44u, 19u);
        const auto refreshed = knownStub(0x34560u);
        require(refreshed.used && refreshed.libLo == 0x33u && refreshed.libHi == 0x44u &&
                refreshed.ordinal == 19u);
        noteEeRead(0x1502c, 4, 0x80001000);
        checkpoint(1);
        closeTrace();
        return 0;
    }
    const std::string mode = argv[1];
    if (argc < 3) return 2;
    env("DRAKENGARD_BIOS_TRACE", argv[2]);
    if (mode == "bootend_cutoff") {
        env("DRAKENGARD_BIOS_TRACE_STOP_AFTER_BOOTENDS", "2");
        require(active());
        setEpoch(1);
        setEpoch(3);
        noteBootEnd(1, 0x40000, 0, 0xbfc4a000, 10);
        require(active());
        noteBootEnd(2, 0x40000, 0x40000, 0xbfc4a100, 20);
        require(!active());
        noteBootEnd(3, 0x40000, 0, 0, 30);
        noteEeRead(0x1502c, 4, 0);
        return 0;
    }
    if (mode == "overflow") {
        require(active());
        for (uint32_t i = 0; i < 70000; ++i) emitCounted(Kind::IopImportCall, i, 0, 0, 0);
        closeTrace();
        require(!active());
        return 0;
    }
    if (mode == "unresolved") {
        require(active());
        emit(Kind::IopImportUnresolved, 0x03e00008, 4, 0, 0, 0x1234);
        closeTrace();
        return 0;
    }
    if (mode == "reboot_cache") {
        require(active());
        setEpoch(1);
        setEpoch(2);
        cacheImportCall({0x400, 0x500, 0x11, 0x22, 7, 1});
        rememberStub(0x500, 0x11, 0x22, 7);
        const auto before = sequence;
        require(importCache(0x400).valid == 1 && knownStub(0x500).used);
        setEpoch(3);
        require(active() && sequence > before);
        require(importCache(0x400).valid == 0 && !knownStub(0x500).used);
        closeTrace();
        return 0;
    }
    if (mode == "threaded_close") {
        require(active());
        std::array<std::thread, 4> workers;
        for (unsigned worker = 0; worker < workers.size(); ++worker) {
            workers[worker] = std::thread([worker] {
                for (uint32_t i = 0; i < 50000; ++i) {
                    noteEeRead(0x1505c, 4, 0x80000000u + worker);
                    noteRomRead(false, (worker * 0x1000u + i * 16u) & 0x3fffffu, 4, worker, i);
                    noteEeWrite(0x15060, 4, worker);
                }
            });
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        closeTrace();
        for (auto& worker : workers) worker.join();
        require(!active());
        closeTrace();
        return 0;
    }
    if (mode != "write" || argc < 4) return 2;
    env("DRAKENGARD_BIOS_TRACE_STOP_FILE", argv[3]);
    require(active());
    setEpoch(1); setEpoch(2); setEpoch(3); setEpoch(4);
    checkpoint(1);
    emit(Kind::FirmwareInitEnter, 0x80006240);
    emit(Kind::FirmwareInitReturn, 1, 0xfffffffcu);
    emit(Kind::EeSifSyscallEnter, 0x76, 0x10, 0x20, 0, 0x80001000);
    emit(Kind::EeSifSyscallReturn, 0x76, 0, 0, 0, 0x80001004);
    noteBootEnd(1, 0x40000, 0, 0xbfc4a000, 2);
    noteBootEnd(2, 0x40000, 0x40000, 0xbfc4a100, 4);
    emitCounted(Kind::IopImportCall, 0x11, 0x22, 3, 0x3000, 0x2000, 7);
    emitCounted(Kind::IopImportCall, 0x11, 0x22, 3, 0x3000, 0x2004, 8);
    emitCounted(Kind::IopImportPatched, 0x11, 0x22, 3, 0x3000);
    emitCounted(Kind::IopIrqEnter, 0x80, 0x400, 0x401, 0, 0x80);
    recordStaticImport(0x11, 0x22, 3, 0x10000, 1, 0x30);
    recordStaticImport(0x33, 0x44, 19, 0x10000, RamImportModuleTag, 0x3000);
    emit(Kind::IopBootFirstFetch, 0, 0, 0, 0, 0xbfc4a000);
    emit(Kind::IopBootLastFetch, 0, 0, 0, 0, 0x1000);
    emit(Kind::EeSifDmaStart, 0x1000c000, 0x100);
    emit(Kind::EeSifDmaComplete, 0);
    emitCounted(Kind::EeDmaControl, 0x1000f520, 1, 0, 0);
    emitCounted(Kind::EeIntcRaise, 5, 0, 0, 0);
    emitCounted(Kind::EeIntcAck, 0x20, 0, 0, 0);
    noteRomRead(false, 0x21, 4, 0x1000, 11);
    noteRomRead(false, 0x2f, 4, 0x1004, 12);
    noteRomRead(false, 0x40, 2, 0x1008, 13);
    noteRomRead(true, 0x10, 4, 0x1010, 14);
    noteEeWrite(0x1502c, 1, 0);
    noteEeRead(0x1502c, 4, 0x80015000);
    noteEeWrite(0x15058, 4, 0);
    noteEeRead(0x15058, 4, 0x80015004);
    noteEeRead(0x1505c, 4, 0x80015008);
    noteEeRead(0x15060, 4, 0x8001500c);
    EeSifDma sifDma;
    sifDma.write(0x1000c000u, 0x184u);
    std::array<uint8_t, 16> sifHeader{};
    const uint32_t tag = 0x10000001u, destination = 0x1000u;
    std::memcpy(sifHeader.data(), &tag, 4);
    std::memcpy(sifHeader.data() + 4, &destination, 4);
    std::vector<uint8_t> ram(0x2000);
    sifDma.feedSif0(ram, sifHeader, 1);
    require(byteWritten[destination].load() == 0); // Header quantum contains destination, writes no EE RAM.
    std::array<uint8_t, 16> sifPayload{};
    sifDma.feedSif0(ram, sifPayload, 1);
    require(byteWritten[destination].load() == 1); // Actual payload copy is observed.
    tracePeerRead();
    noteEeRead(0x16ffc, 4, 0x77770000);
    noteEeRead(0x8007f000, 4, 0x80000000);
    noteEeRead(0x7f000, 4, 0x80000004);
    checkpoint(5, 120);
    require(wordReads[0x15060 / 4].load() == 1);
    std::ofstream(argv[3]) << "stop";
    pollControl(2000000);
    require(!active());
    std::ifstream status(std::string(argv[2]) + ".status.json");
    const std::string json((std::istreambuf_iterator<char>(status)), {});
    require(json.find("\"closed\":true") != std::string::npos);
    require(json.find("\"incomplete\":false") != std::string::npos);
    emit(Kind::Checkpoint, 99);
    return 0;
}
