#pragma once

#include "../iop_probe/spu_adpcm.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace drakengard {
// shortcut: flatten uploads as one 44.1 kHz mono stream; replace when voice/playback fields are decoded.
struct EzSoundUpload {
    uint32_t state{}, source{}, destination{}, size{};
};

inline bool parseEzSoundUpload(std::span<const uint8_t> request, EzSoundUpload& upload) noexcept {
    if (request.size() < 0x14) return false;
    const auto word=[&](size_t offset) {
        return uint32_t(request[offset]) | uint32_t(request[offset+1])<<8 |
               uint32_t(request[offset+2])<<16 | uint32_t(request[offset+3])<<24;
    };
    upload={word(4),word(8),word(12),word(16)};
    return upload.state>=1 && upload.state<=9 && upload.size && upload.size<=0x10000u &&
           !(upload.size & 15u);
}

class EzSoundAudioProducer {
    static constexpr size_t SpuRamBytes = 2 * 1024 * 1024;
    static constexpr size_t PcmCapacity = 1 << 20;
    static constexpr uint64_t EeCyclesPerSecond = 294'912'000;
    static constexpr uint64_t OutputRate = 48'000;
    static constexpr uint64_t SourceRate = 44'100;

    std::vector<uint8_t> spuRam_;
    std::vector<int16_t> pcm_;
    SpuAdpcmDecoder decoder_;
    uint64_t writtenSamples_{}, sourcePhase_{}, lastCycle_{}, cycleRemainder_{};
    uint32_t previousUploadEnd_{};
    bool haveCycle_{}, haveUpload_{};
    uint64_t calls_{}, uploadCalls_{}, decodedFrames_{}, decodedSamples_{}, nonzeroSamples_{};
    uint64_t droppedSamples_{}, underruns_{};

public:
    void reset() noexcept {
        std::vector<uint8_t>().swap(spuRam_);
        std::vector<int16_t>().swap(pcm_);
        decoder_.reset();
        writtenSamples_ = sourcePhase_ = lastCycle_ = cycleRemainder_ = 0;
        previousUploadEnd_ = 0;
        haveCycle_ = haveUpload_ = false;
        calls_ = uploadCalls_ = decodedFrames_ = decodedSamples_ = nonzeroSamples_ = 0;
        droppedSamples_ = underruns_ = 0;
    }

    void noteRpcCall() noexcept { ++calls_; }

    bool upload(uint32_t state, uint32_t destination, std::span<const uint8_t> bytes) {
        if (state < 1 || state > 9 || bytes.empty() || (bytes.size() & 15) ||
            destination > SpuRamBytes || bytes.size() > SpuRamBytes - destination)
            return false;
        if (spuRam_.empty()) {
            spuRam_.resize(SpuRamBytes);
            pcm_.resize(PcmCapacity);
        }
        ++uploadCalls_;
        auto target = spuRam_.begin() + destination;
        if (std::equal(bytes.begin(), bytes.end(), target)) return true;
        std::copy(bytes.begin(), bytes.end(), target);

        if (!haveUpload_ || destination != previousUploadEnd_) decoder_.reset();
        haveUpload_ = true;
        previousUploadEnd_ = destination + static_cast<uint32_t>(bytes.size());
        for (size_t offset = 0; offset < bytes.size(); offset += 16) {
            std::array<uint16_t, 8> block{};
            for (size_t word = 0; word < block.size(); ++word)
                block[word] = uint16_t(bytes[offset + word * 2]) |
                              uint16_t(bytes[offset + word * 2 + 1]) << 8;
            const auto decoded = decoder_.decode(block);
            if (!decoded) {
                decoder_.reset();
                continue;
            }
            ++decodedFrames_;
            decodedSamples_ += decoded->size();
            for (int16_t sample : *decoded) {
                nonzeroSamples_ += sample != 0;
                const uint64_t consumed = sourcePhase_ / OutputRate;
                if (writtenSamples_ - consumed >= PcmCapacity) {
                    ++droppedSamples_;
                    continue;
                }
                pcm_[writtenSamples_++ & (PcmCapacity - 1)] = sample;
            }
        }
        return true;
    }

    template<class Sink>
    void advance(uint64_t eeCycle, Sink&& sink) {
        if (!haveCycle_) {
            lastCycle_ = eeCycle;
            haveCycle_ = true;
            return;
        }
        if (eeCycle < lastCycle_) {
            lastCycle_ = eeCycle;
            cycleRemainder_ = 0;
            return;
        }
        const uint64_t elapsed = eeCycle - lastCycle_;
        lastCycle_ = eeCycle;
        const uint64_t wholeSeconds = elapsed / EeCyclesPerSecond;
        const uint64_t partialCycles = elapsed % EeCyclesPerSecond;
        const uint64_t outputFrames = wholeSeconds * OutputRate +
            (partialCycles * OutputRate + cycleRemainder_) / EeCyclesPerSecond;
        cycleRemainder_ = (partialCycles * OutputRate + cycleRemainder_) % EeCyclesPerSecond;
        if (outputFrames > 1'000'000) {
            underruns_ += outputFrames - 1'000'000;
        }
        const uint64_t frames = std::min<uint64_t>(outputFrames, 1'000'000);
        for (uint64_t frame = 0; frame < frames; ++frame) {
            const uint64_t index = sourcePhase_ / OutputRate;
            if (index >= writtenSamples_) {
                if (haveUpload_) ++underruns_;
                continue;
            }
            const uint64_t nextIndex = std::min(index + 1, writtenSamples_ - 1);
            const int32_t first = pcm_[index & (PcmCapacity - 1)];
            const int32_t second = pcm_[nextIndex & (PcmCapacity - 1)];
            const int32_t sample = first + int32_t((int64_t(second - first) *
                int64_t(sourcePhase_ % OutputRate)) / int64_t(OutputRate));
            sink({sample, sample});
            sourcePhase_ += SourceRate;
        }
    }

    uint64_t calls() const noexcept { return calls_; }
    uint64_t uploadCalls() const noexcept { return uploadCalls_; }
    uint64_t decodedFrames() const noexcept { return decodedFrames_; }
    uint64_t decodedSamples() const noexcept { return decodedSamples_; }
    uint64_t nonzeroSamples() const noexcept { return nonzeroSamples_; }
    uint64_t droppedSamples() const noexcept { return droppedSamples_; }
    uint64_t underruns() const noexcept { return underruns_; }
    uint32_t activeStreams() const noexcept {
        return sourcePhase_ / OutputRate < writtenSamples_ ? 1u : 0u;
    }
};
} // namespace drakengard
