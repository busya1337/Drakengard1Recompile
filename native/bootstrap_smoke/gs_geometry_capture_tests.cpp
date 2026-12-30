#include "vu_light_capture.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

void setEnv(const char* name, const char* value) {
#ifdef _WIN32
    if (_putenv_s(name, value ? value : "") != 0)
        throw std::runtime_error("Unable to set capture environment");
#else
    const int result = value ? setenv(name, value, 1) : unsetenv(name);
    if (result != 0)
        throw std::runtime_error("Unable to set capture environment");
#endif
}

class CaptureEnvironment {
    std::optional<std::string> previous;

public:
    explicit CaptureEnvironment(const std::filesystem::path& directory) {
        if (const char* value = std::getenv("DRAKENGARD_FIELD_CAPTURE_DIR"))
            previous = value;
        const auto text = directory.string();
        setEnv("DRAKENGARD_FIELD_CAPTURE_DIR", text.c_str());
    }

    ~CaptureEnvironment() {
        try {
            setEnv("DRAKENGARD_FIELD_CAPTURE_DIR", previous ? previous->c_str() : nullptr);
        } catch (...) {
        }
    }
};

class TempDirectory {
public:
    std::filesystem::path path;

    TempDirectory() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        for (unsigned attempt = 0; attempt < 100; ++attempt) {
            path = std::filesystem::temp_directory_path() /
                   ("drakengard-vu-light-capture-" + std::to_string(stamp) + "-" +
                    std::to_string(attempt));
            std::error_code error;
            if (std::filesystem::create_directory(path, error))
                return;
            if (error && error != std::errc::file_exists)
                throw std::filesystem::filesystem_error("create temporary capture directory", path, error);
        }
        throw std::runtime_error("Unable to create unique capture directory");
    }

    ~TempDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

std::vector<uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    check(static_cast<bool>(input), "Capture output could not be opened");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void appendU32(std::vector<uint8_t>& out, uint32_t value) {
    for (unsigned byte = 0; byte < 4; ++byte)
        out.push_back(static_cast<uint8_t>(value >> (byte * 8)));
}

void appendRecord(std::vector<uint8_t>& out, uint32_t type, const std::vector<uint8_t>& payload) {
    appendU32(out, type);
    appendU32(out, static_cast<uint32_t>(payload.size()));
    out.insert(out.end(), payload.begin(), payload.end());
}

struct VU1State {
    float vf[32][4]{};
    int32_t vi[16]{};
    float acc[4]{};
    float q{}, p{}, i{};
    uint32_t r{}, pc{}, mac{}, clip{}, status{};
    uint64_t cycles{};
    bool ebit{}, haltAfterDelaySlot{}, dBitEnabled{}, tBitEnabled{}, stoppedByD{}, stoppedByT{};
    uint32_t top{}, itop{};
    bool branchPending{};
    uint32_t branchTarget{}, branchDelay{};
};

struct Reg {
    uint32_t cycle{}, mode{}, mask{}, row[4]{}, col[4]{};
};

void appendState(std::vector<uint8_t>& out, const VU1State& state) {
    for (const auto& reg : state.vf)
        for (float value : reg)
            appendU32(out, static_cast<uint32_t>(*reinterpret_cast<const uint32_t*>(&value)));
    for (int32_t value : state.vi)
        appendU32(out, static_cast<uint32_t>(value));
    for (float value : state.acc)
        appendU32(out, static_cast<uint32_t>(*reinterpret_cast<const uint32_t*>(&value)));
    for (float value : {state.q, state.p, state.i})
        appendU32(out, static_cast<uint32_t>(*reinterpret_cast<const uint32_t*>(&value)));
    for (uint32_t value : {state.r, state.pc, state.mac, state.clip, state.status,
                           static_cast<uint32_t>(state.cycles), static_cast<uint32_t>(state.cycles >> 32),
                           static_cast<uint32_t>(state.ebit), static_cast<uint32_t>(state.haltAfterDelaySlot),
                           static_cast<uint32_t>(state.dBitEnabled), static_cast<uint32_t>(state.tBitEnabled),
                           static_cast<uint32_t>(state.stoppedByD), static_cast<uint32_t>(state.stoppedByT),
                           static_cast<uint32_t>(state.top), static_cast<uint32_t>(state.itop),
                           static_cast<uint32_t>(state.branchPending), static_cast<uint32_t>(state.branchTarget),
                           static_cast<uint32_t>(state.branchDelay)})
        appendU32(out, value);
}

VU1State makeState(uint32_t seed) {
    VU1State state{};
    for (unsigned reg = 0; reg < 32; ++reg)
        for (unsigned lane = 0; lane < 4; ++lane)
            state.vf[reg][lane] = static_cast<float>(seed + reg * 4 + lane) + 0.25f;
    for (unsigned n = 0; n < 16; ++n)
        state.vi[n] = static_cast<int32_t>(seed + n * 3);
    for (unsigned n = 0; n < 4; ++n)
        state.acc[n] = static_cast<float>(seed + n) + 0.5f;
    state.q = static_cast<float>(seed) + 0.75f;
    state.p = static_cast<float>(seed) + 1.25f;
    state.i = static_cast<float>(seed) + 1.75f;
    state.r = seed + 0x101;
    state.pc = seed + 0x202;
    state.mac = seed + 0x303;
    state.clip = seed + 0x404;
    state.status = seed + 0x505;
    state.cycles = 0x123400000000ull + seed;
    state.ebit = seed & 1;
    state.haltAfterDelaySlot = seed & 2;
    state.dBitEnabled = seed & 4;
    state.tBitEnabled = seed & 8;
    state.stoppedByD = seed & 16;
    state.stoppedByT = seed & 32;
    state.top = seed + 0x606;
    state.itop = seed + 0x707;
    state.branchPending = seed & 64;
    state.branchTarget = seed + 0x808;
    state.branchDelay = seed + 0x909;
    return state;
}

void testCapture(const std::filesystem::path& directory) {
    constexpr uint32_t bufferBytes = 16u * 1024u;
    constexpr uint32_t stateBytes = 32u * 4u * 4u + 16u * 4u + 4u * 4u + 3u * 4u +
                                    5u * 4u + 8u + 11u * 4u;
    std::vector<uint8_t> code(bufferBytes), data(bufferBytes);
    for (uint32_t n = 0; n < bufferBytes; ++n) {
        code[n] = static_cast<uint8_t>(n * 17u + 3u);
        data[n] = static_cast<uint8_t>(n * 29u + 7u);
    }
    std::array<uint8_t, 9> packet{0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 0x76, 0x87, 0x98};
    std::array<uint8_t, 7> unpackData{0xa1, 0xb2, 0xc3, 0xd4, 0xe5, 0xf6, 0x07};
    Reg regs{0x11223344, 0x55667788, 0x99aabbcc,
             {1, 2, 3, 4}, {5, 6, 7, 8}};

    drakengard::VuLightCapture capture;
    capture.begin(makeState(1), code.data(), bufferBytes, data.data(), bufferBytes, 0x76543210, true);
    check(!std::filesystem::exists(directory / "vu-light-0.bin"),
          "VU light capture started without a request");

    capture.request();
    check(!std::filesystem::exists(directory / "vu-light-0.bin"),
          "VU light capture wrote before the next begin");

    std::vector<uint8_t> expected{'D', 'R', 'K', 'L', 'I', 'T', '1', 0};
    for (uint32_t entry = 0; entry < 512; ++entry) {
        const VU1State state = makeState(entry + 10);
        const uint32_t maxCycles = 0x70000000u + entry;
        const bool resume = (entry & 1u) != 0;
        capture.begin(state, code.data(), bufferBytes, data.data(), bufferBytes, maxCycles, resume);

        if (entry == 0) {
            std::vector<uint8_t> payload;
            for (uint32_t value : {static_cast<uint32_t>(resume), maxCycles,
                                   stateBytes, bufferBytes, bufferBytes, 0u})
                appendU32(payload, value);
            appendState(payload, state);
            payload.insert(payload.end(), code.begin(), code.end());
            payload.insert(payload.end(), data.begin(), data.end());
            appendRecord(expected, 1, payload);

            capture.kick(0x10203040, 0x50607080, packet.data(), packet.size());
            packet.fill(0xee);
            std::vector<uint8_t> kickPayload;
            appendU32(kickPayload, 0x10203040);
            appendU32(kickPayload, 0x50607080);
            kickPayload.insert(kickPayload.end(), {0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 0x76, 0x87, 0x98});
            appendRecord(expected, 2, kickPayload);

            capture.unpack(0x89abcdef, regs, 0x13572468, unpackData.data(), unpackData.size());
            unpackData.fill(0xee);
            std::vector<uint8_t> unpackPayload;
            appendU32(unpackPayload, 0x89abcdef);
            appendU32(unpackPayload, 0x13572468);
            for (uint32_t value : {regs.cycle, regs.mode, regs.mask, regs.row[0], regs.row[1],
                                   regs.row[2], regs.row[3], regs.col[0], regs.col[1],
                                   regs.col[2], regs.col[3]})
                appendU32(unpackPayload, value);
            unpackPayload.insert(unpackPayload.end(), {0xa1, 0xb2, 0xc3, 0xd4, 0xe5, 0xf6, 0x07});
            appendRecord(expected, 3, unpackPayload);
        } else {
            std::vector<uint8_t> payload;
            for (uint32_t value : {static_cast<uint32_t>(resume), maxCycles,
                                   stateBytes, bufferBytes, bufferBytes, 0u})
                appendU32(payload, value);
            appendState(payload, state);
            payload.insert(payload.end(), code.begin(), code.end());
            payload.insert(payload.end(), data.begin(), data.end());
            appendRecord(expected, 1, payload);
        }
        check(!std::filesystem::exists(directory / "vu-light-0.bin"),
              "VU light capture published before all 512 begin entries");
    }

    capture.begin(makeState(999), code.data(), bufferBytes, data.data(), bufferBytes, 123, false);
    const auto output = directory / "vu-light-0.bin";
    check(std::filesystem::exists(output), "513th begin did not publish VU light capture");
    check(readFile(output) == expected, "VU light capture header, record order, lengths, or copied bytes differ");

    capture.begin(makeState(1000), code.data(), bufferBytes, data.data(), bufferBytes, 124, false);
    check(readFile(output) == expected, "Inactive VU light capture accepted more records");
}
}

int main() {
    try {
        TempDirectory directory;
        CaptureEnvironment environment(directory.path);
        testCapture(directory.path);
        std::cout << "VU light capture request boundary and serialization passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
