#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace drakengard {
inline void logEeSpawnGroups(const uint8_t* ram, uint32_t size, uint64_t call) {
    constexpr uint32_t base = 0x3475e0;
    constexpr uint32_t stride = 0x2090;
    constexpr unsigned groupCount = 48;
    constexpr uint64_t requiredSize = uint64_t(base) + uint64_t(groupCount - 1) * stride + 0x2040;

    if (!ram || size < requiredSize) return;

    struct Group {
        uint32_t count{}, flags{};
        std::array<uint32_t, 6> bounds{};
    };
    static std::array<Group, groupCount> previous{};
    static bool initialized = false;
    static unsigned extraLines = 0;
    static unsigned calls = 0;
    if (calls >= 256) return;
    ++calls;

    const auto word = [ram](uint32_t address) {
        uint32_t value;
        std::memcpy(&value, ram + address, sizeof(value));
        return value;
    };
    std::array<Group, groupCount> current{};
    for (unsigned i = 0; i < groupCount; ++i) {
        const uint32_t address = base + i * stride;
        auto& group = current[i];
        group.flags = word(address + 0x10);
        group.count = word(address + 0x14);
        for (unsigned axis = 0; axis < 3; ++axis) {
            group.bounds[axis] = word(address + 0x2030 + axis * 4); // lower XYZ
            group.bounds[axis + 3] = word(address + 0x2020 + axis * 4); // upper XYZ
        }
    }

    const auto populated = [](const Group& group) { return group.count >= 1 && group.count <= 32; };
    const auto appendGroup = [](std::ostringstream& out, uint64_t callIndex, unsigned index,
                                const Group& group, bool removal) {
        out << "[ee-spawn-groups] call=" << callIndex << " group=" << index;
        if (removal) out << " state=unpopulated";
        out << " count=" << group.count << " flags=0x" << std::hex << group.flags << std::dec;
        out << std::setprecision(9) << std::defaultfloat;
        for (unsigned axis = 0; axis < 6; ++axis) {
            float value;
            std::memcpy(&value, &group.bounds[axis], sizeof(value));
            if (axis == 0) out << " lo=(";
            else if (axis < 3) out << ',';
            else if (axis == 3) out << ") hi=(";
            else out << ',';
            out << value;
        }
        out << ")\n";
    };

    std::ostringstream out;
    if (!initialized) {
        unsigned populatedCount = 0;
        for (const auto& group : current) populatedCount += populated(group);
        out << "[ee-spawn-groups] call=" << call << " summary populated=" << populatedCount << '\n';
        for (unsigned i = 0; i < groupCount; ++i)
            if (populated(current[i])) appendGroup(out, call, i, current[i], false);
        previous = current;
        initialized = true;
    } else {
        for (unsigned i = 0; i < groupCount; ++i) {
            const auto& group = current[i];
            const auto& old = previous[i];
            if (group.count == old.count && group.flags == old.flags && group.bounds == old.bounds) continue;
            const bool wasPopulated = populated(old);
            previous[i] = group;
            const bool nowPopulated = populated(group);
            if ((!nowPopulated && !wasPopulated) || extraLines >= 256) continue;
            appendGroup(out, call, i, group, !nowPopulated);
            ++extraLines;
        }
    }
    const auto text = out.str();
    if (!text.empty()) std::cerr.write(text.data(), static_cast<std::streamsize>(text.size()));
}
}
