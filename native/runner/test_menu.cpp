#include "test_menu.h"

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "raylib.h"
#include "host_pad_input.h"
#include "gs_present_rate.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <atomic>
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
std::atomic<bool> enabled{};
config::ConfigManager* configManager{};
int captureType{-1}, captureIndex{-1};
bool bindingCaptureCompleted{};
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

void configureTestMenu(bool value, config::ConfigManager* config) {
    enabled.store(value);
    liveFpsOverlayHidden().store(value, std::memory_order_relaxed);
    if (config) configManager = config;
}

bool testMenuEnabled() {
    return enabled.load();
}

bool testMenuBindingCaptureActive() {
    const bool completed = bindingCaptureCompleted;
    bindingCaptureCompleted = false;
    return testMenuEnabled() && (captureType >= 0 || completed);
}

bool testMenuGameTick(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (!testMenuEnabled() || !ctx || ctx->pc != 0x13ff00u) return false;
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
    if (!IsWindowReady()) return;
    static int view{}, controlPage{}, debugPage{}, bindingScroll{};
    static std::array<bool, 4> axisCaptureArmed{};
    static bool axisCaptureInitialized{};
    if (IsKeyPressed(KEY_F10)) {
        const bool open = !testMenuEnabled();
        configureTestMenu(open);
        captureType = captureIndex = -1;
        bindingCaptureCompleted = false;
        axisCaptureArmed.fill(false);
        axisCaptureInitialized = false;
        if (open) EnableCursor();
        else { resume(); restoreHostPadExitKey(); }
    }
    if (!testMenuEnabled()) return;
    static bool exitKeyDisabled;
    if (!exitKeyDisabled) {
        SetExitKey(KEY_NULL);
        exitKeyDisabled = true;
    }
    Snapshot s;
    { std::lock_guard lock(mutex); s = latest; }
    DrawRectangle(18, 18, 780, 500, Fade(BLACK, 0.88f));
    DrawRectangleLines(18, 18, 780, 500, SKYBLUE);
    text(32, 24, "TEST MENU  |  F10 close", 18);
    const int fps = liveFpsValue().load(std::memory_order_relaxed);
    text(330, 28, fps < 0 ? "FPS: --" : TextFormat("FPS: %d", fps), 18);
    if (button({568, 24, 96, 26}, "Control")) view = 0;
    if (button({670, 24, 112, 26}, "Diagnostics")) view = 1;
    if (view == 0) {
        if (button({32, 62, 100, 25}, "Mouse")) controlPage = 0;
        if (button({138, 62, 100, 25}, "Axes")) controlPage = 1;
        if (button({244, 62, 100, 25}, "Bindings")) controlPage = 2;
        if (!configManager) {
            text(32, 104, "Configuration unavailable", 16);
        } else if (controlPage == 0) {
            static std::string error;
            auto v = configManager ? configManager->snapshot().mouse : config::Mouse{};
            bool changed = false;
            if (button({32, 112, 34, 28}, "-")) { v.sensitivity = std::clamp(v.sensitivity - .0005f, .0001f, 1.f); changed = true; }
            text(74, 117, TextFormat("Sensitivity %.4f", v.sensitivity));
            if (button({270, 112, 34, 28}, "+")) { v.sensitivity = std::clamp(v.sensitivity + .0005f, .0001f, 1.f); changed = true; }
            if (button({32, 154, 150, 28}, v.invertX ? "Invert X: on" : "Invert X: off")) { v.invertX = !v.invertX; changed = true; }
            if (button({190, 154, 150, 28}, v.invertY ? "Invert Y: on" : "Invert Y: off")) { v.invertY = !v.invertY; changed = true; }
            if (button({32, 196, 34, 28}, "-")) { v.centerRate = std::clamp(v.centerRate - .01f, 0.f, 1.f); changed = true; }
            text(74, 201, TextFormat("Center rate %.2f", v.centerRate));
            if (button({270, 196, 34, 28}, "+")) { v.centerRate = std::clamp(v.centerRate + .01f, 0.f, 1.f); changed = true; }
            if (changed && configManager && configManager->updateMouse(v, &error)) error.clear();
            if (!error.empty()) text(32, 244, error, 14);
        } else if (controlPage == 1) {
            static std::string error;
            auto settings = configManager ? configManager->snapshot().controls : ControlSettings::defaults();
            auto it = settings.profiles.find(settings.active);
            if (it == settings.profiles.end()) { text(32, 100, "Control profile unavailable"); return; }
            auto& profile = it->second;
            bool changed = false;
            static const char* axisNames[] = {"LX", "LY", "RX", "RY"};
            text(32, 100, TextFormat("Profile: %s", settings.active.c_str()));
            if (button({32, 126, 40, 26}, "-")) { profile.device = std::max(0, profile.device - 1); changed = true; }
            text(82, 131, TextFormat("Device %d", profile.device));
            if (button({180, 126, 40, 26}, "+")) { profile.device = std::min(3, profile.device + 1); changed = true; }
            for (int i=0;i<4;++i) {
                auto& a = profile.axes[i]; const int y=170+i*58;
                text(32,y+4,axisNames[i],16);
                if(button({78.f,float(y),30,26},"-")) { a.deadzone=std::clamp(a.deadzone-.05,0.,1.); changed=true; }
                text(114,y+4,TextFormat("Deadzone %.2f",a.deadzone));
                if(button({226.f,float(y),30,26},"+")) { a.deadzone=std::clamp(a.deadzone+.05,0.,1.); changed=true; }
                if(button({274.f,float(y),30,26},"-")) { a.sensitivity=std::clamp(a.sensitivity-.1,.1,4.); changed=true; }
                text(310,y+4,TextFormat("Sensitivity %.1f",a.sensitivity));
                if(button({448.f,float(y),30,26},"+")) { a.sensitivity=std::clamp(a.sensitivity+.1,.1,4.); changed=true; }
                if(button({492.f,float(y),105,26},a.invert?"Invert: on":"Invert: off")) { a.invert=!a.invert; changed=true; }
            }
            if (changed && configManager && configManager->updateControls(settings, &error)) error.clear();
            if (!error.empty()) text(32, 414, error, 14);
        } else {
            static const char* names[]={"select","l3","r3","start","dpad_up","dpad_right","dpad_down","dpad_left","l2","r2","l1","r1","triangle","circle","cross","square","lx negative","lx positive","ly negative","ly positive","rx negative","rx positive","ry negative","ry positive"};
            static const drakengard::PadToken tokens[]={drakengard::PadToken::SELECT,drakengard::PadToken::L3,drakengard::PadToken::R3,drakengard::PadToken::START,drakengard::PadToken::DPAD_UP,drakengard::PadToken::DPAD_RIGHT,drakengard::PadToken::DPAD_DOWN,drakengard::PadToken::DPAD_LEFT,drakengard::PadToken::L2,drakengard::PadToken::R2,drakengard::PadToken::L1,drakengard::PadToken::R1,drakengard::PadToken::NORTH,drakengard::PadToken::EAST,drakengard::PadToken::SOUTH,drakengard::PadToken::WEST,drakengard::PadToken::LX_NEG,drakengard::PadToken::LX_POS,drakengard::PadToken::LY_NEG,drakengard::PadToken::LY_POS,drakengard::PadToken::RX_NEG,drakengard::PadToken::RX_POS,drakengard::PadToken::RY_NEG,drakengard::PadToken::RY_POS};
            static std::string error;
            auto settings = configManager ? configManager->snapshot().controls : ControlSettings::defaults();
            auto profileIt = settings.profiles.find(settings.active);
            if (profileIt == settings.profiles.end()) { text(32, 120, "Control profile unavailable"); return; }
            auto& p = profileIt->second;
            text(32,94,"Scroll rows | click Key or Pad to capture");
            bindingScroll=std::clamp(bindingScroll-(int)GetMouseWheelMove(),0,9);
            for(int row=0;row<15;++row) { int i=row+bindingScroll, y=120+row*24; if(i>=24) break;
                auto& b=i<16?p.buttons[i]:p.directions[(i-16)/2][(i-16)%2];
                text(32,y+4,names[i],14);
                if(button({160.f,float(y),170,22}, captureType==0&&captureIndex==i?"Press key...":TextFormat("Key: %s",std::string(drakengard::controlKeyName(b.key)).c_str()))) {captureType=0;captureIndex=i;axisCaptureArmed.fill(false);}
                if(button({338.f,float(y),190,22}, captureType==1&&captureIndex==i?"Press pad...":TextFormat("Pad: %s",std::string(drakengard::padTokenName(b.pad)).c_str()))) {captureType=1;captureIndex=i;axisCaptureArmed.fill(false);axisCaptureInitialized=false;}
            }
            if(captureType>=0 && button({548,94,90,24},"Cancel")) { captureType=captureIndex=-1; axisCaptureArmed.fill(false); axisCaptureInitialized=false; }
            const int dev=p.device;
            constexpr int axes[]={GAMEPAD_AXIS_LEFT_X,GAMEPAD_AXIS_LEFT_Y,GAMEPAD_AXIS_RIGHT_X,GAMEPAD_AXIS_RIGHT_Y};
            if (captureType == 1 && !axisCaptureInitialized) {
                if (IsGamepadAvailable(dev)) {
                    for (int i=0;i<4;++i)
                        axisCaptureArmed[i] = std::abs(GetGamepadAxisMovement(dev, axes[i])) <= .4f;
                    axisCaptureInitialized = true;
                }
            }
            if(captureType==0) { for(int key=GetKeyPressed();key;key=GetKeyPressed()) if(key!=KEY_F10) {auto mapped=hostControlKeyFromRaylibKey(key); if(mapped!=drakengard::ControlKey::None && captureIndex>=0 && captureIndex<24) { auto& b=captureIndex<16?p.buttons[captureIndex]:p.directions[(captureIndex-16)/2][(captureIndex-16)%2]; b.key=mapped; if(configManager && configManager->updateControls(settings,&error)) error.clear(); bindingCaptureCompleted=true; captureType=captureIndex=-1; axisCaptureArmed.fill(false); axisCaptureInitialized=false; break; }}}
            if(captureType==1 && captureIndex>=0&&captureIndex<24) {
                constexpr int pads[]={GAMEPAD_BUTTON_RIGHT_FACE_DOWN,GAMEPAD_BUTTON_RIGHT_FACE_RIGHT,GAMEPAD_BUTTON_RIGHT_FACE_UP,GAMEPAD_BUTTON_RIGHT_FACE_LEFT,GAMEPAD_BUTTON_LEFT_FACE_UP,GAMEPAD_BUTTON_LEFT_FACE_DOWN,GAMEPAD_BUTTON_LEFT_FACE_LEFT,GAMEPAD_BUTTON_LEFT_FACE_RIGHT,GAMEPAD_BUTTON_MIDDLE_RIGHT,GAMEPAD_BUTTON_MIDDLE_LEFT,GAMEPAD_BUTTON_LEFT_TRIGGER_1,GAMEPAD_BUTTON_RIGHT_TRIGGER_1,GAMEPAD_BUTTON_LEFT_TRIGGER_2,GAMEPAD_BUTTON_RIGHT_TRIGGER_2,GAMEPAD_BUTTON_LEFT_THUMB,GAMEPAD_BUTTON_RIGHT_THUMB};
                bool done=false;
                if(IsGamepadAvailable(dev)) for(int i=0;i<16;++i) if(IsGamepadButtonPressed(dev,pads[i])) { static const drakengard::PadToken buttonTokens[]={drakengard::PadToken::SOUTH,drakengard::PadToken::EAST,drakengard::PadToken::NORTH,drakengard::PadToken::WEST,drakengard::PadToken::DPAD_UP,drakengard::PadToken::DPAD_DOWN,drakengard::PadToken::DPAD_LEFT,drakengard::PadToken::DPAD_RIGHT,drakengard::PadToken::START,drakengard::PadToken::SELECT,drakengard::PadToken::L1,drakengard::PadToken::R1,drakengard::PadToken::L2,drakengard::PadToken::R2,drakengard::PadToken::L3,drakengard::PadToken::R3}; auto& b=captureIndex<16?p.buttons[captureIndex]:p.directions[(captureIndex-16)/2][(captureIndex-16)%2]; b.pad=buttonTokens[i]; if(configManager && configManager->updateControls(settings,&error)) error.clear(); bindingCaptureCompleted=true; captureType=captureIndex=-1; axisCaptureArmed.fill(false); axisCaptureInitialized=false; done=true; break; }
                if(!done&&IsGamepadAvailable(dev)) for(int i=0;i<4;++i) {float v=GetGamepadAxisMovement(dev,axes[i]); if (!axisCaptureArmed[i] && std::abs(v) <= .4f) axisCaptureArmed[i] = true; if(axisCaptureArmed[i]&&std::abs(v)>.6f){auto& b=captureIndex<16?p.buttons[captureIndex]:p.directions[(captureIndex-16)/2][(captureIndex-16)%2]; b.pad=static_cast<drakengard::PadToken>(static_cast<int>(drakengard::PadToken::LX_NEG)+i*2+(v>0));if(configManager && configManager->updateControls(settings,&error)) error.clear(); bindingCaptureCompleted=true; captureType=captureIndex=-1; axisCaptureArmed.fill(false); axisCaptureInitialized=false;break;}}
            }
            if (captureType != 1) { axisCaptureArmed.fill(false); axisCaptureInitialized=false; }
            if (!error.empty()) text(32, 490, error, 14);
        }
    } else {
    if (IsKeyPressed(KEY_P) || IsKeyPressed(KEY_F1)) togglePause();
    if (IsKeyPressed(KEY_SPACE)) requestStep();
    if (IsKeyPressed(KEY_R)) resume();
    if (IsKeyPressed(KEY_PAGE_UP)) debugPage = (debugPage + 4) % 5;
    if (IsKeyPressed(KEY_PAGE_DOWN)) debugPage = (debugPage + 1) % 5;
    if (button({620, 54, 78, 26}, s.paused ? "Resume" : "Pause")) togglePause();
    if (button({704, 54, 78, 26}, "Run")) resume();
    if (s.paused && button({620, 84, 162, 26}, "Step once")) requestStep();
    text(32, 110, TextFormat("tick %llu  %s  [P/F1] pause [SPACE] step [R] run [PageUp/PageDown] page",
         static_cast<unsigned long long>(s.entries), s.paused ? "PAUSED" : "RUNNING"));
    const char* tabs[] = {"Gameplay", "Embedded", "Camera", "Generic", "Manager"};
    for (int i = 0; i < 5; ++i)
        if (button({32.0f + i * 112.0f, 78, 106, 24}, tabs[i])) debugPage = i;
    const int page=debugPage;
    const uint8_t* records[] = {s.gameplay.data(), s.embedded.data(), s.camera.data(), s.generic.data()};
    const size_t sizes[] = {s.gameplay.size(), s.embedded.size(), s.camera.size(), s.generic.size()};
    if (page < 4) {
        text(32, 136, TextFormat("record @ %08X", page == 0 ? 0x3aa100 : page == 1 ? 0x3b0c54 : page == 2 ? 0x346f80 : 0x346850));
        int lines = (static_cast<int>(sizes[page]) + 15) / 16;
        for (int i = 0; i < lines; ++i)
            text(32, 160 + i * 20, TextFormat("+%02X  %s", i * 16, hex(records[page] + i * 16, std::min<size_t>(16, sizes[page] - i * 16)).c_str()));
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
            text(32 + (i / 24) * 370, 140 + (i % 24) * 14, TextFormat("%08X: %08X", 0x3b4c20 + i * 4, s.manager[i]), 14);
        text(32, 480, TextFormat("flags @ 003B4C9C = %08X (highlight=%u)", s.flags, (s.flags >> 4) & 1));
    }
    }
}
}
