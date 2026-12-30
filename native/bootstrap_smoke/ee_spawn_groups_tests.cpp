#include "ee_spawn_groups.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void put(std::vector<uint8_t>& ram, uint32_t address, uint32_t value) {
    std::memcpy(ram.data() + address, &value, sizeof(value));
}
void scalar(std::vector<uint8_t>& ram, uint32_t address, float value) {
    std::memcpy(ram.data() + address, &value, sizeof(value));
}
struct CerrCapture {
    std::ostringstream stream;
    std::streambuf* previous{std::cerr.rdbuf(stream.rdbuf())};
    ~CerrCapture() { std::cerr.rdbuf(previous); }
};
}

int main() {
    try {
        constexpr uint32_t base = 0x3475e0;
        constexpr uint32_t stride = 0x2090;
        constexpr uint32_t requiredSize = base + 47 * stride + 0x2040;
        std::vector<uint8_t> ram(requiredSize);
        CerrCapture captured;

        drakengard::logEeSpawnGroups(nullptr, requiredSize, 0);
        drakengard::logEeSpawnGroups(ram.data(), requiredSize - 1, 1);
        check(captured.stream.str().empty(), "Null or short RAM produced output");

        drakengard::logEeSpawnGroups(ram.data(), requiredSize, 10);
        auto output = captured.stream.str();
        check(output.find("[ee-spawn-groups] call=10 summary populated=0\n") != std::string::npos,
              "Missing empty first-invocation summary");
        check(output.find(" group=") == std::string::npos, "Empty groups were printed");

        constexpr unsigned target = 3;
        const uint32_t region = base + target * stride;
        put(ram, region + 0x14, 2);
        put(ram, region + 0x10, 3);
        scalar(ram, region + 0x2030, 1.0f);
        scalar(ram, region + 0x2034, 2.0f);
        scalar(ram, region + 0x2038, 3.0f);
        scalar(ram, region + 0x2020, 10.0f);
        scalar(ram, region + 0x2024, 20.0f);
        scalar(ram, region + 0x2028, 30.0f);
        drakengard::logEeSpawnGroups(ram.data(), requiredSize, 11);
        output = captured.stream.str();
        check(output.find("[ee-spawn-groups] call=11 group=3 count=2 flags=0x3 lo=(1,2,3) hi=(10,20,30)\n") != std::string::npos,
              "Populated group fields or XYZ bounds were logged incorrectly");

        const auto unchanged = captured.stream.str();
        drakengard::logEeSpawnGroups(ram.data(), requiredSize, 12);
        check(captured.stream.str() == unchanged, "Unchanged groups produced output");
        put(ram, region + 0x14, 4);
        put(ram, region + 0x10, 5);
        scalar(ram, region + 0x2030, 4.0f);
        drakengard::logEeSpawnGroups(ram.data(), requiredSize, 13);
        check(captured.stream.str().find("[ee-spawn-groups] call=13 group=3 count=4 flags=0x5 lo=(4,2,3)") != std::string::npos,
              "Changed count, flags, or bounds were not logged");
        put(ram, base + 7 * stride + 0x14, 0x10002);
        drakengard::logEeSpawnGroups(ram.data(), requiredSize, 14);
        check(captured.stream.str().find("call=14 group=7") == std::string::npos,
              "Out-of-range count was treated as populated");
        put(ram, region + 0x14, 0);
        drakengard::logEeSpawnGroups(ram.data(), requiredSize, 15);
        check(captured.stream.str().find("[ee-spawn-groups] call=15 group=3 state=unpopulated count=0") != std::string::npos,
              "Populated-to-empty transition was not logged");

        for (unsigned i = 0; i < 48; ++i) put(ram, base + i * stride + 0x14, 1);
        drakengard::logEeSpawnGroups(ram.data(), requiredSize, 16);
        for (unsigned pass = 0; pass < 6; ++pass) {
            for (unsigned i = 0; i < 48; ++i)
                scalar(ram, base + i * stride + 0x2030, static_cast<float>(pass + 1));
            drakengard::logEeSpawnGroups(ram.data(), requiredSize, 17 + pass);
        }
        for (unsigned i = 0; i < 48; ++i)
            scalar(ram, base + i * stride + 0x2030, 99.0f);
        drakengard::logEeSpawnGroups(ram.data(), requiredSize, 23);

        const auto all = captured.stream.str();
        const auto firstEnd = all.find('\n');
        check(firstEnd != std::string::npos, "Missing first summary line");
        const auto extra = all.substr(firstEnd + 1);
        const auto extraLines = static_cast<unsigned>(std::count(extra.begin(), extra.end(), '\n'));
        check(extraLines <= 256, "Extra group output exceeded its global line limit");
        std::cout << "PASS: empty summary, safe inputs, populated/change filtering, XYZ bounds, and output cap\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
