#include "test_menu.h"

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "raylib.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>

namespace drakengard {
namespace {
struct Snapshot {
    std::array<uint8_t, 0x38> gameplay{}, embedded{};
    std::array<uint8_t, 0x14> camera{};
    std::array<uint8_t, 0x84> generic{};
    std::array<uint32_t, 48> manager{};
    uint32_t flags{};
    uint64_t entries{};
    bool paused{};
};
std::mutex mutex;
Snapshot latest;
bool enabled() {
    static const bool value = [] { const char* e = std::getenv("DRAKENGARD_TEST_MENU"); return e && (!std::strcmp(e, "1") || !std::strcmp(e, "enabled")); }();
    return value;
}
bool paused;
unsigned steps;
bool loggedEntry;
bool loggedPause;
bool read(uint8_t* ram, uint32_t address, void* out, size_t size) {
    if (!ram || address > PS2_RAM_SIZE || size > PS2_RAM_SIZE - address) return false;
    std::memcpy(out, ram + address, size);
    return true;
}
void togglePause() {
    std::lock_guard lock(mutex);
    if (paused) {
        paused = false;
        steps = 0;
    } else {
        paused = true;
    }
}
void requestStep() {
    std::lock_guard lock(mutex);
    if (paused) ++steps;
}
void resume() {
    std::lock_guard lock(mutex);
    paused = false;
    steps = 0;
}
void text(int x, int y, const std::string& value, int size = 16) {
    DrawText(value.c_str(), x, y, size, RAYWHITE);
}
std::string hex(const uint8_t* data, size_t size) {
    std::ostringstream s;
    for (size_t i = 0; i < size; i += 4) {
        uint32_t v{};
        std::memcpy(&v, data + i, size - i < 4 ? size - i : 4);
        s << std::hex << std::setw(8) << std::setfill('0') << v << ' ';
    }
    return s.str();
}
bool button(Rectangle r, const char* label) {
    const bool hover = CheckCollisionPointRec(GetMousePosition(), r);
    DrawRectangleRec(r, hover ? DARKBLUE : BLUE);
    DrawRectangleLinesEx(r, 1, SKYBLUE);
    DrawText(label, static_cast<int>(r.x) + 6, static_cast<int>(r.y) + 5, 14, RAYWHITE);
    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}
}

bool testMenuGameTick(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (!enabled() || !ctx || ctx->pc != 0x13ff00u) return false;
    Snapshot snap;
    read(rdram, 0x3aa100, snap.gameplay.data(), snap.gameplay.size());
    read(rdram, 0x3b0c54, snap.embedded.data(), snap.embedded.size());
    read(rdram, 0x346f80, snap.camera.data(), snap.camera.size());
    read(rdram, 0x346850, snap.generic.data(), snap.generic.size());
    read(rdram, 0x3b4c20, snap.manager.data(), sizeof(snap.manager));
    read(rdram, 0x3b4c9c, &snap.flags, sizeof(snap.flags));
    bool firstEntry{}, shouldPause{}, firstPause{};
    {
        std::lock_guard lock(mutex);
        snap.entries = latest.entries + 1;
        snap.paused = paused;
        latest = snap;
        firstEntry = !loggedEntry;
        loggedEntry = true;
        if (paused && steps) --steps;
        else if (paused) {
            shouldPause = true;
            firstPause = !loggedPause;
            loggedPause = true;
        }
    }
    if (firstEntry) std::cerr << "[test-menu] active entries=" << snap.entries << '\n';
    if (!shouldPause) return false;
    if (firstPause) std::cerr << "[test-menu] paused\n";
    const uint32_t target = GPR_U32(ctx, 31);
    ctx->pc = target;
#if defined(PS2X_STRICT_RETURN_DIAGNOSTICS) && PS2X_STRICT_RETURN_DIAGNOSTICS
    runtime->dispatchGuestBranch(rdram, ctx, target, 0x13ff00u, 0u, PS2Runtime::GuestBranchKind::Return, "JR $ra");
#endif
    return true;
}

void testMenuDrawOverlay() {
    if (!enabled() || !IsWindowReady()) return;
    static bool exitKeyDisabled;
    if (!exitKeyDisabled) {
        SetExitKey(KEY_NULL);
        exitKeyDisabled = true;
    }
    Snapshot s;
    { std::lock_guard lock(mutex); s = latest; }
    if (IsKeyPressed(KEY_P) || IsKeyPressed(KEY_F1)) togglePause();
    if (IsKeyPressed(KEY_SPACE)) requestStep();
    if (IsKeyPressed(KEY_R)) resume();
    static int page;
    if (IsKeyPressed(KEY_PAGE_UP)) page = (page + 4) % 5;
    if (IsKeyPressed(KEY_PAGE_DOWN)) page = (page + 1) % 5;
    DrawRectangle(18, 18, 780, 500, Fade(BLACK, 0.88f));
    DrawRectangleLines(18, 18, 780, 500, SKYBLUE);
    if (button({620, 24, 78, 26}, s.paused ? "Resume" : "Pause")) togglePause();
    if (button({704, 24, 78, 26}, "Run")) resume();
    if (s.paused && button({620, 54, 162, 26}, "Step once")) requestStep();
    text(32, 28, TextFormat("TEST MENU  tick %llu  %s",
         static_cast<unsigned long long>(s.entries), s.paused ? "PAUSED" : "RUNNING"), 18);
    text(32, 54, "[P/F1] pause  [SPACE] step  [R] run  [PageUp/PageDown] page");
    const char* tabs[] = {"Gameplay", "Embedded", "Camera", "Generic", "Manager"};
    for (int i = 0; i < 5; ++i)
        if (button({32.0f + i * 112.0f, 78, 106, 24}, tabs[i])) page = i;
    const uint8_t* records[] = {s.gameplay.data(), s.embedded.data(), s.camera.data(), s.generic.data()};
    const size_t sizes[] = {s.gameplay.size(), s.embedded.size(), s.camera.size(), s.generic.size()};
    if (page < 4) {
        text(32, 110, TextFormat("record @ %08X", page == 0 ? 0x3aa100 : page == 1 ? 0x3b0c54 : page == 2 ? 0x346f80 : 0x346850));
        int lines = (static_cast<int>(sizes[page]) + 15) / 16;
        for (int i = 0; i < lines; ++i)
            text(32, 136 + i * 20, TextFormat("+%02X  %s", i * 16, hex(records[page] + i * 16, std::min<size_t>(16, sizes[page] - i * 16)).c_str()));
        if (page == 2) {
            float a{}, b{}; std::memcpy(&a, s.camera.data() + 8, 4); std::memcpy(&b, s.camera.data() + 12, 4);
            uint32_t flag{}; std::memcpy(&flag, s.camera.data() + 0x10, 4);
            text(32, 180, TextFormat("camera floats: %.4f  %.4f  flag +10=%08X", a, b, flag));
        }
        if (page == 3) {
            uint32_t priorityA{}, priorityB{};
            std::memcpy(&priorityA, s.generic.data() + 0x7c, 4); std::memcpy(&priorityB, s.generic.data() + 0x80, 4);
            text(32, 326, TextFormat("mode=%02X", s.generic[0x11]));
            text(32, 348, TextFormat("state words=%s", hex(s.generic.data() + 0x30, 0x30).c_str()));
            text(32, 370, TextFormat("priority +7C=%08X +80=%08X", priorityA, priorityB));
        }
    } else {
        for (int i = 0; i < 48; ++i)
            text(32 + (i / 24) * 370, 116 + (i % 24) * 15, TextFormat("%08X: %08X", 0x3b4c20 + i * 4, s.manager[i]), 14);
        text(32, 480, TextFormat("flags @ 003B4C9C = %08X (highlight=%u)", s.flags, (s.flags >> 4) & 1));
    }
}
}
