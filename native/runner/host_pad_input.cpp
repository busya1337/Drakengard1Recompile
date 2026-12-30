#include "host_pad_input.h"
#include "iop_bridge.h"
#include "raylib.h"
#include "ControlMapper.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <chrono>
#include <cmath>
#include "pad_control_file.h"
#include "direct_input.h"
#include "game_input.h"
#include "test_menu.h"

namespace {
drakengard::ControlSettings controlSettings = drakengard::ControlSettings::defaults();

int raylibKey(drakengard::ControlKey key) {
    using drakengard::ControlKey;
    switch (key) {
    case ControlKey::A: return KEY_A; case ControlKey::B: return KEY_B; case ControlKey::C: return KEY_C;
    case ControlKey::D: return KEY_D; case ControlKey::E: return KEY_E; case ControlKey::F: return KEY_F;
    case ControlKey::G: return KEY_G; case ControlKey::H: return KEY_H; case ControlKey::I: return KEY_I;
    case ControlKey::J: return KEY_J; case ControlKey::K: return KEY_K; case ControlKey::L: return KEY_L;
    case ControlKey::M: return KEY_M; case ControlKey::N: return KEY_N; case ControlKey::O: return KEY_O;
    case ControlKey::P: return KEY_P; case ControlKey::Q: return KEY_Q; case ControlKey::R: return KEY_R;
    case ControlKey::S: return KEY_S; case ControlKey::T: return KEY_T; case ControlKey::U: return KEY_U;
    case ControlKey::V: return KEY_V; case ControlKey::W: return KEY_W; case ControlKey::X: return KEY_X;
    case ControlKey::Y: return KEY_Y; case ControlKey::Z: return KEY_Z;
    case ControlKey::Num0: return KEY_ZERO; case ControlKey::Num1: return KEY_ONE;
    case ControlKey::Num2: return KEY_TWO; case ControlKey::Num3: return KEY_THREE;
    case ControlKey::Num4: return KEY_FOUR; case ControlKey::Num5: return KEY_FIVE;
    case ControlKey::Num6: return KEY_SIX; case ControlKey::Num7: return KEY_SEVEN;
    case ControlKey::Num8: return KEY_EIGHT; case ControlKey::Num9: return KEY_NINE;
    case ControlKey::Up: return KEY_UP; case ControlKey::Down: return KEY_DOWN;
    case ControlKey::Left: return KEY_LEFT; case ControlKey::Right: return KEY_RIGHT;
    case ControlKey::Enter: return KEY_ENTER; case ControlKey::Backspace: return KEY_BACKSPACE;
    case ControlKey::Tab: return KEY_TAB; case ControlKey::Space: return KEY_SPACE;
    case ControlKey::Escape: return KEY_ESCAPE;
    case ControlKey::F1: return KEY_F1; case ControlKey::F2: return KEY_F2;
    case ControlKey::F3: return KEY_F3; case ControlKey::F4: return KEY_F4;
    case ControlKey::F5: return KEY_F5; case ControlKey::F6: return KEY_F6;
    case ControlKey::F7: return KEY_F7; case ControlKey::F8: return KEY_F8;
    case ControlKey::F9: return KEY_F9; case ControlKey::F10: return KEY_F10;
    case ControlKey::F11: return KEY_F11; case ControlKey::F12: return KEY_F12;
    case ControlKey::Insert: return KEY_INSERT; case ControlKey::Delete: return KEY_DELETE;
    case ControlKey::Home: return KEY_HOME; case ControlKey::End: return KEY_END;
    case ControlKey::PageUp: return KEY_PAGE_UP; case ControlKey::PageDown: return KEY_PAGE_DOWN;
    case ControlKey::Minus: return KEY_MINUS; case ControlKey::Equal: return KEY_EQUAL;
    case ControlKey::LeftBracket: return KEY_LEFT_BRACKET; case ControlKey::RightBracket: return KEY_RIGHT_BRACKET;
    case ControlKey::Backslash: return KEY_BACKSLASH; case ControlKey::Semicolon: return KEY_SEMICOLON;
    case ControlKey::Apostrophe: return KEY_APOSTROPHE; case ControlKey::Comma: return KEY_COMMA;
    case ControlKey::Period: return KEY_PERIOD; case ControlKey::Slash: return KEY_SLASH;
    case ControlKey::Grave: return KEY_GRAVE;
    case ControlKey::LeftShift: return KEY_LEFT_SHIFT; case ControlKey::RightShift: return KEY_RIGHT_SHIFT;
    case ControlKey::LeftCtrl: return KEY_LEFT_CONTROL; case ControlKey::RightCtrl: return KEY_RIGHT_CONTROL;
    case ControlKey::LeftAlt: return KEY_LEFT_ALT; case ControlKey::RightAlt: return KEY_RIGHT_ALT;
    default: return KEY_NULL;
    }
}

drakengard::ControlKey reverseRaylibKey(int key) {
    for (int i = 1; i < static_cast<int>(drakengard::ControlKey::Count); ++i)
        if (raylibKey(static_cast<drakengard::ControlKey>(i)) == key)
            return static_cast<drakengard::ControlKey>(i);
    return drakengard::ControlKey::None;
}

bool escapeBound() {
    const auto& profile=controlSettings.activeProfile();
    for (const auto& binding:profile.buttons)
        if (drakengard::bindingKey(binding)==drakengard::ControlKey::Escape) return true;
    for (const auto& direction:profile.directions)
        for (const auto& binding:direction)
            if (drakengard::bindingKey(binding)==drakengard::ControlKey::Escape) return true;
    return false;
}

void configureEscapeExitKey() {
    static bool configured=false;
    if (configured || !IsWindowReady()) return;
    if (escapeBound()) SetExitKey(KEY_NULL);
    configured=true;
}
}

namespace drakengard {
ControlKey hostControlKeyFromRaylibKey(int key) { return reverseRaylibKey(key); }
bool hostControlKeyBound(ControlKey key) {
    const auto& profile=controlSettings.activeProfile();
    for (const auto& binding:profile.buttons) if (drakengard::bindingKey(binding)==key) return true;
    for (const auto& direction:profile.directions)
        for (const auto& binding:direction) if (drakengard::bindingKey(binding)==key) return true;
    return false;
}
}

// UI thread samples raylib; bridge serializes immutable snapshots to the IOP owner.
// Keyboard is an explicit virtual device, even without a physical gamepad.
void applyHostPadControls(const drakengard::ControlSettings& controls) {
    controlSettings = controls;
}

bool configureHostPadWindow() {
    if (!std::getenv("DRAKENGARD_PAD_CONTROL")) return false;
    unsigned flags=FLAG_WINDOW_ALWAYS_RUN;
    if(hostPadWindowHiddenRequested())flags|=FLAG_WINDOW_HIDDEN|FLAG_WINDOW_UNFOCUSED;
    SetConfigFlags(flags);
    return true;
}
bool hostPadWindowRunsAlways() { return IsWindowState(FLAG_WINDOW_ALWAYS_RUN); }
bool hostPadWindowHiddenRequested() {
    const auto value=std::getenv("DRAKENGARD_DIAGNOSTIC_HIDDEN");
    return std::getenv("DRAKENGARD_PAD_CONTROL") && value && std::strcmp(value,"1")==0;
}
bool hostPadWindowIsHidden() { return IsWindowState(FLAG_WINDOW_HIDDEN); }
void finishHostPadWindowConfiguration() {
    // InitWindow installs its default Escape exit key. A hidden file-driven
    // diagnostic has no keyboard control; its process runner owns the stop cap.
    if(hostPadWindowHiddenRequested())SetExitKey(KEY_NULL);
}
void restoreHostPadExitKey() {
    if (IsWindowReady())
        SetExitKey(hostPadWindowHiddenRequested() || escapeBound() ? KEY_NULL : KEY_ESCAPE);
}
namespace {
bool mouseCaptured{};
bool discardMouseSample{};
bool captureSuppressed{};
bool physicalControlsReleased(const drakengard::ControlProfile& profile) {
    if (drakengard::isKeyboardDevice(profile.device)) {
        for (int i=1;i<static_cast<int>(drakengard::ControlKey::Count);++i) {
            const int key=raylibKey(static_cast<drakengard::ControlKey>(i));
            if (key!=KEY_NULL && IsKeyDown(key)) return false;
        }
        for (int key=GetKeyPressed();key;key=GetKeyPressed())
            if (reverseRaylibKey(key)!=drakengard::ControlKey::None) return false;
        return true;
    }
    const int device=drakengard::gamepadIndex(profile.device);
    if (device<0 || !IsGamepadAvailable(device)) return true;
    constexpr int buttons[]{GAMEPAD_BUTTON_RIGHT_FACE_DOWN,GAMEPAD_BUTTON_RIGHT_FACE_RIGHT,
        GAMEPAD_BUTTON_RIGHT_FACE_UP,GAMEPAD_BUTTON_RIGHT_FACE_LEFT,GAMEPAD_BUTTON_LEFT_FACE_UP,
        GAMEPAD_BUTTON_LEFT_FACE_DOWN,GAMEPAD_BUTTON_LEFT_FACE_LEFT,GAMEPAD_BUTTON_LEFT_FACE_RIGHT,
        GAMEPAD_BUTTON_MIDDLE_RIGHT,GAMEPAD_BUTTON_MIDDLE_LEFT,GAMEPAD_BUTTON_LEFT_TRIGGER_1,
        GAMEPAD_BUTTON_RIGHT_TRIGGER_1,GAMEPAD_BUTTON_LEFT_TRIGGER_2,GAMEPAD_BUTTON_RIGHT_TRIGGER_2,
        GAMEPAD_BUTTON_LEFT_THUMB,GAMEPAD_BUTTON_RIGHT_THUMB};
    for (int button : buttons) if (IsGamepadButtonDown(device, button)) return false;
    constexpr int axes[]{GAMEPAD_AXIS_LEFT_X,GAMEPAD_AXIS_LEFT_Y,GAMEPAD_AXIS_RIGHT_X,GAMEPAD_AXIS_RIGHT_Y};
    for (int axis : axes) if (std::abs(GetGamepadAxisMovement(device, axis)) > .4f) return false;
    return true;
}
void publishCaptureNeutral() {
    VirtualPadInput input;
    input.connected = true;
    input.buttons = 0xffff;
    input.axes = {127,127,127,127};
    input.pressure.fill(255);
    drakengard::publishVirtualPadInput(input);
    drakengard::gameInputPublish(0, input);
}
bool directMouseAllowed() {
    const char* legacy=std::getenv("DRAKENGARD_LEGACY_PAD");
    const char* hidden=std::getenv("DRAKENGARD_DIAGNOSTIC_HIDDEN");
    return drakengard::isKeyboardDevice(controlSettings.activeProfile().device) &&
        !(legacy && legacy[0]=='1' && legacy[1]=='\0') &&
        !std::getenv("DRAKENGARD_PAD_CONTROL") &&
        !(hidden && std::strcmp(hidden,"1")==0) &&
        !drakengard::testMenuEnabled();
}
}
void releaseDirectMouseCapture() {
    if (mouseCaptured && IsWindowReady()) EnableCursor();
    mouseCaptured=false;
    discardMouseSample=false;
    drakengard::directInputResetMouseLook();
}
void pollDirectMouseCapture() {
    if (!IsWindowReady()) return;
    const bool active=directMouseAllowed() && IsWindowFocused() &&
        !IsWindowState(FLAG_WINDOW_HIDDEN) && !IsWindowState(FLAG_WINDOW_MINIMIZED) &&
        drakengard::directInputCameraControlActive();
    if (!active) {
        releaseDirectMouseCapture();
        return;
    }
    if (!mouseCaptured) {
        DisableCursor();
        mouseCaptured=true;
        discardMouseSample=true;
        drakengard::directInputResetMouseAccumulation();
    }
    const Vector2 delta=GetMouseDelta();
    if (discardMouseSample) {
        discardMouseSample=false;
        return;
    }
    drakengard::directInputAccumulateMouse(delta.x,delta.y);
}
void pollVirtualPadInput() {
    if (!std::getenv("DRAKENGARD_VIRTUAL_PAD")) return;
    const bool captureNow=drakengard::testMenuBindingCaptureActive();
    if (!drakengard::testMenuEnabled()) captureSuppressed=false;
    else if (captureNow) captureSuppressed=true;
    if (const char* commandPath=std::getenv("DRAKENGARD_PAD_CONTROL")) {
        if (captureSuppressed) {
            if (!captureNow && physicalControlsReleased(controlSettings.activeProfile())) captureSuppressed=false;
            if (captureSuppressed) { publishCaptureNeutral(); return; }
        }
        static bool wasMinimized=false;
        const bool minimized=IsWindowState(FLAG_WINDOW_MINIMIZED);
        if (minimized!=wasMinimized) {
            std::cerr << "[diagnostic-host] minimized=" << minimized
                      << " always_run=" << hostPadWindowRunsAlways() << '\n';
            wasMinimized=minimized;
        }
        // Explicit diagnostic controller source. This feeds the existing host
        // snapshot/SIO2 path, never guest memory or a Windows input API.
        drakengard::PadControlFileBuffer bytes;
        const auto size=drakengard::readPadControlFile(commandPath,bytes);
        static drakengard::PadControl controller;
        const auto now=std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        VirtualPadInput input; input.connected=true;
        const auto command=controller.sampleInput({bytes.data(),size},now);
        input.buttons=command.buttons;input.axes=command.axes;
        constexpr unsigned pressureBits[]{5,7,4,6,12,13,14,15,10,11,8,9};
        for (unsigned i=0;i<12;++i) input.pressure[i]=(input.buttons&(1u<<pressureBits[i]))?0:255;
        static uint16_t previous=0xffff;
        if (input.buttons!=previous) {
            std::cerr << "[host-pad-control] buttons=0x" << std::hex << input.buttons << std::dec << '\n';
            previous=input.buttons;
        }
        drakengard::publishVirtualPadInput(input);
        drakengard::gameInputPublish(0, input);
        return;
    }
    const bool focused=IsWindowFocused();
    const auto arrowMask=pollHostArrowInput(focused);
    configureEscapeExitKey();
    drakengard::RawInputState raw;
    // GLFW may deliver down and up between two rendered frames. Consume its
    // real key-down queue so a short host tap survives for one input snapshot.
    std::array<bool,512> pressed{};
    for (int key=GetKeyPressed();key;key=GetKeyPressed()) {
        if (key>0 && key<int(pressed.size())) pressed[key]=true;
        static unsigned traced=0;
        if (traced++<32) std::cerr << "[host-pad-key] raylib_key=" << key << '\n';
    }
    const auto& profile=controlSettings.activeProfile();
    if (focused) {
        if (drakengard::isKeyboardDevice(profile.device)) {
            for (std::size_t i=0;i<raw.keyDown.size();++i) {
                const auto code=raylibKey(static_cast<drakengard::ControlKey>(i));
                if (code==KEY_NULL) continue;
                raw.keyDown[i]=IsKeyDown(code);
                raw.keyTapped[i]=code>0 && code<int(pressed.size()) && pressed[code];
            }
            raw.keyDown[static_cast<std::size_t>(drakengard::ControlKey::Up)] |= (arrowMask&(1u<<4))!=0;
            raw.keyDown[static_cast<std::size_t>(drakengard::ControlKey::Right)] |= (arrowMask&(1u<<5))!=0;
            raw.keyDown[static_cast<std::size_t>(drakengard::ControlKey::Down)] |= (arrowMask&(1u<<6))!=0;
            raw.keyDown[static_cast<std::size_t>(drakengard::ControlKey::Left)] |= (arrowMask&(1u<<7))!=0;
        } else {
            const int device=drakengard::gamepadIndex(profile.device);
            raw.gamepadConnected=device>=0 && IsGamepadAvailable(device);
            if (raw.gamepadConnected) {
                constexpr int buttons[]{
                    GAMEPAD_BUTTON_RIGHT_FACE_DOWN, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT,
                    GAMEPAD_BUTTON_RIGHT_FACE_UP, GAMEPAD_BUTTON_RIGHT_FACE_LEFT,
                    GAMEPAD_BUTTON_LEFT_FACE_UP, GAMEPAD_BUTTON_LEFT_FACE_DOWN,
                    GAMEPAD_BUTTON_LEFT_FACE_LEFT, GAMEPAD_BUTTON_LEFT_FACE_RIGHT,
                    GAMEPAD_BUTTON_MIDDLE_RIGHT, GAMEPAD_BUTTON_MIDDLE_LEFT,
                    GAMEPAD_BUTTON_LEFT_TRIGGER_1, GAMEPAD_BUTTON_RIGHT_TRIGGER_1,
                    GAMEPAD_BUTTON_LEFT_TRIGGER_2, GAMEPAD_BUTTON_RIGHT_TRIGGER_2,
                    GAMEPAD_BUTTON_LEFT_THUMB, GAMEPAD_BUTTON_RIGHT_THUMB
                };
                for (std::size_t i=0;i<raw.padButtons.size();++i)
                    raw.padButtons[i]=IsGamepadButtonDown(device,buttons[i]);
                constexpr int axes[]{GAMEPAD_AXIS_LEFT_X,GAMEPAD_AXIS_LEFT_Y,GAMEPAD_AXIS_RIGHT_X,GAMEPAD_AXIS_RIGHT_Y};
                for (std::size_t i=0;i<raw.padAxes.size();++i)
                    raw.padAxes[i]=GetGamepadAxisMovement(device,axes[i]);
            }
        }
    }
    if (captureSuppressed) {
        const bool active = std::any_of(raw.keyDown.begin(), raw.keyDown.end(), [](bool down){return down;}) ||
            std::any_of(raw.keyTapped.begin(), raw.keyTapped.end(), [](bool tapped){return tapped;}) ||
            std::any_of(raw.padButtons.begin(), raw.padButtons.end(), [](bool down){return down;}) ||
            std::any_of(raw.padAxes.begin(), raw.padAxes.end(), [](float axis){return std::abs(axis) > .4f;});
        if (!captureNow && !active && physicalControlsReleased(controlSettings.activeProfile())) captureSuppressed=false;
        if (captureSuppressed) { publishCaptureNeutral(); return; }
    }
    const auto mapped=drakengard::mapInput(controlSettings.activeProfile(),raw);
    VirtualPadInput input; input.connected=true; input.cancelPending=!focused;
    input.buttons=mapped.buttons; input.axes=mapped.axes;
    for (std::size_t i=0;i<input.pressure.size();++i) input.pressure[i]=mapped.pressure[i];
    static uint16_t previous=0xffff;
    if (input.buttons!=previous) {
        std::cerr << "[host-pad-input] buttons=0x" << std::hex << input.buttons << std::dec
                  << " focused=" << focused << '\n';
        previous=input.buttons;
    }
    drakengard::publishVirtualPadInput(input);
    drakengard::gameInputPublish(0, input);
}
