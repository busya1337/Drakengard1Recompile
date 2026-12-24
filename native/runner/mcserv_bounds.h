#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>

namespace drakengard {
template<class ValidEe>
void validateMcservRequest(uint32_t function, std::span<const uint8_t> request, uint32_t source, ValidEe validEe) {
    if (request.size() && (!source || !validEe(source, request.size())))
        throw std::runtime_error("Invalid MCSERV request buffer range");
    if (function == 0xFE || function == 0x70) return;

    const auto readLe32 = [&request](size_t offset) {
        return uint32_t(request[offset]) | (uint32_t(request[offset + 1]) << 8) |
            (uint32_t(request[offset + 2]) << 16) | (uint32_t(request[offset + 3]) << 24);
    };
    const bool name = function == 0x02 || function == 0x0C || function == 0x0D ||
        function == 0x0E || function == 0x0F || function == 0x12 ||
        function == 0x71 || function == 0x76 || function == 0x79 || function == 0x7B || function == 0x7C;
    if (name) {
        if (request.size() < 1044 || source > UINT32_MAX - 20u || !validEe(source + 20u, 1024u))
            throw std::runtime_error("Invalid MCSERV name parameter range");
        if (function == 0x0D || function == 0x76) {
            const int32_t maxEntries = static_cast<int32_t>(readLe32(12));
            const uint32_t tableAddress = readLe32(16);
            if (maxEntries > 0 && tableAddress) {
                const uint64_t bytes = uint64_t(maxEntries) * 64u;
                if (bytes > 0x02000000u || !validEe(tableAddress, static_cast<size_t>(bytes)))
                    throw std::runtime_error("Invalid MCSERV GetDir table range");
            }
        } else if ((function == 0x0C || function == 0x7B) && readLe32(16) &&
                   !validEe(readLe32(16), 1024u)) {
            throw std::runtime_error("Invalid MCSERV ChDir output range");
        }
        return;
    }

    const bool newer = function == 0x01 || function == 0x03 || function == 0x04 ||
        function == 0x05 || function == 0x06 || function == 0x0A || function == 0x10 ||
        function == 0x11 || function == 0x14 || function == 0x15;
    const bool older = function == 0x72 || function == 0x73 || function == 0x74 ||
        function == 0x75 || function == 0x77 || function == 0x78 || function == 0x7A || function == 0x80;
    if (!newer && !older) return;
    if (request.size() < 48) throw std::runtime_error("Invalid MCSERV descriptor parameter range");
    const bool getInfo = function == 0x01 || function == 0x78;
    const bool read = function == 0x05 || function == 0x73;
    const bool write = function == 0x06 || function == 0x74;
    const uint32_t param = readLe32(28);
    if ((getInfo || read) && param && !validEe(param, newer ? 192u : 64u))
        throw std::runtime_error("Invalid MCSERV end-parameter range");
    const int32_t size = static_cast<int32_t>(readLe32(12));
    if ((read || write) && size > 0) {
        const uint32_t buffer = readLe32(24);
        if (!buffer || !validEe(buffer, static_cast<size_t>(size)))
            throw std::runtime_error("Invalid MCSERV transfer buffer range");
    }
}
}
