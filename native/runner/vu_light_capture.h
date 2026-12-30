#pragma once

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace drakengard {

// DRKLIT1 stores little-endian raw VU state and source bytes; only request() is UI-thread safe.
class VuLightCapture {
    static constexpr size_t maxBytes = 32u * 1024u * 1024u;
    static constexpr uint32_t maxBegins = 512;
    std::atomic<bool> requested_{};
    bool active_{};
    uint32_t begins_{};
    std::vector<uint8_t> bytes_;

    static void log(const char* text) noexcept {
        std::fprintf(stderr, "[vu-light-capture] %s\n", text);
    }
    void u32(uint32_t value) {
        for (unsigned i = 0; i < 4; ++i) bytes_.push_back(uint8_t(value >> (i * 8)));
    }
    void u64(uint64_t value) {
        u32(uint32_t(value));
        u32(uint32_t(value >> 32));
    }
    bool room(size_t payload) const noexcept {
        return payload <= maxBytes && bytes_.size() <= maxBytes - payload &&
               bytes_.size() + payload <= maxBytes - 8;
    }
    bool headerRecord(uint32_t type, uint32_t payload) {
        if (!room(payload)) return false;
        u32(type);
        u32(payload);
        return true;
    }
    void finish() noexcept {
        if (!active_) return;
        active_ = false;
        try {
            const char* directory = std::getenv("DRAKENGARD_FIELD_CAPTURE_DIR");
            if (!directory || !*directory) {
                log("failed: missing capture directory");
                bytes_.clear();
                return;
            }
            const std::filesystem::path dir(directory);
            std::filesystem::create_directories(dir);
            static uint64_t sequence = 0;
            for (unsigned attempt = 0; attempt < 1024; ++attempt) {
                const auto path = dir / ("vu-light-" + std::to_string(sequence++) + ".bin");
                std::FILE* out = std::fopen(path.string().c_str(), "wbx");
                if (!out) continue;
                const bool written = std::fwrite(bytes_.data(), 1, bytes_.size(), out) == bytes_.size() &&
                                     std::fflush(out) == 0;
                const bool closed = std::fclose(out) == 0;
                if (!written || !closed) {
                    std::error_code ignored;
                    std::filesystem::remove(path, ignored);
                    log("failed: writing output");
                } else {
                    std::fprintf(stderr, "[vu-light-capture] saved bytes=%zu begins=%u\n",
                                 bytes_.size(), begins_);
                }
                bytes_.clear();
                return;
            }
            log("failed: could not create unique output");
        } catch (...) {
            log("failed: publishing capture");
        }
        bytes_.clear();
    }

public:
    void request() noexcept { requested_.store(true, std::memory_order_release); }

    template<class State>
    void begin(const State& state, const uint8_t* code, uint32_t codeBytes,
               const uint8_t* data, uint32_t dataBytes, uint32_t maxCycles, bool resume) noexcept {
        try {
            const bool start = requested_.exchange(false, std::memory_order_acq_rel);
            if (start && active_) finish();
            if (start) {
                bytes_.clear();
                bytes_.reserve(maxBytes);
                bytes_.insert(bytes_.end(), {'D','R','K','L','I','T','1',0});
                active_ = true;
                begins_ = 0;
            }
            if (!active_) return;
            if (begins_ == maxBegins) {
                finish();
                return;
            }
            if (codeBytes > 16384 || dataBytes > 16384 ||
                (codeBytes && !code) || (dataBytes && !data)) {
                log("failed: invalid begin input");
                finish();
                return;
            }
            constexpr uint32_t stateBytes = 32u * 4u * 4u + 16u * 4u + 4u * 4u +
                3u * 4u + 5u * 4u + 8u + 11u * 4u;
            constexpr uint32_t fixed = 6u * 4u + stateBytes;
            const uint32_t payload = fixed + codeBytes + dataBytes;
            if (!headerRecord(1, payload)) { finish(); return; }
            u32(resume ? 1u : 0u); u32(maxCycles); u32(stateBytes); u32(codeBytes); u32(dataBytes); u32(0);
            for (const auto& reg : state.vf) for (float v : reg) u32(std::bit_cast<uint32_t>(v));
            for (int32_t v : state.vi) u32(uint32_t(v));
            for (float v : state.acc) u32(std::bit_cast<uint32_t>(v));
            u32(std::bit_cast<uint32_t>(state.q));
            u32(std::bit_cast<uint32_t>(state.p));
            u32(std::bit_cast<uint32_t>(state.i));
            u32(state.r); u32(state.pc); u32(state.mac); u32(state.clip); u32(state.status); u64(state.cycles);
            u32(state.ebit); u32(state.haltAfterDelaySlot); u32(state.dBitEnabled); u32(state.tBitEnabled);
            u32(state.stoppedByD); u32(state.stoppedByT); u32(state.top); u32(state.itop);
            u32(state.branchPending); u32(state.branchTarget); u32(state.branchDelay);
            if (codeBytes) bytes_.insert(bytes_.end(), code, code + codeBytes);
            if (dataBytes) bytes_.insert(bytes_.end(), data, data + dataBytes);
            ++begins_;
        } catch (...) {
            log("failed: capture aborted");
            finish();
        }
    }

    void kick(uint32_t pc, uint32_t address, const uint8_t* packet, uint32_t bytes) noexcept {
        if (!active_) return;
        try {
            if (bytes > 16384 || (bytes && !packet)) { log("failed: invalid kick input"); finish(); return; }
            if (!headerRecord(2, 8u + bytes)) { finish(); return; }
            u32(pc); u32(address);
            if (bytes) bytes_.insert(bytes_.end(), packet, packet + bytes);
        } catch (...) { log("failed: capture aborted"); finish(); }
    }

    template<class Reg>
    void unpack(uint32_t cmd, const Reg& regs, uint32_t addr,
                const uint8_t* data, uint32_t bytes) noexcept {
        if (!active_) return;
        try {
            if (bytes > 4096 || (bytes && !data)) { log("failed: invalid unpack input"); finish(); return; }
            if (!headerRecord(3, 13u * 4u + bytes)) { finish(); return; }
            u32(cmd); u32(addr); u32(regs.cycle); u32(regs.mode); u32(regs.mask);
            for (uint32_t v : regs.row) u32(v);
            for (uint32_t v : regs.col) u32(v);
            if (bytes) bytes_.insert(bytes_.end(), data, data + bytes);
        } catch (...) { log("failed: capture aborted"); finish(); }
    }
};

inline VuLightCapture vuLightCapture;

} // namespace drakengard
