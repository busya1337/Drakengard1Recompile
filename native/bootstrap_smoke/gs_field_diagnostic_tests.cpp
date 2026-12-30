#include "gs_field_diagnostic.h"
#include <array>
#include <bitset>
#include <chrono>
#include <cstring>
#include <string>

namespace {
using Command = std::array<uint32_t, 320>;
struct UploadEvent {
    size_t commandIndex{};
    std::bitset<512> pages;
    std::vector<uint8_t> snapshot;
};

uint32_t readU32(const std::vector<uint8_t>& bytes, size_t& pos) {
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i) value |= uint32_t(bytes.at(pos++)) << (i * 8);
    return value;
}
uint64_t readU64(const std::vector<uint8_t>& bytes, size_t& pos) {
    uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i) value |= uint64_t(bytes.at(pos++)) << (i * 8);
    return value;
}
bool testGpuCapture(const std::filesystem::path& dir, bool requestFromHotkey) {
    constexpr uint64_t geometryStartFrame = (1ull << 32) | 100u;
    constexpr uint64_t geometryEndFrame = 201u;
    auto setGpuCapture = [](const char* value) {
#ifdef _WIN32
        _putenv_s("DRAKENGARD_FIELD_GPU_CAPTURE", value);
#else
        setenv("DRAKENGARD_FIELD_GPU_CAPTURE", value, 1);
#endif
    };
    auto setGifCapture = [](const char* value) {
#ifdef _WIN32
        _putenv_s("DRAKENGARD_FIELD_GIF_CAPTURE", value ? value : "");
#else
        if (value) setenv("DRAKENGARD_FIELD_GIF_CAPTURE", value, 1);
        else unsetenv("DRAKENGARD_FIELD_GIF_CAPTURE");
#endif
    };
    struct ResetGifCapture {
        ~ResetGifCapture() {
#ifdef _WIN32
            _putenv_s("DRAKENGARD_FIELD_GIF_CAPTURE", "");
#else
            unsetenv("DRAKENGARD_FIELD_GIF_CAPTURE");
#endif
            drakengard::gsFieldCaptureState().armed = false;
        }
    } resetGifCapture;
    std::vector<Command> cmds;
    std::vector<UploadEvent> uploads;
    unsigned snapshots = 0;
    uint8_t snapshotValue = 0x5a;
    auto snapshot = [&](uint8_t* dst) {
        ++snapshots;
        std::memset(dst, snapshotValue, 4194304);
    };
    auto submit = [&] { drakengard::gsGpuCapture.submit(cmds, uploads, snapshot); };
    setGpuCapture(requestFromHotkey ? "" : "1");
    setGifCapture(nullptr);
    drakengard::gsFieldCaptureState().armed = false;
    drakengard::armGsFieldCapture();
    if (requestFromHotkey) {
        constexpr uint8_t packet[] = {0x10, 0x20, 0x30};
        drakengard::gsGeometryCapture.marker(geometryStartFrame);
        drakengard::gsGeometryCapture.packet(packet, static_cast<uint32_t>(sizeof(packet)), false);
        drakengard::gsGeometryCapture.marker(geometryEndFrame);
        if (std::filesystem::exists(dir / "geometry-201.bin")) return false;
    }
    Command rejectedStart{}, rejectedEnd{};
    rejectedStart[27] = rejectedEnd[27] = 0xffffffffu;
    rejectedEnd[4] = 191;
    cmds = {rejectedStart, rejectedEnd};
    submit();
    if (snapshots || std::filesystem::exists(dir / "gpu-191.bin")) return false;

    setGpuCapture("1");
    if (requestFromHotkey) {
        setGifCapture("1");
        drakengard::gsFieldCaptureState().armed = false;
        drakengard::armGsFieldCapture();
    } else {
        drakengard::gsGpuCapture.request();
    }
    Command pre{};
    pre[0] = 77;
    cmds = {pre};
    submit();
    if (snapshots || std::filesystem::exists(dir / "gpu-201.bin")) return false;

    Command paletteCommand = pre, start{}, middle = pre, end{};
    paletteCommand[0] = 101; // GS palette payload occupies c[64..319].
    paletteCommand[64] = 0xcafe; paletteCommand[319] = 0xbeef;
    if (requestFromHotkey) {
        paletteCommand[27] = 0xffffffffu;
        paletteCommand[4] = 99; // Stale marker before the pinned start.
    }
    start[0] = 102; start[27] = 0xffffffffu; start[4] = 100; start[5] = 1;
    middle[0] = 104;
    end[0] = 103; end[27] = 0xffffffffu; end[4] = 201; end[5] = 2;
    if (requestFromHotkey) {
        cmds = {paletteCommand};
        uploads.clear();
        submit();
        if (snapshots || std::filesystem::exists(dir / "gpu-99.bin") ||
            std::filesystem::exists(dir / "geometry-99.bin"))
            return false;
        if (!drakengard::gsGeometryCapture.takePairedRequest()) return false;
        drakengard::gsGpuCapture.requestAtMarker(1);
        drakengard::gsGeometryCapture.request();
        drakengard::gsGeometryCapture.marker(geometryStartFrame);
    }
    UploadEvent firstUpload;
    firstUpload.commandIndex = 0;
    firstUpload.pages.set(1);
    firstUpload.pages.set(511);
    firstUpload.snapshot = {9, 8, 7};
    cmds = {paletteCommand, start};
    UploadEvent secondUpload;
    secondUpload.commandIndex = 2;
    secondUpload.pages.set(64);
    secondUpload.snapshot = {4, 5};
    uploads = {firstUpload, secondUpload};
    submit();
    if (requestFromHotkey) {
        constexpr uint8_t packet[] = {0xde, 0xad, 0xbe, 0xef};
        drakengard::gsGeometryCapture.packet(packet, static_cast<uint32_t>(sizeof(packet)), false);
    }
    uploads.clear();
    middle[3] = 104;
    if (requestFromHotkey) {
        middle[27] = 0xffffffffu;
        middle[4] = 100;
        middle[5] = 1; // Duplicate the complete 64-bit start frame.
    }
    cmds = {middle};
    submit();
    if (requestFromHotkey) drakengard::gsGeometryCapture.marker(geometryStartFrame);
    end[5] = 0;
    cmds = {end};
    submit();
    if (requestFromHotkey) drakengard::gsGeometryCapture.marker(geometryEndFrame);
    if (snapshots != 1) return false;

    const auto path = dir / "gpu-201.bin";
    if (requestFromHotkey && !std::filesystem::exists(dir / "geometry-201.bin")) return false;
    if (requestFromHotkey) {
        std::ifstream geometryInput(dir / "geometry-201.bin", std::ios::binary);
        const std::vector<uint8_t> geometry((std::istreambuf_iterator<char>(geometryInput)), {});
        size_t geometryPos = 0;
        if (geometry.size() != 36 || std::memcmp(geometry.data(), "DRKGEO1\0", 8)) return false;
        geometryPos = 8;
        if (readU64(geometry, geometryPos) != geometryStartFrame ||
            readU64(geometry, geometryPos) != geometryEndFrame ||
            readU32(geometry, geometryPos) != 1 || readU32(geometry, geometryPos) != 4 ||
            geometry[geometryPos++] != 0xde || geometry[geometryPos++] != 0xad ||
            geometry[geometryPos++] != 0xbe || geometry[geometryPos] != 0xef) return false;
    }
    std::ifstream input(path, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(input)), {});
    size_t pos = 0;
    if (bytes.size() < 4194304 || std::memcmp(bytes.data(), "DRKGPU1\0", 8)) return false;
    pos = 8;
    const auto version = readU32(bytes, pos);
    const auto frame = readU64(bytes, pos);
    const auto submitCount = readU32(bytes, pos);
    const auto vramBytes = readU32(bytes, pos);
    if (version != 1 || frame != 201 || submitCount != 3 || vramBytes != 4194304) return false;
    for (size_t i = 0; i < vramBytes; ++i) if (bytes.at(pos++) != 0x5a) return false;
    const uint32_t expectedCounts[] = {2, 1, 1};
    const Command* expectedCommands[][2] = {{&paletteCommand, &start}, {&middle, nullptr}, {&end, nullptr}};
    for (size_t s = 0; s < 3; ++s) {
        const auto count = readU32(bytes, pos);
        if (count != expectedCounts[s]) return false;
        for (uint32_t c = 0; c < count; ++c) {
            const auto words = readU32(bytes, pos);
            if (words != 320) return false;
            for (uint32_t w = 0; w < words; ++w)
                if (readU32(bytes, pos) != (*expectedCommands[s][c])[w]) return false;
        }
        const auto eventCount = readU32(bytes, pos);
        if (eventCount != (s == 0 ? 2u : 0u)) return false;
        for (uint32_t e = 0; e < eventCount; ++e) {
            if (readU64(bytes, pos) != (e == 0 ? 0u : 2u)) return false;
            for (unsigned pageWord = 0; pageWord < 8; ++pageWord) {
                uint64_t expected = 0;
                if (e == 0 && pageWord == 0) expected = uint64_t(1) << 1;
                if (e == 0 && pageWord == 7) expected = uint64_t(1) << 63;
                if (e == 1 && pageWord == 1) expected = 1;
                if (readU64(bytes, pos) != expected) return false;
            }
            const uint32_t snapshotBytes = e == 0 ? 3 : 2;
            const uint8_t expected[] = {e == 0 ? uint8_t(9) : uint8_t(4),
                                        e == 0 ? uint8_t(8) : uint8_t(5), 7};
            if (readU32(bytes, pos) != snapshotBytes) return false;
            for (uint32_t b = 0; b < snapshotBytes; ++b)
                if (bytes.at(pos++) != expected[b]) return false;
        }
    }
    if (pos != bytes.size()) return false;

    // A duplicate end-frame must not replace the first private capture.
    drakengard::gsGpuCapture.request();
    snapshotValue = 0xa5;
    cmds = {start};
    submit();
    cmds = {end};
    submit();
    std::ifstream duplicateInput(path, std::ios::binary);
    const std::vector<uint8_t> duplicateBytes((std::istreambuf_iterator<char>(duplicateInput)), {});
    if (snapshots != 2 || duplicateBytes != bytes) return false;

    drakengard::gsGpuCapture.request();
    snapshotValue = 0x33;
    cmds = {start};
    submit();
    drakengard::gsGpuCapture.reset();
    end[4] = 202;
    cmds = {end};
    submit();
    if (snapshots != 3 || std::filesystem::exists(dir / "gpu-202.bin")) return false;

    drakengard::gsGpuCapture.request();
    cmds = {start};
    submit();
    cmds = {end};
    submit();
    if (snapshots != 4 || !std::filesystem::exists(dir / "gpu-202.bin")) return false;

    Command invalidStart{}, invalidEnd{};
    invalidStart[27] = invalidEnd[27] = 0xffffffffu;
    invalidStart[4] = 303;
    invalidEnd[4] = 304;
    drakengard::gsGpuCapture.requestAtMarker(999);
    cmds = {invalidStart, invalidEnd};
    submit();
    return snapshots == 4 && !std::filesystem::exists(dir / "gpu-304.bin");
}
}

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3) return 1;
    const bool hotkey = argc == 3 && std::string(argv[2]) == "--hotkey";
    const auto dir = std::filesystem::path(argv[1]) /
        ("field-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
#ifdef _WIN32
    _putenv_s("DRAKENGARD_FIELD_CAPTURE_DIR", dir.string().c_str());
    _putenv_s("DRAKENGARD_FIELD_START_TICK", "10");
    _putenv_s("DRAKENGARD_FIELD_HOTKEY", hotkey ? "1" : "");
    _putenv_s("DRAKENGARD_FIELD_GPU_CAPTURE", "");
#else
    setenv("DRAKENGARD_FIELD_CAPTURE_DIR", dir.string().c_str(), 1);
    setenv("DRAKENGARD_FIELD_START_TICK", "10", 1);
    setenv("DRAKENGARD_FIELD_HOTKEY", hotkey ? "1" : "", 1);
    setenv("DRAKENGARD_FIELD_GPU_CAPTURE", "", 1);
#endif
    if (hotkey) {
        std::array<uint8_t, 16> burstPixels{};
        bool ok = !drakengard::gsFieldCaptureEnabled();
        drakengard::captureGsFields(10, 3, 2, 2, burstPixels, 1, 2);
        ok = ok && !drakengard::gsFieldCaptureEnabled() && !std::filesystem::exists(dir);
        drakengard::armGsFieldCapture();
        ok = ok && drakengard::gsFieldCaptureEnabled();
        drakengard::captureGsFields(10, 3, 2, 2, burstPixels, 1, 2);
        drakengard::armGsFieldCapture();
        drakengard::captureGsFields(11, 3, 2, 2, burstPixels, 1, 2);
        for (uint64_t tick = 12; tick < 18; ++tick)
            drakengard::captureGsFields(tick, 3, 2, 2, burstPixels, 1, 2);
        ok = ok && !drakengard::gsFieldCaptureEnabled();
        drakengard::captureGsFields(18, 3, 2, 2, burstPixels, 1, 2);
        ok = ok && !std::filesystem::exists(dir / "field-18.ppm");
        drakengard::armGsFieldCapture();
        drakengard::captureGsFields(30, 3, 2, 2, burstPixels, 1, 2);
        drakengard::captureGsFields(31, 3, 2, 2, burstPixels, 1, 2);
        std::ifstream firstLog(dir / "field-30.txt");
        const std::string first((std::istreambuf_iterator<char>(firstLog)), {});
        std::ifstream secondLog(dir / "field-31.txt");
        const std::string second((std::istreambuf_iterator<char>(secondLog)), {});
        firstLog.close();
        secondLog.close();
        ok = ok && drakengard::gsFieldCaptureEnabled() &&
            std::filesystem::exists(dir / "field-17.ppm") &&
            first.find("previous=18446744073709551615 adjacent=0") != std::string::npos &&
            first.find("comparable=0") != std::string::npos &&
            second.find("previous=30 adjacent=1") != std::string::npos;
        ok = ok && testGpuCapture(dir, true);
        std::filesystem::remove_all(dir);
        return ok ? 0 : 1;
    }
    std::array<uint8_t, 16> pixels{};
    drakengard::gsFieldRegisters = {0x2000, 10, {8, 24}};
    drakengard::gsFieldSourceFrame = 41;
    drakengard::captureGsFields(9, 3, 2, 2, pixels, 1, 2);
    drakengard::captureGsFields(10, 3, 2, 2, pixels, 1, 2);
    drakengard::captureGsFields(10, 3, 2, 2, pixels, 1, 2);
    pixels[0] = 100;
    drakengard::gsFieldRegisters = {0, 11, {8, 24}};
    drakengard::gsFieldUsedProgressive = true;
    drakengard::gsFieldSourceFrame = 42;
    drakengard::captureGsFields(11, 3, 2, 2, pixels, 1, 2);
    drakengard::gsFieldRequestReplaced = true;
    drakengard::gsFieldUsedProgressive = false;
    drakengard::gsFieldSourceFrame = 43;
    drakengard::captureGsFields(13, 1, 2, 2, pixels, 1, 2);
    const auto read = [&](const char* name) {
        std::ifstream file(dir / name);
        return std::string((std::istreambuf_iterator<char>(file)), {});
    };
    const auto replaced = read("field-13.txt");
    const auto interlaced = read("field-10.txt");
    std::ifstream log(dir / "field-11.txt");
    const std::string contents((std::istreambuf_iterator<char>(log)), {});
    const bool ok = contents.find("previous=10") != std::string::npos &&
        contents.find("adjacent=1") != std::string::npos &&
        contents.find("field_expected=1 field=0 field_mismatch=1") != std::string::npos &&
        contents.find("ofy0=8 ofy1=24") != std::string::npos &&
        contents.find("changed_rgb_pixels=1") != std::string::npos &&
        contents.find("used_progressive=1 source_frame=42 has_pref=") != std::string::npos &&
        interlaced.find("used_progressive=0 has_pref=") != std::string::npos &&
        interlaced.find("source_frame=") == std::string::npos &&
        replaced.find("adjacent=0 request_replaced=1 registers_valid=0") != std::string::npos &&
        replaced.find("field=-1 field_mismatch=-1 csr=unavailable smode2=1 ofy0=-1 ofy1=-1") != std::string::npos &&
        replaced.find("used_progressive=0 has_pref=") != std::string::npos &&
        replaced.find("source_frame=") == std::string::npos &&
        !std::filesystem::exists(dir / "field-9.txt") &&
        std::filesystem::file_size(dir / "field-11.ppm") > 12;
    log.close();
    const bool gpuOk = testGpuCapture(dir, false);
    for (const char* name : {"field-10.txt", "field-10.ppm", "field-11.txt", "field-11.ppm", "field-13.txt", "field-13.ppm"})
        std::filesystem::remove(dir / name);
    std::filesystem::remove_all(dir);
    return ok && gpuOk ? 0 : 1;
}
