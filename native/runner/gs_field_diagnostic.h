#pragma once
#include "capture/gs_ppm.h"
#include "gs_gpu_capture.h"
#include "gs_geometry_capture.h"
#include "vu_light_capture.h"
#include <cstdint>
#include <cstdlib>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <string_view>
#include <vector>

namespace drakengard {
// Updated under the GS state lock when the presentation request is built.
// OFY values are drawing-context registers at latch time.
struct GsFieldRegisters {
    uint64_t csr{}, tick{};
    uint16_t ofy[2]{};
    uint64_t display2{}, dispfb2{};
    bool hasPreferred{};
    uint32_t prefFbp{}, prefFbw{}, prefPsm{}, prefDest{};
};
inline thread_local GsFieldRegisters gsFieldRegisters{};
inline thread_local bool gsFieldRequestReplaced = false;
inline thread_local bool gsFieldUsedPreferred = false;
inline thread_local bool gsFieldUsedProgressive = false;
inline thread_local uint64_t gsFieldSourceFrame = 0;
struct GsFieldCaptureState {
    uint64_t previous = UINT64_MAX;
    unsigned count = 0;
    std::vector<uint8_t> previousPixels;
    uint32_t previousWidth = 0, previousHeight = 0;
    bool armed = false;
};
inline GsFieldCaptureState& gsFieldCaptureState() {
    static thread_local GsFieldCaptureState state{};
    return state;
}
inline bool gsFieldHotkeyEnabled() {
    static const bool enabled = [] {
        const char* directory = std::getenv("DRAKENGARD_FIELD_CAPTURE_DIR");
        const char* hotkey = std::getenv("DRAKENGARD_FIELD_HOTKEY");
        return directory && *directory && hotkey && std::string_view(hotkey) == "1";
    }();
    return enabled;
}
inline bool gsFieldCaptureEnabled() {
    static const char* directory = std::getenv("DRAKENGARD_FIELD_CAPTURE_DIR");
    return directory && *directory && (!gsFieldHotkeyEnabled() || gsFieldCaptureState().armed);
}
inline void requestGsFieldCaptures() {
    const char* gpuCapture = std::getenv("DRAKENGARD_FIELD_GPU_CAPTURE");
    const char* gifCapture = std::getenv("DRAKENGARD_FIELD_GIF_CAPTURE");
    const bool requestGpu = gpuCapture && std::string_view(gpuCapture) == "1";
    const bool requestGif = gifCapture && std::string_view(gifCapture) == "1";
    if (requestGpu && requestGif) gsGeometryCapture.requestPaired();
    else {
        if (requestGpu) gsGpuCapture.request();
        if (requestGif) gsGeometryCapture.request();
    }
    const char* vuCapture = std::getenv("DRAKENGARD_FIELD_VU_CAPTURE");
    const char* mtvu = std::getenv("DRAKENGARD_MTVU");
    const char* vif1Thread = std::getenv("DRAKENGARD_VIF1_THREAD");
    const bool inlineVif1 = mtvu && std::string_view(mtvu) == "0" &&
                            !(vif1Thread && std::string_view(vif1Thread) == "1");
    if (requestGpu && requestGif && vuCapture && std::string_view(vuCapture) == "1" && inlineVif1)
        drakengard::vuLightCapture.request();
    std::cerr << "[gs-field] capture armed\n";
}
inline void armGsFieldCapture() {
    if (!gsFieldHotkeyEnabled()) return;
    auto& state = gsFieldCaptureState();
    if (state.armed) return;
    state = {};
    state.armed = true;
    requestGsFieldCaptures();
}

// Opt-in, bounded capture of the actual host-latched images before row reduction.
// A missing tick is recorded as a gap and cannot establish adjacent-field behavior.
inline void captureGsFields(uint64_t tick, uint64_t latchedMode, uint32_t width, uint32_t height,
                            std::span<const uint8_t> rgba, uint32_t displayFbp, uint32_t sourceFbp) {
    if (!gsFieldCaptureEnabled()) return;
    static const char* directory = std::getenv("DRAKENGARD_FIELD_CAPTURE_DIR");
    static const auto startTick = [] {
        uint64_t value = 0;
        if (const char* text = std::getenv("DRAKENGARD_FIELD_START_TICK")) {
            const std::string_view input(text);
            const auto result = std::from_chars(input.data(), input.data() + input.size(), value);
            if (result.ec != std::errc{} || result.ptr != input.data() + input.size()) {
                std::cerr << "[gs-field] invalid DRAKENGARD_FIELD_START_TICK\n";
                return UINT64_MAX;
            }
        }
        return value;
    }();
    auto& state = gsFieldCaptureState();
    // Temporary diagnostic trigger: restart the bounded burst on demand.
    if (!gsFieldHotkeyEnabled() && std::filesystem::exists("field-capture-now.flag")) {
        std::error_code ignored;
        std::filesystem::remove("field-capture-now.flag", ignored);
        state.previous = UINT64_MAX;
        state.count = 0;
        state.previousPixels.clear();
        state.previousWidth = state.previousHeight = 0;
        requestGsFieldCaptures();
    }
    if (!directory || !*directory || tick < startTick || startTick == UINT64_MAX ||
        (!gsFieldHotkeyEnabled() && state.count >= 8) || state.previous == tick ||
        !width || !height || uint64_t(width) * height * 4 > rgba.size()) return;
    try {
        const std::filesystem::path dir(directory);
        std::filesystem::create_directories(dir);
        const auto stem = dir / ("field-" + std::to_string(tick));
        auto ppm = stem; ppm += ".ppm";
        auto info = stem; info += ".txt";
        if (std::filesystem::exists(ppm) || std::filesystem::exists(info)) {
            std::cerr << "[gs-field] output already exists\n";
            if (gsFieldHotkeyEnabled()) state.armed = false;
            else state.count = 8;
            return;
        }
        std::ofstream image(ppm, std::ios::binary);
        writeGsPpm(image, width, height, rgba.first(size_t(width) * height * 4));
        image.close();
        std::ofstream log(info);
        const size_t bytes = size_t(width) * height * 4;
        uint64_t changed = 0;
        const bool comparable = state.previousWidth == width && state.previousHeight == height && state.previousPixels.size() == bytes;
        if (comparable) {
            for (size_t p = 0; p < bytes; p += 4)
                if (rgba[p] != state.previousPixels[p] || rgba[p+1] != state.previousPixels[p+1] ||
                    rgba[p+2] != state.previousPixels[p+2]) ++changed;
        }
        const bool registersValid = !gsFieldRequestReplaced && gsFieldRegisters.tick == tick;
        const int field = registersValid ? int((gsFieldRegisters.csr >> 13) & 1) : -1;
        const int expected = int(tick & 1);
        const bool adjacent = state.previous != UINT64_MAX && tick > state.previous && tick - state.previous == 1;
        log << "tick=" << tick << " previous=" << state.previous << " adjacent=" << adjacent
            << " request_replaced=" << gsFieldRequestReplaced << " registers_valid=" << registersValid
            << " field_expected=" << expected << " field=" << field
            << " field_mismatch=" << (registersValid ? int(field != expected) : -1)
            << " csr=" << (registersValid ? std::to_string(gsFieldRegisters.csr) : "unavailable")
            << " smode2=" << latchedMode
            << " ofy0=" << (registersValid ? int(gsFieldRegisters.ofy[0]) : -1)
            << " ofy1=" << (registersValid ? int(gsFieldRegisters.ofy[1]) : -1)
            << " width=" << width << " height=" << height
            << " display_fbp=" << displayFbp << " source_fbp=" << sourceFbp
            << " used_preferred=" << gsFieldUsedPreferred
            << " used_progressive=" << gsFieldUsedProgressive
            << (gsFieldUsedProgressive ? " source_frame=" + std::to_string(gsFieldSourceFrame) : "")
            << " has_pref=" << (registersValid ? int(gsFieldRegisters.hasPreferred) : -1)
            << " pref_fbp=" << (registersValid ? int(gsFieldRegisters.prefFbp) : -1)
            << " pref_fbw=" << (registersValid ? int(gsFieldRegisters.prefFbw) : -1)
            << " pref_psm=" << (registersValid ? int(gsFieldRegisters.prefPsm) : -1)
            << " pref_dest=" << (registersValid ? int(gsFieldRegisters.prefDest) : -1)
            << " display2=0x" << std::hex << (registersValid ? gsFieldRegisters.display2 : 0)
            << " dispfb2=0x" << (registersValid ? gsFieldRegisters.dispfb2 : 0) << std::dec
            << " comparable=" << comparable << " changed_rgb_pixels=" << changed << '\n';
        // Per-row non-dark pixel bounds allow inspection of moving HUD edges.
        for (uint32_t y = 0; y < height; ++y) {
            uint32_t first = width, last = 0, pixels = 0;
            for (uint32_t x = 0; x < width; ++x) {
                const auto p = (size_t(y) * width + x) * 4;
                if (rgba[p] >= 32 || rgba[p+1] >= 32 || rgba[p+2] >= 32) {
                    if (!pixels) first = x;
                    last = x; ++pixels;
                }
            }
            if (pixels) log << y << ' ' << first << ' ' << last << ' ' << pixels << '\n';
        }
        log.close();
        if (!image || !log) throw std::runtime_error("field capture write failed");
        state.previousPixels.assign(rgba.begin(), rgba.begin() + bytes);
        state.previousWidth = width; state.previousHeight = height;
        state.previous = tick;
        if (++state.count == 8 && gsFieldHotkeyEnabled()) state.armed = false;
    } catch (const std::exception& e) {
        std::cerr << "[gs-field] " << e.what() << '\n';
        if (gsFieldHotkeyEnabled()) state.armed = false;
        else state.count = 8;
    }
}
}
