#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <ostream>
#include <span>
#include <utility>
#include <vector>

namespace drakengard {
inline constexpr size_t EzSoundDiagnosticWordLimit = 16;
inline constexpr size_t EzSoundDiagnosticChangedWordLimit = 8;

inline uint32_t ezSoundRpcWord(std::span<const uint8_t> bytes, size_t wordIndex) {
    if (wordIndex > bytes.size() / 4) return 0;
    const size_t offset = wordIndex * 4;
    uint32_t value = 0;
    for (size_t byte = 0; byte < 4 && offset + byte < bytes.size(); ++byte)
        value |= uint32_t(bytes[offset + byte]) << (byte * 8);
    return value;
}

inline void writeEzSoundRpcWordSummary(std::ostream& out, std::span<const uint8_t> bytes,
                                       std::span<const uint8_t> previous) {
    out << "words=[";
    const size_t words = std::min(bytes.size() / 4 + (bytes.size() % 4 != 0),
                                  EzSoundDiagnosticWordLimit);
    for (size_t i = 0; i < words; ++i) {
        if (i) out << ',';
        out << std::hex << i * 4 << ':' << ezSoundRpcWord(bytes, i);
    }
    out << "] changed=[";
    size_t changed = 0;
    for (size_t i = 0; i < words && changed < EzSoundDiagnosticChangedWordLimit; ++i) {
        if (previous.size() >= std::min(bytes.size(), (i + 1) * 4) &&
            ezSoundRpcWord(bytes, i) == ezSoundRpcWord(previous, i)) continue;
        if (changed++) out << ',';
        out << std::hex << i * 4 << ':' << ezSoundRpcWord(bytes, i);
    }
    out << std::dec << ']';
}

inline bool ezSoundLooksLikeRamAddress(uint32_t value) {
    return (value >= 0x1000u && value < 0x02000000u) ||
           (value >= 0x20001000u && value < 0x22000000u) ||
           (value >= 0x80001000u && value < 0x82000000u) ||
           (value >= 0xa0001000u && value < 0xa2000000u);
}

inline void writeEzSoundRpcBufferSummary(std::ostream& out, std::span<const uint8_t> bytes,
                                         std::span<const uint8_t> previous) {
    constexpr uint64_t FnvOffset = 14695981039346656037ull;
    constexpr uint64_t FnvPrime = 1099511628211ull;
    uint64_t hash = FnvOffset;
    for (uint8_t byte : bytes) hash = (hash ^ byte) * FnvPrime;

    const size_t words = bytes.size() / 4 + (bytes.size() % 4 != 0);
    std::array<size_t, 16> highNibbles{};
    std::map<uint32_t, size_t> frequencies;
    std::vector<size_t> pointerWords, risingWords;
    size_t nonzeroWords = 0, changedWords = 0, rangeCount = 0;
    size_t pointerCount = 0, risingCount = 0;
    uint32_t minimum = UINT32_MAX, maximum = 0;
    std::vector<std::pair<size_t, size_t>> ranges;
    bool inRange = false;
    size_t rangeStart = 0;

    for (size_t i = 0; i <= words; ++i) {
        const uint32_t value = i < words ? ezSoundRpcWord(bytes, i) : 0;
        if (value) {
            ++nonzeroWords;
            minimum = std::min(minimum, value);
            maximum = std::max(maximum, value);
            ++highNibbles[value >> 28];
            ++frequencies[value];
            if (ezSoundLooksLikeRamAddress(value)) {
                ++pointerCount;
                if (pointerWords.size() < 32) pointerWords.push_back(i);
            }
            if (!inRange) {
                rangeStart = i;
                inRange = true;
            }
        } else if (inRange) {
            if (ranges.size() < 32) ranges.emplace_back(rangeStart * 4, std::min(i * 4, bytes.size()));
            ++rangeCount;
            inRange = false;
        }
        if (i == words || previous.size() < std::min(bytes.size(), (i + 1) * 4)) continue;
        const uint32_t old = ezSoundRpcWord(previous, i);
        if (old != value) {
            ++changedWords;
            if (value > old && value - old <= 0x100000u) {
                ++risingCount;
                if (risingWords.size() < 32) risingWords.push_back(i);
            }
        }
    }

    std::vector<std::pair<uint32_t, size_t>> common(frequencies.begin(), frequencies.end());
    std::sort(common.begin(), common.end(), [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    if (common.size() > 8) common.resize(8);

    out << std::hex << "bytes=0x" << bytes.size() << " fnv1a64=0x" << hash
        << std::dec << " nonzero_words=" << nonzeroWords << " min=";
    if (nonzeroWords) out << "0x" << std::hex << minimum << std::dec;
    else out << "none";
    out << " max=";
    if (nonzeroWords) out << "0x" << std::hex << maximum << std::dec;
    else out << "none";
    out << " changed_words=" << changedWords << " ranges=" << rangeCount << " [";
    for (size_t i = 0; i < ranges.size(); ++i) {
        if (i) out << ',';
        out << std::hex << "0x" << ranges[i].first << "..0x" << ranges[i].second << std::dec;
    }
    if (rangeCount > ranges.size()) out << ",...";
    out << "] hi4=[";
    bool first = true;
    for (size_t i = 0; i < highNibbles.size(); ++i) {
        if (!highNibbles[i]) continue;
        if (!first) out << ',';
        first = false;
        out << std::hex << i << std::dec << ':' << highNibbles[i];
    }
    out << "] common=[";
    for (size_t i = 0; i < common.size(); ++i) {
        if (i) out << ',';
        out << std::hex << "0x" << common[i].first << std::dec << ':' << common[i].second;
    }
    out << "] ram_address_candidates=[";
    for (size_t i = 0; i < pointerWords.size(); ++i) {
        if (i) out << ',';
        const size_t word = pointerWords[i];
        out << std::hex << "0x" << word * 4 << ":0x" << ezSoundRpcWord(bytes, word);
    }
    if (pointerCount > pointerWords.size()) out << ",...";
    out << "] rising=" << std::dec << risingCount << " [";
    for (size_t i = 0; i < risingWords.size(); ++i) {
        if (i) out << ',';
        const size_t word = risingWords[i];
        out << std::hex << "0x" << word * 4 << ":0x" << ezSoundRpcWord(previous, word)
            << "->0x" << ezSoundRpcWord(bytes, word);
    }
    if (risingCount > risingWords.size()) out << ",...";
    out << std::dec << ']';
}

inline bool handleEzSoundRpc(uint32_t function, std::span<const uint8_t> request,
                             std::span<uint8_t> response) {
    if (function > 1) return false;
    if (function == 0 && request.size() >= 8 && response.size() >= 4)
        std::copy_n(request.begin() + 4, 4, response.begin());
    return true;
}
}
