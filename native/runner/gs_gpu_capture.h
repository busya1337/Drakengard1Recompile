#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace drakengard {

// gpu-<endFrame>.bin (all integers little-endian): "DRKGPU1\0", u32 version,
// u64 endFrame, u32 submitCount, u32 VRAM size, 4 MiB VRAM, then per-submit
// u32 commandCount and each command's u32 wordCount + u32 words, followed by
// u32 uploadCount and each upload's u64 commandIndex, eight u64 page words,
// u32 snapshotSize, and snapshot bytes.
class GsGpuCapture {
    static constexpr size_t vramSize = 4194304;
    static constexpr size_t maxBytes = 64 * 1024 * 1024;
    static constexpr size_t maxSubmits = 256;

    struct Upload {
        uint64_t commandIndex{};
        std::array<uint64_t, 8> pages{};
        std::vector<uint8_t> snapshot;
    };
    struct Submission {
        std::vector<std::array<uint32_t, 320>> commands;
        std::vector<Upload> uploads;
    };

    std::atomic<bool> requested_{}, markerRequested_{};
    std::atomic<size_t> requestedMarkerIndex_{};
    bool waiting_{}, capturing_{};
    uint64_t startFrame_{};
    size_t encodedBytes_{};
    std::vector<uint8_t> vram_;
    std::vector<Submission> submissions_;

    static bool addSize(size_t& total, size_t amount) noexcept {
        if (amount > maxBytes - total) return false;
        total += amount;
        return true;
    }
    static void log(const char* message) noexcept {
        std::fprintf(stderr, "[gs-gpu-capture] %s\n", message);
    }
    void discard(const char* reason) noexcept {
        log(reason);
        clearCapture();
    }
    static bool marker(const auto& command) {
        return command.size() > 27 && uint32_t(command[27]) == 0xffffffffu;
    }
    static uint64_t frame(const auto& command) {
        return uint64_t(uint32_t(command[4])) | (uint64_t(uint32_t(command[5])) << 32);
    }
    void clearCapture() noexcept {
        waiting_ = capturing_ = false;
        startFrame_ = 0;
        encodedBytes_ = 0;
        std::vector<uint8_t>().swap(vram_);
        std::vector<Submission>().swap(submissions_);
    }
    static void writeU32(std::ofstream& out, uint32_t value) {
        char bytes[4];
        for (unsigned i = 0; i < 4; ++i) bytes[i] = char(value >> (i * 8));
        out.write(bytes, sizeof(bytes));
    }
    static void writeU64(std::ofstream& out, uint64_t value) {
        char bytes[8];
        for (unsigned i = 0; i < 8; ++i) bytes[i] = char(value >> (i * 8));
        out.write(bytes, sizeof(bytes));
    }
    bool writeFile(uint64_t endFrame) {
        const char* directory = std::getenv("DRAKENGARD_FIELD_CAPTURE_DIR");
        if (!directory || !*directory) {
            log("failed: missing capture directory");
            return false;
        }
        const std::filesystem::path dir(directory);
        std::filesystem::create_directories(dir);
        auto path = dir / ("gpu-" + std::to_string(endFrame) + ".bin");
        auto temporary = path;
        temporary += ".tmp";
        if (std::filesystem::exists(path) || std::filesystem::exists(temporary)) {
            log("failed: output exists; not overwriting");
            return false;
        }

        {
            std::ofstream out(temporary, std::ios::binary);
            if (!out) {
                log("failed: could not open output");
                return false;
            }
            out.write("DRKGPU1\0", 8);
            writeU32(out, 1);
            writeU64(out, endFrame);
            writeU32(out, static_cast<uint32_t>(submissions_.size()));
            writeU32(out, static_cast<uint32_t>(vram_.size()));
            out.write(reinterpret_cast<const char*>(vram_.data()), static_cast<std::streamsize>(vram_.size()));
            for (const auto& submission : submissions_) {
                writeU32(out, static_cast<uint32_t>(submission.commands.size()));
                for (const auto& command : submission.commands) {
                    writeU32(out, 320);
                    if constexpr (std::endian::native == std::endian::little) {
                        out.write(reinterpret_cast<const char*>(command.data()),
                                  command.size() * sizeof(uint32_t));
                    } else {
                        for (uint32_t word : command) writeU32(out, word);
                    }
                }
                writeU32(out, static_cast<uint32_t>(submission.uploads.size()));
                for (const auto& upload : submission.uploads) {
                    writeU64(out, upload.commandIndex);
                    for (uint64_t pages : upload.pages) writeU64(out, pages);
                    writeU32(out, static_cast<uint32_t>(upload.snapshot.size()));
                    out.write(reinterpret_cast<const char*>(upload.snapshot.data()),
                              static_cast<std::streamsize>(upload.snapshot.size()));
                }
            }
            out.close();
            if (!out) {
                std::error_code ignored;
                std::filesystem::remove(temporary, ignored);
                log("failed: writing output");
                return false;
            }
        }

        // A hard link publishes atomically and fails rather than replacing an existing capture.
        std::error_code linkError;
        std::filesystem::create_hard_link(temporary, path, linkError);
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        if (linkError) {
            log("failed: publishing output");
            return false;
        }
        std::fprintf(stderr, "[gs-gpu-capture] saved frame=%llu bytes=%zu submits=%zu\n",
                     static_cast<unsigned long long>(endFrame), encodedBytes_, submissions_.size());
        return true;
    }

public:
    void request() noexcept { requested_.store(true, std::memory_order_release); }
    // The GS owner queues this before submit; index selects the marker, not a command slice.
    void requestAtMarker(size_t index) noexcept {
        requestedMarkerIndex_.store(index, std::memory_order_relaxed);
        markerRequested_.store(true, std::memory_order_release);
    }

    // Called on the GPU thread when storage is invalidated; a pending F8 request is retained.
    void reset() noexcept { clearCapture(); }

    template<class Commands, class Events, class Snapshot>
    void submit(const Commands& commands, const Events& events, Snapshot&& snapshot) noexcept {
        try {
            bool exactStarting = false;
            size_t startMarker = commands.size();
            if (markerRequested_.exchange(false, std::memory_order_acq_rel)) {
                const size_t index = requestedMarkerIndex_.load(std::memory_order_relaxed);
                clearCapture();
                if (index >= commands.size() || !marker(commands[index])) {
                    discard("failed: requested marker index is invalid");
                    return;
                }
                startMarker = index;
                exactStarting = true;
            } else {
                bool request = true;
                if (requested_.compare_exchange_strong(request, false, std::memory_order_acq_rel,
                                                       std::memory_order_relaxed)) {
                    clearCapture();
                    waiting_ = true;
                }
            }
            if (!exactStarting && !waiting_ && !capturing_) return;

            if (waiting_ && !exactStarting) {
                for (size_t i = 0; i < commands.size(); ++i) {
                    if (marker(commands[i])) {
                        startMarker = i;
                        break;
                    }
                }
            }
            const bool starting = exactStarting || (waiting_ && startMarker != commands.size());
            if (waiting_ && !starting) return;
            if (!starting && !capturing_) return;

            const uint64_t captureStartFrame = starting ? frame(commands[startMarker]) : startFrame_;
            bool ended = false;
            uint64_t endFrame = 0;
            const size_t markerSearchStart = starting ? startMarker + 1 : 0;
            for (size_t i = markerSearchStart; i < commands.size(); ++i) {
                if (marker(commands[i]) && frame(commands[i]) != captureStartFrame) {
                    ended = true;
                    endFrame = frame(commands[i]);
                    break;
                }
            }

            if (submissions_.size() == maxSubmits) {
                discard("limit: submit count exceeded");
                return;
            }
            if (commands.size() > UINT32_MAX || events.size() > UINT32_MAX) {
                discard("limit: record count exceeded");
                return;
            }
            size_t added = 8; // command and upload counts
            for (const auto& command : commands) {
                if (command.size() != 320) {
                    discard("failed: unexpected command width");
                    return;
                }
                if (command.size() > maxBytes / sizeof(uint32_t) ||
                    !addSize(added, 4) || !addSize(added, command.size() * sizeof(uint32_t))) {
                    discard("limit: capture size exceeded");
                    return;
                }
            }
            for (const auto& event : events) {
                if (event.snapshot.size() > UINT32_MAX ||
                    !addSize(added, 76) || !addSize(added, event.snapshot.size())) {
                    discard("limit: capture size exceeded");
                    return;
                }
            }
            size_t total = starting ? 28 + vramSize : encodedBytes_;
            if (!addSize(total, added)) {
                discard("limit: capture size exceeded");
                return;
            }

            if (starting) {
                vram_.resize(vramSize);
                snapshot(vram_.data());
                encodedBytes_ = 28 + vramSize;
            }

            Submission retained;
            retained.commands.reserve(commands.size());
            for (const auto& command : commands) {
                auto& copy = retained.commands.emplace_back();
                std::copy(command.begin(), command.end(), copy.begin());
            }
            retained.uploads.reserve(events.size());
            for (const auto& event : events) {
                Upload upload;
                upload.commandIndex = static_cast<uint64_t>(event.commandIndex);
                for (size_t page = 0; page < 512; ++page)
                    if (event.pages.test(page)) upload.pages[page / 64] |= uint64_t(1) << (page % 64);
                upload.snapshot.assign(event.snapshot.begin(), event.snapshot.end());
                retained.uploads.push_back(std::move(upload));
            }
            submissions_.push_back(std::move(retained));
            encodedBytes_ += added;
            waiting_ = false;
            capturing_ = true;
            if (starting) startFrame_ = captureStartFrame;

            if (ended) {
                writeFile(endFrame);
                clearCapture();
            } else if (submissions_.size() == maxSubmits) {
                discard("limit: submit count reached before next marker");
            }
        } catch (...) {
            discard("failed: capture aborted");
        }
    }
};

inline GsGpuCapture gsGpuCapture;

} // namespace drakengard
