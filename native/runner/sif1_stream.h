#pragma once

#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#include <optional>
#include <utility>
#include <limits>

namespace drakengard {
class NativeSif1Stream {
public:
    struct Packet {
        uint32_t target{};
        uint32_t sourceEe{};
        std::vector<uint8_t> bytes;
    };

    void append(uint32_t eePhysAddr, const uint8_t* data, size_t size) {
        const auto maxAddress = std::numeric_limits<uint32_t>::max();
        if ((size && !data) || size > MaxBufferedBytes - m_stream.size() ||
            eePhysAddr > maxAddress || size > maxAddress - eePhysAddr) {
            reset();
            throw std::runtime_error("Invalid or oversized SIF1 stream input");
        }
        if (size) m_stream.insert(m_stream.end(), data, data + size);
        m_sourceAtByte.reserve(m_sourceAtByte.size() + size);
        for (size_t i = 0; i < size; ++i)
            m_sourceAtByte.push_back(eePhysAddr + static_cast<uint32_t>(i));
    }

    // Emit every completed nonempty descriptor, terminal or not. Empty terminal
    // descriptors emit a zero-byte packet; empty nonterminal ones are consumed.
    // A malformed descriptor clears all buffered/parser state before throwing.
    std::optional<Packet> next() {
        while (m_stream.size() >= QuantumBytes) {
            uint8_t quantum[QuantumBytes]{};
            std::memcpy(quantum, m_stream.data(), QuantumBytes);
            const uint32_t quantumSource = m_sourceAtByte.front();
            m_stream.erase(m_stream.begin(), m_stream.begin() + QuantumBytes);
            m_sourceAtByte.erase(m_sourceAtByte.begin(), m_sourceAtByte.begin() + QuantumBytes);

            if (!m_remainingQuanta) {
                const uint32_t tag = word(quantum);
                const uint32_t count = word(quantum + 4);
                const uint32_t target = tag & 0x00ffffffu;
                const uint64_t payloadBytes = uint64_t(count) * 4u;
                if ((tag & 0x3f000000u) || (count & ~0xffffcu) || (target & 3u) ||
                    target >= IopRamBytes || payloadBytes > IopRamBytes - target) {
                    reset();
                    throw std::runtime_error("Invalid SIF1 quantum descriptor");
                }
                m_target = target;
                m_remainingQuanta = count / 4u;
                m_terminal = (tag & 0xc0000000u) != 0;
                m_packet.clear();
                m_packetSource = quantumSource;
                if (!m_remainingQuanta && m_terminal)
                    return finishPacket();
                if (!m_remainingQuanta) clearPacketState();
                continue;
            }

            if (m_packet.empty()) m_packetSource = quantumSource;
            m_packet.insert(m_packet.end(), quantum, quantum + QuantumBytes);
            --m_remainingQuanta;
            if (!m_remainingQuanta) {
                if (m_terminal || !m_packet.empty()) return finishPacket();
                clearPacketState();
            }
        }
        return std::nullopt;
    }

    void reset() {
        m_stream.clear();
        m_sourceAtByte.clear();
        clearPacketState();
    }

private:
    static constexpr size_t QuantumBytes = 16;
    static constexpr size_t MaxBufferedBytes = 4u * 1024u * 1024u;
    static constexpr uint32_t IopRamBytes = 2u * 1024u * 1024u;
    std::vector<uint8_t> m_stream;
    std::vector<uint32_t> m_sourceAtByte;
    std::vector<uint8_t> m_packet;
    uint32_t m_target{}, m_packetSource{}, m_remainingQuanta{};
    bool m_terminal{};

    static uint32_t word(const uint8_t* p) {
        return uint32_t(p[0]) | uint32_t(p[1]) << 8 |
               uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
    }
    void clearPacketState() {
        m_packet.clear();
        m_target = m_packetSource = m_remainingQuanta = 0;
        m_terminal = false;
    }
    std::optional<Packet> finishPacket() {
        // A zero-byte packet uses the EE source address of its header quantum.
        Packet result{m_target, m_packetSource, std::move(m_packet)};
        clearPacketState();
        return result;
    }
};
}
