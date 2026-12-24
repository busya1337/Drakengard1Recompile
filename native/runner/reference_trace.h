#pragma once

#include <array>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace drakengard::trace {

// Epochs: 0 passive setup, 1 SYSMEM, 2 LOADCORE, 3 guest reboot, 4 runtime.
// Kind IDs are shared verbatim with scripts/reference_trace.py.
enum class Kind : uint32_t {
    Checkpoint = 1, EpochChange = 2, SessionStart = 3, SessionEnd = 4,
    FirmwareInitEnter = 5, FirmwareInitReturn = 6, EeSifSyscallEnter = 7,
    EeSifSyscallReturn = 8, IopBootEndRise = 9, IopRomDataRead = 10,
    IopRom1Read = 11, IopBootFirstFetch = 12, IopBootLastFetch = 13,
    IopImportCall = 14, IopImportPatched = 15, IopImportUnresolved = 16,
    IopIrqEnter = 17, EeSifDmaStart = 18, EeSifDmaComplete = 19,
    EeDmaControl = 20, EeIntcRaise = 21, EeIntcAck = 22,
    IopImportStub = 23, LowRamWordSummary = 24, LowRamStackSummary = 25
};
// SessionEnd.d: 0=aexit/other, 1=BOOTEND cutoff, 2=stop-file request.
inline constexpr uint32_t CountFlag = 0x80000000u;
inline constexpr uint32_t RamImportModuleTag = 0x00ffffffu;
static_assert(!(RamImportModuleTag & CountFlag));
inline constexpr uint32_t RamLimit = 0x17000u;
inline constexpr size_t DedupSlots = 65536;
inline constexpr size_t ImportCallCacheSlots = 8192;

#pragma pack(push, 1)
struct Record {
    uint32_t kind, epoch;
    uint64_t seq, step;
    uint32_t a, b, c, d, pc, flags;
};
#pragma pack(pop)
static_assert(sizeof(Record) == 48);

struct DedupEntry {
    bool used{};
    uint32_t kind{}, epoch{}, a{}, b{}, c{}, d{}, pc{}, flags{};
    uint64_t count{}, firstStep{};
};
struct RomBlock {
    std::atomic<uint64_t> count{0};
    std::atomic<uint32_t> firstByte{0}, width{0}, pc{0};
    std::atomic<uint64_t> step{0};
};
struct ImportCallCacheEntry {
    uint32_t callPc{}, target{}, libLo{}, libHi{}, ordinal{}, valid{};
};
struct KnownImportStub { uint32_t address{}, libLo{}, libHi{}, ordinal{}; bool used{}; };
struct ImportStubInfo {
    uint32_t address{}, ordinal{}, version{}, libLo{}, libHi{}, linkTarget{}, table{};
};

inline std::atomic<bool> enabled{false};
inline std::atomic<int> producers{0};
inline bool closing{};
inline std::atomic<uint32_t> closeReasonAtomic{0};
inline std::once_flag envOnce;
inline std::mutex lock;
inline FILE* file{};
inline std::string tracePath, stopPath;
inline uint32_t epoch{}, stopAfterBootends{}, bootendsTotal{};
inline uint64_t sequence{}, overflowCount{}, writeErrors{};
inline size_t dedupUsed{};
inline size_t buffered{};
inline bool closed{}, initialized{};
inline std::array<Record, 8192> buffer{};
inline auto dedup = std::array<DedupEntry, DedupSlots>{};
inline std::array<ImportCallCacheEntry, ImportCallCacheSlots> importCallCache{};
inline std::array<KnownImportStub, 8192> knownImportStubs{};
inline std::array<uint32_t, 4096> notedImportTables{};
inline size_t notedImportTableCount{};
inline std::array<std::atomic<uint8_t>, RamLimit> byteWritten{};
inline std::array<std::atomic<uint64_t>, RamLimit / 4> wordReads{};
inline std::array<std::atomic<uint8_t>, RamLimit / 4> wordRbw{};
inline std::array<std::atomic<uint32_t>, RamLimit / 4> wordFirstPc{}, wordFirstByte{}, wordFirstWidth{};
inline std::atomic<uint64_t> stackReads{0}, stackWrites{0};
inline constexpr size_t Rom0Blocks = 0x400000 / 16;
inline constexpr size_t Rom1Blocks = 0x400000 / 16;
inline std::array<std::atomic<uint64_t>, Rom0Blocks / 64> rom0Touched{};
inline std::array<std::atomic<uint64_t>, Rom1Blocks / 64> rom1Touched{};
inline std::array<RomBlock, Rom0Blocks> rom0Blocks{};
inline std::array<RomBlock, Rom1Blocks> rom1Blocks{};
inline std::atomic<uint64_t> rom0Reads{0}, rom1Reads{0}, checkpointCount{0};
inline std::atomic<uint32_t> lastCheckpointTag{0}, lastCheckpointFrame{0};
inline std::atomic<uint64_t> pollInstructions{0};
inline void noteEeRead(uint32_t address, unsigned width, uint32_t pc);
inline void resetImportDiscoveryLocked() {
    importCallCache.fill({});
    knownImportStubs.fill({});
    notedImportTables.fill(0);
    notedImportTableCount = 0;
}

struct ProducerGuard {
    bool ok{};
    ProducerGuard() {
        // Sequential consistency gives producer admission and close a single total-order handshake.
        producers.fetch_add(1, std::memory_order_seq_cst);
        if (enabled.load(std::memory_order_seq_cst)) ok = true;
        else producers.fetch_sub(1, std::memory_order_seq_cst);
    }
    ~ProducerGuard() { if (ok) producers.fetch_sub(1, std::memory_order_seq_cst); }
    explicit operator bool() const { return ok; }
};

inline void put32(uint8_t* p, uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i));
}
inline void put64(uint8_t* p, uint64_t v) {
    for (unsigned i = 0; i < 8; ++i) p[i] = uint8_t(v >> (8 * i));
}
inline bool flushLocked() {
    if (!file || !buffered) return true;
    static std::array<uint8_t, 8192 * 48> bytes{};
    for (size_t i = 0; i < buffered; ++i) {
        const auto& r = buffer[i]; auto* p = bytes.data() + i * 48;
        put32(p, r.kind); put32(p + 4, r.epoch); put64(p + 8, r.seq); put64(p + 16, r.step);
        put32(p + 24, r.a); put32(p + 28, r.b); put32(p + 32, r.c); put32(p + 36, r.d);
        put32(p + 40, r.pc); put32(p + 44, r.flags);
    }
    const auto count = buffered;
    buffered = 0;
    if (std::fwrite(bytes.data(), 48, count, file) != count) { ++writeErrors; return false; }
    return true;
}
inline bool writeRecordLocked(Kind kind, uint32_t recordEpoch, uint64_t step,
                              uint32_t a, uint32_t b, uint32_t c, uint32_t d,
                              uint32_t pc, uint32_t flags) {
    if (buffered == buffer.size() && !flushLocked()) return false;
    buffer[buffered++] = {uint32_t(kind), recordEpoch, ++sequence, step, a, b, c, d, pc, flags};
    return buffered != buffer.size() || flushLocked();
}
inline void statusLocked(bool isClosed) {
    if (tracePath.empty()) return;
    const auto status = tracePath + ".status.json";
    const auto temp = status + ".tmp";
    FILE* out = std::fopen(temp.c_str(), "wb");
    if (!out) { ++writeErrors; return; }
    const int result = std::fprintf(out,
        "{\"epoch\":%u,\"bootends\":%llu,\"checkpoints\":%llu,"
        "\"last_checkpoint_tag\":%u,\"last_checkpoint_frame\":%u,"
        "\"closed\":%s,\"incomplete\":%s}\n",
        epoch, (unsigned long long)bootendsTotal,
        (unsigned long long)checkpointCount.load(std::memory_order_relaxed),
        lastCheckpointTag.load(std::memory_order_relaxed),
        lastCheckpointFrame.load(std::memory_order_relaxed),
        isClosed ? "true" : "false", (overflowCount || writeErrors) ? "true" : "false");
    if (result < 0 || std::fflush(out) != 0) ++writeErrors;
    if (std::fclose(out) != 0) ++writeErrors;
    std::error_code ec;
    std::filesystem::rename(temp, status, ec);
    if (ec) ++writeErrors;
}
inline void closeTrace();
inline void pollControl(uint32_t retiredDelta = 0, bool force = false);
inline void enableFromEnv() {
    std::call_once(envOnce, [] {
        const char* path = std::getenv("DRAKENGARD_BIOS_TRACE");
        if (!path || !*path) return;
        const std::string requestedPath = path;
        std::string requestedStop;
        uint32_t requestedCutoff = 0;
        if (const char* stop = std::getenv("DRAKENGARD_BIOS_TRACE_STOP_FILE")) requestedStop = stop;
        if (const char* cutoff = std::getenv("DRAKENGARD_BIOS_TRACE_STOP_AFTER_BOOTENDS")) {
            char* end{};
            const auto value = std::strtoul(cutoff, &end, 10);
            if (end != cutoff && !*end && (value == 1 || value == 2))
                requestedCutoff = static_cast<uint32_t>(value);
        }
        FILE* opened = std::fopen(requestedPath.c_str(), "wb");
        if (!opened) return;
        uint8_t header[32]{};
        std::memcpy(header, "D1TRC001", 8); put32(header + 8, 1); put32(header + 12, 48);
        if (std::fwrite(header, 1, sizeof(header), opened) != sizeof(header)) {
            std::fclose(opened);
            std::lock_guard guard(lock);
            ++writeErrors;
            return;
        }
        std::lock_guard guard(lock);
        if (closed || closing) {
            std::fclose(opened);
            return;
        }
        tracePath = requestedPath;
        stopPath = requestedStop;
        stopAfterBootends = requestedCutoff;
        file = opened;
        initialized = true;
        enabled.store(true, std::memory_order_seq_cst);
        std::atexit(closeTrace);
        writeRecordLocked(Kind::SessionStart, epoch, 0, 0, 0, 0, 0, 0, 0);
        statusLocked(false);
    });
}
inline bool active() {
    enableFromEnv();
    return enabled.load(std::memory_order_relaxed);
}
inline bool activeLocked() { return enabled.load(std::memory_order_relaxed) && !closed; }
template<typename T>
inline T traceReadResult(uint32_t address, unsigned width, T value, uint32_t pc) {
    noteEeRead(address, width, pc);
    return value;
}
inline void emit(Kind kind, uint32_t a = 0, uint32_t b = 0, uint32_t c = 0,
                 uint32_t d = 0, uint32_t pc = 0, uint32_t flags = 0, uint64_t step = 0) {
    if (!active()) return;
    std::lock_guard guard(lock);
    if (!activeLocked()) return;
    writeRecordLocked(kind, epoch, step, a, b, c, d, pc, flags);
}
inline void noteBootEnd(uint32_t ordinal, uint32_t iopFlags, uint32_t eeFlags,
                        uint32_t pc, uint64_t step) {
    if (!active()) return;
    bool shouldClose = false;
    {
        std::lock_guard guard(lock);
        if (!activeLocked()) return;
        ++bootendsTotal;
        writeRecordLocked(Kind::IopBootEndRise, epoch, step, ordinal, iopFlags,
                          eeFlags, 0, pc, 0);
        statusLocked(false);
        shouldClose = stopAfterBootends && bootendsTotal >= stopAfterBootends;
    }
    if (shouldClose) {
        uint32_t expected = 0;
        closeReasonAtomic.compare_exchange_strong(expected, 1, std::memory_order_relaxed);
        closeTrace();
    }
}
inline void setEpoch(uint32_t value) {
    if (!active()) return;
    std::lock_guard guard(lock);
    if (!activeLocked() || epoch == value) return;
    if (value >= 3 && epoch < 3) resetImportDiscoveryLocked();
    flushLocked(); epoch = value;
    writeRecordLocked(Kind::EpochChange, epoch, 0, value, 0, 0, 0, 0, 0);
    if (std::fflush(file) != 0) ++writeErrors;
    statusLocked(false);
}
inline void emitCounted(Kind kind, uint32_t a, uint32_t b, uint32_t c, uint32_t d,
                        uint32_t pc = 0, uint64_t step = 0, uint32_t flags = 0) {
    if (!active()) return;
    std::lock_guard guard(lock);
    if (!activeLocked()) return;
    const uint32_t currentEpoch = epoch;
    if (dedupUsed == DedupSlots) { ++overflowCount; return; }
    uint64_t hash = uint64_t(uint32_t(kind)) * 0x9e3779b185ebca87ull;
    for (uint32_t v : {currentEpoch, a, b, c, d}) hash = (hash ^ v) * 1099511628211ull;
    size_t i = hash % DedupSlots;
    for (size_t probe = 0; probe < DedupSlots; ++probe, i = (i + 1) % DedupSlots) {
        auto& e = dedup[i];
        if (e.used && e.kind == uint32_t(kind) && e.epoch == currentEpoch &&
            e.a == a && e.b == b && e.c == c && e.d == d) { ++e.count; return; }
        if (!e.used) {
            ++dedupUsed;
            e = {true, uint32_t(kind), currentEpoch, a, b, c, d, pc, flags, 1, step};
            writeRecordLocked(kind, currentEpoch, step, a, b, c, d, pc, flags);
            return;
        }
    }
    ++overflowCount;
}
inline uint32_t normalizeRam(uint32_t address) {
    if (address < 0x2000000u) return address;
    if ((address >= 0x80000000u && address < 0xa0000000u) ||
        (address >= 0x20000000u && address < 0x40000000u)) return address & 0x1fffffffu;
    return UINT32_MAX;
}
inline void noteEeRead(uint32_t address, unsigned width, uint32_t pc) {
    if (!active()) return;
    ProducerGuard producer;
    if (!producer) return;
    const uint32_t physical = normalizeRam(address);
    if (physical == UINT32_MAX) return;
    if (physical >= 0x7e000u && physical < 0x80000u) {
        stackReads.fetch_add(1, std::memory_order_relaxed); return;
    }
    if (physical >= RamLimit) return;
    const unsigned bounded = width > 16 ? 16 : width;
    for (unsigned n = 0; n < bounded && uint64_t(physical) + n < RamLimit; ++n)
        if (!byteWritten[physical + n].load(std::memory_order_relaxed))
            wordRbw[(physical + n) / 4].fetch_or(1, std::memory_order_relaxed);
    const uint32_t end = (std::min)(RamLimit, physical + bounded);
    for (uint32_t word = physical / 4; word < (end + 3) / 4; ++word) {
        const auto old = wordReads[word].fetch_add(1, std::memory_order_relaxed);
        if (!old) {
            wordFirstPc[word].store(pc, std::memory_order_relaxed);
            wordFirstByte[word].store(physical, std::memory_order_relaxed);
            wordFirstWidth[word].store(width, std::memory_order_relaxed);
        }
    }
}
inline void noteEeWrite(uint32_t address, unsigned width, uint32_t) {
    if (!active()) return;
    ProducerGuard producer;
    if (!producer) return;
    const uint32_t physical = normalizeRam(address);
    if (physical == UINT32_MAX) return;
    if (physical >= 0x7e000u && physical < 0x80000u) {
        stackWrites.fetch_add(1, std::memory_order_relaxed); return;
    }
    const unsigned bounded = width > 16 ? 16 : width;
    for (unsigned n = 0; n < bounded && uint64_t(physical) + n < RamLimit; ++n)
        byteWritten[physical + n].store(1, std::memory_order_relaxed);
}
inline void noteEeRangeWrite(uint32_t address, uint32_t width) {
    if (!active()) return;
    ProducerGuard producer;
    if (!producer) return;
    const uint32_t physical = normalizeRam(address);
    if (physical == UINT32_MAX || physical >= RamLimit) return;
    for (uint64_t n = 0; n < width && uint64_t(physical) + n < RamLimit; ++n)
        byteWritten[physical + n].store(1, std::memory_order_relaxed);
}
inline void noteRomRead(bool rom1, uint32_t offset, uint32_t width, uint32_t pc, uint64_t step) {
    if (!active()) return;
    ProducerGuard producer;
    if (!producer) return;
    const uint32_t block = offset >> 4;
    if (block >= Rom0Blocks) return;
    auto& touched = rom1 ? rom1Touched : rom0Touched;
    auto& blocks = rom1 ? rom1Blocks : rom0Blocks;
    auto& total = rom1 ? rom1Reads : rom0Reads;
    total.fetch_add(1, std::memory_order_relaxed);
    const uint64_t bit = uint64_t(1) << (block & 63);
    const auto old = touched[block / 64].fetch_or(bit, std::memory_order_relaxed);
    auto& entry = blocks[block];
    entry.count.fetch_add(1, std::memory_order_relaxed);
    if (!(old & bit)) {
        entry.firstByte.store(offset, std::memory_order_relaxed);
        entry.width.store(width, std::memory_order_relaxed);
        entry.pc.store(pc, std::memory_order_relaxed);
        entry.step.store(step, std::memory_order_relaxed);
        emit(rom1 ? Kind::IopRom1Read : Kind::IopRomDataRead, block * 16, offset, width,
             rom1 ? 1u : 0u, pc, 0, step);
    }
}
inline void recordStaticImport(uint32_t lo, uint32_t hi, uint32_t ordinal,
                               uint32_t version, uint32_t module, uint32_t offset) {
    emit(Kind::IopImportStub, lo, hi, ordinal, version, offset, module);
}
template<class Read32, class FindStub>
inline ImportCallCacheEntry resolveBranchImport(ImportCallCacheEntry cached,
                                                  uint32_t callPc, uint32_t target,
                                                  Read32 read32, FindStub findStub) {
    const uint32_t first = read32(target);
    const uint32_t delay = read32(target + 4);
    const bool stubShape = (delay & 0xffff0000u) == 0x24000000u &&
        (first == 0x03e00008u || (first & 0xfc000000u) == 0x08000000u);
    if (cached.valid == 1 && cached.target == target && stubShape &&
        (delay & 0xffffu) == cached.ordinal) return cached;
    ImportCallCacheEntry fresh{};
    fresh.callPc = callPc;
    fresh.target = target;
    fresh.valid = 2;
    if (!stubShape) return fresh;
    ImportStubInfo info{};
    if (findStub(target, info)) {
        fresh.valid = 1;
        fresh.ordinal = info.ordinal;
        fresh.libLo = info.libLo;
        fresh.libHi = info.libHi;
    }
    return fresh;
}
inline void rememberStub(uint32_t address, uint32_t lo, uint32_t hi, uint32_t ordinal);
template<class Read32>
inline bool readImportTableStubs(uint32_t table, uint32_t ramSize, Read32 read32,
                                 std::vector<ImportStubInfo>& out) {
    if ((table & 3u) || ramSize >= 0x10000000u || table > ramSize || ramSize - table < 28 ||
        read32(table) != 0x41e00000u) return false;
    const size_t firstOut = out.size();
    const uint32_t version = read32(table + 8), libLo = read32(table + 12), libHi = read32(table + 16);
    uint32_t stub = table + 20;
    for (unsigned n = 0; n < 1024 && stub <= ramSize && ramSize - stub >= 8; ++n, stub += 8) {
        const uint32_t first = read32(stub), delay = read32(stub + 4);
        if (!first && !delay) return out.size() > firstOut;
        if ((delay & 0xffff0000u) != 0x24000000u ||
            (first != 0x03e00008u && (first & 0xfc000000u) != 0x08000000u)) {
            out.resize(firstOut);
            return false;
        }
        const uint32_t target = first == 0x03e00008u ? 0u :
            ((stub + 4) & 0xf0000000u) | ((first & 0x03ffffffu) << 2);
        out.push_back({stub, delay & 0xffffu, version, libLo, libHi, target, table});
    }
    out.resize(firstOut);
    return false;
}
template<class Read32>
inline std::vector<ImportStubInfo> scanImportTablesInRange(uint32_t begin, uint32_t end,
                                                            uint32_t ramSize, Read32 read32) {
    std::vector<ImportStubInfo> result, tableStubs;
    if (ramSize >= 0x10000000u) return result;
    uint64_t cursor = (uint64_t(begin) + 3u) & ~uint64_t{3};
    end = (std::min)(end, ramSize);
    while (cursor + 28 <= end && cursor + 28 <= ramSize) {
        const auto table = static_cast<uint32_t>(cursor);
        tableStubs.clear();
        if (readImportTableStubs(table, ramSize, read32, tableStubs)) {
            result.insert(result.end(), tableStubs.begin(), tableStubs.end());
            cursor = uint64_t(tableStubs.back().address) + 16; // include terminator
        } else cursor += 4;
    }
    return result;
}
inline void registerDiscoveredImportTable(uint32_t table, const std::vector<ImportStubInfo>& stubs) {
    bool first = false;
    {
        std::lock_guard guard(lock);
        bool seen = false;
        for (size_t i = 0; i < notedImportTableCount; ++i)
            if (notedImportTables[i] == table) { seen = true; break; }
        if (!seen && notedImportTableCount < notedImportTables.size()) {
            notedImportTables[notedImportTableCount++] = table;
            first = true;
        } else if (!seen) ++overflowCount;
    }
    for (const auto& info : stubs) {
        rememberStub(info.address, info.libLo, info.libHi, info.ordinal);
        if (first) emit(Kind::IopImportStub, info.libLo, info.libHi, info.ordinal,
                        info.version, info.address, RamImportModuleTag);
    }
}
inline void rememberStub(uint32_t address, uint32_t lo, uint32_t hi, uint32_t ordinal) {
    std::lock_guard guard(lock);
    const size_t start = (address * 2654435761u) % knownImportStubs.size();
    for (size_t n = 0; n < knownImportStubs.size(); ++n) {
        auto& slot = knownImportStubs[(start + n) % knownImportStubs.size()];
        if (slot.used && slot.address == address) {
            slot = {address, lo, hi, ordinal, true};
            return;
        }
        if (!slot.used) { slot = {address, lo, hi, ordinal, true}; return; }
    }
    ++overflowCount;
}
inline KnownImportStub knownStub(uint32_t address) {
    std::lock_guard guard(lock);
    const size_t start = (address * 2654435761u) % knownImportStubs.size();
    for (size_t n = 0; n < knownImportStubs.size(); ++n) {
        const auto& slot = knownImportStubs[(start + n) % knownImportStubs.size()];
        if (!slot.used) return {};
        if (slot.address == address) return slot;
    }
    return {};
}
inline ImportCallCacheEntry importCache(uint32_t callPc) {
    std::lock_guard guard(lock);
    auto entry = importCallCache[(callPc >> 2) % importCallCache.size()];
    return entry.callPc == callPc ? entry : ImportCallCacheEntry{};
}
inline void cacheImportCall(ImportCallCacheEntry entry) {
    std::lock_guard guard(lock);
    importCallCache[(entry.callPc >> 2) % importCallCache.size()] = entry;
}
inline void notePatchedStub(uint32_t lo, uint32_t hi, uint32_t ordinal, uint32_t address,
                            uint32_t pc, uint64_t step) {
    emitCounted(Kind::IopImportPatched, lo, hi, ordinal, address, pc, step);
}
inline void checkpoint(uint32_t tag, uint32_t frame = 0) {
    if (!active()) return;
    emit(Kind::Checkpoint, tag, frame);
    checkpointCount.fetch_add(1, std::memory_order_relaxed);
    lastCheckpointTag.store(tag, std::memory_order_relaxed);
    lastCheckpointFrame.store(frame, std::memory_order_relaxed);
    {
        std::lock_guard guard(lock);
        if (activeLocked()) statusLocked(false);
    }
    pollControl(0, true);
}
inline void pollControl(uint32_t retiredDelta, bool force) {
    if (!active()) return;
    const auto accumulated = pollInstructions.fetch_add(retiredDelta, std::memory_order_relaxed) + retiredDelta;
    if (!force && accumulated < 1000000) return;
    pollInstructions.store(0, std::memory_order_relaxed);
    if (stopPath.empty()) return;
    std::error_code ec;
    if (std::filesystem::exists(stopPath, ec) && !ec) {
        uint32_t expected = 0;
        closeReasonAtomic.compare_exchange_strong(expected, 2, std::memory_order_relaxed);
        closeTrace();
    }
}
inline void closeTrace() {
    {
        std::lock_guard guard(lock);
        if (closed || closing) return;
        closing = true;
        enabled.store(false, std::memory_order_seq_cst);
    }
    while (producers.load(std::memory_order_seq_cst) != 0) std::this_thread::yield();
    std::lock_guard guard(lock);
    if (file) {
        for (auto& e : dedup) {
            if (!e.used) continue;
            writeRecordLocked(static_cast<Kind>(e.kind), e.epoch, e.count, e.a, e.b, e.c, e.d,
                              e.pc, e.flags | CountFlag);
        }
        for (uint32_t i = 0; i < wordReads.size(); ++i) {
            const auto reads = wordReads[i].load(std::memory_order_relaxed);
            if (!reads) continue;
            writeRecordLocked(Kind::LowRamWordSummary, epoch, reads, i * 4,
                wordFirstByte[i].load(std::memory_order_relaxed),
                wordFirstWidth[i].load(std::memory_order_relaxed), 0,
                wordFirstPc[i].load(std::memory_order_relaxed),
                uint32_t(wordRbw[i].load(std::memory_order_relaxed)));
        }
        for (uint32_t i = 0; i < Rom0Blocks; ++i) {
            const auto count = rom0Blocks[i].count.load(std::memory_order_relaxed);
            if (count) writeRecordLocked(Kind::IopRomDataRead, epoch, count, i * 16,
                rom0Blocks[i].firstByte.load(std::memory_order_relaxed),
                rom0Blocks[i].width.load(std::memory_order_relaxed), 0,
                rom0Blocks[i].pc.load(std::memory_order_relaxed), CountFlag);
        }
        for (uint32_t i = 0; i < Rom1Blocks; ++i) {
            const auto count = rom1Blocks[i].count.load(std::memory_order_relaxed);
            if (count) writeRecordLocked(Kind::IopRom1Read, epoch, count, i * 16,
                rom1Blocks[i].firstByte.load(std::memory_order_relaxed),
                rom1Blocks[i].width.load(std::memory_order_relaxed), 1,
                rom1Blocks[i].pc.load(std::memory_order_relaxed), CountFlag);
        }
        const auto reads = stackReads.load(std::memory_order_relaxed);
        const auto writes = stackWrites.load(std::memory_order_relaxed);
        if (reads || writes) writeRecordLocked(Kind::LowRamStackSummary, epoch, 0,
            uint32_t(reads), uint32_t(writes), 0, 0, 0, 0);
        flushLocked();
        if (file && std::fflush(file) != 0) ++writeErrors;
        writeRecordLocked(Kind::SessionEnd, epoch, 0, uint32_t(overflowCount), 1,
                          uint32_t(writeErrors), closeReasonAtomic.load(std::memory_order_relaxed), 0, 0);
        flushLocked();
        if (file && std::fflush(file) != 0) ++writeErrors;
        if (file && std::fclose(file) != 0) ++writeErrors;
        file = nullptr;
    }
    closed = true;
    closing = false;
    statusLocked(true);
}
} // namespace drakengard::trace
