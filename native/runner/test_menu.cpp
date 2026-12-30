#include "test_menu.h"

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "raylib.h"
#include "host_pad_input.h"
#include "gs_present_rate.h"
#include "ControlMapper.h"
#include "IniFile.h"
#include "gs_field_diagnostic.h"
#include "direct_input.h"
#include "perf_overlay.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <limits>
#include <mutex>
#include <atomic>
#include <deque>
#include <sstream>
#include <fstream>
#include <system_error>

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
std::recursive_mutex uiMutex;
TestMenuNativeInput nativeInput{};
bool nativeInputActive{};
std::atomic<float> pointerX{}, pointerY{};
std::mutex uiActionMutex;
std::deque<HostUiAction> queuedUiActions;
Snapshot latest;
std::atomic<bool> enabled{};
config::ConfigManager* configManager{};
std::filesystem::path bindingsDir;
ActionBindingsRefresh applyBindings;
int captureType{-1}, captureIndex{-1};
bool bindingCaptureCompleted{};
bool paused;
unsigned steps;
bool loggedEntry;
bool loggedPause;
bool inputPass, drawPass;
static std::array<bool, 4> axisCaptureArmed{};
static int view{}, page{}, debugPage{}, bindingScroll{}, contextIndex{};
static std::string error, loadedProfile, loadedDevice;
static ActionBindings bindings;
static std::vector<std::string> contexts;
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
    if (drawPass) DrawText(value.c_str(), x, y, size, RAYWHITE);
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
    const Vector2 pointer = inputPass && nativeInputActive ? Vector2{nativeInput.mouseX,nativeInput.mouseY} :
        drawPass ? Vector2{pointerX.load(std::memory_order_relaxed),pointerY.load(std::memory_order_relaxed)} : GetMousePosition();
    const bool hover = CheckCollisionPointRec(pointer, r);
    if (drawPass) {
        DrawRectangleRec(r, hover ? DARKBLUE : BLUE);
        DrawRectangleLinesEx(r, 1, SKYBLUE);
        DrawText(label, static_cast<int>(r.x) + 6, static_cast<int>(r.y) + 5, 14, RAYWHITE);
    }
    return inputPass && hover && (nativeInputActive ? nativeInput.mouseLeftTapped : IsMouseButtonPressed(MOUSE_BUTTON_LEFT));
}
std::filesystem::path bindingsPath(const std::string& profile) {
    return actionBindingsPath(bindingsDir, profile);
}
bool safeExistingFile(const std::filesystem::path& path, bool& exists, std::string* error) {
    std::error_code ec;
    const auto parentStatus = std::filesystem::symlink_status(path.parent_path(), ec);
    if (!ec && std::filesystem::exists(parentStatus) &&
        (std::filesystem::is_symlink(parentStatus) || !std::filesystem::is_directory(parentStatus))) {
        if (error) *error = "Bindings directory is not a regular directory";
        return false;
    }
    if (ec != std::errc::no_such_file_or_directory && ec) {
        if (error) *error = ec.message();
        return false;
    }
    ec.clear();
    const auto status = std::filesystem::symlink_status(path, ec);
    if (ec == std::errc::no_such_file_or_directory) { exists = false; return true; }
    if (ec) { if (error) *error = ec.message(); return false; }
    exists = std::filesystem::exists(status);
    if (exists && (std::filesystem::is_symlink(status) || !std::filesystem::is_regular_file(status))) {
        if (error) *error = "Bindings path is not a regular file";
        return false;
    }
    return true;
}
bool readFileBytes(const std::filesystem::path& path, std::string& bytes, std::string* error) {
    const auto fail = [&] {
        bytes.clear();
        if (error) *error = "Could not read existing bindings file";
        return false;
    };
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return fail();
    const auto end = input.tellg();
    if (end < 0) return fail();
    const auto size = static_cast<std::streamoff>(end);
    if (size < 0 || static_cast<uintmax_t>(size) > bytes.max_size() ||
        size > std::numeric_limits<std::streamsize>::max()) return fail();
    if (!input.seekg(0, std::ios::beg)) return fail();
    bytes.resize(static_cast<std::size_t>(size));
    if (size != 0) {
        input.read(bytes.data(), static_cast<std::streamsize>(size));
        if (!input || input.gcount() != static_cast<std::streamsize>(size)) return fail();
    }
    return true;
}
bool restoreBindingsFile(const std::filesystem::path& path, bool existed, const std::string& bytes,
                         std::string* error) {
    if (existed) {
        return config::writeAtomic(path, bytes, error);
    } else {
        std::error_code ec;
        const bool removed = std::filesystem::remove(path, ec);
        if (ec) { if (error) *error = ec.message(); return false; }
        (void)removed;
        if (error) error->clear();
        return true;
    }
}
bool updateSettings(config::DrakengardConfig& snapshot, std::string* error) {
    return configManager && configManager->updateControls(snapshot.controls, error);
}
std::string tokenText(const ActionBinding& binding) {
    return std::string(bindingName(binding));
}
bool setBindingWithSwap(ActionBindings& candidate, const ActionDescriptor& target,
                        const Binding& next, std::string* error) {
    const auto previous = candidate.binding(target.context, target.id);
    if (!bindingIsNone(next)) {
        for (const auto& descriptor : actionCatalog()) {
            if (descriptor.output == target.output ||
                !(candidate.binding(descriptor.context, descriptor.id) == next)) continue;
            if (!candidate.setBinding(descriptor.context, descriptor.id, previous)) {
                if (error) *error = "Cannot swap action binding";
                return false;
            }
            break;
        }
    }
    if (!candidate.setBinding(target.context, target.id, next)) {
        if (error) *error = "Cannot set action binding";
        return false;
    }
    return true;
}
}

void configureTestMenu(bool value, config::ConfigManager* config) {
    enabled.store(value);
    liveFpsOverlayHidden().store(value, std::memory_order_relaxed);
    if (config) configManager = config;
}

void configureTestMenuControls(const std::filesystem::path& configDir, ActionBindingsRefresh callback) {
    bindingsDir = configDir;
    applyBindings = std::move(callback);
}

bool testMenuEnabled() {
    return enabled.load();
}

bool testMenuBindingCaptureActive() {
    std::lock_guard lock(uiMutex);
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

void testMenuLayout();

void testMenuQueueUiAction(HostUiAction action) {
    std::lock_guard lock(uiActionMutex);
    queuedUiActions.push_back(action);
}

void testMenuApplyMainUiActions() {
    if (!IsWindowReady()) return;
    std::deque<HostUiAction> actions;
    {
        std::lock_guard lock(uiActionMutex);
        actions.swap(queuedUiActions);
    }
    for (const auto action : actions) switch (action) {
    case HostUiAction::EnableCursor: EnableCursor(); SetExitKey(KEY_NULL); break;
    case HostUiAction::RestoreExitKey: restoreHostPadExitKey(); break;
    case HostUiAction::ToggleBorderless:
        if (!IsWindowState(FLAG_WINDOW_HIDDEN)) ToggleBorderlessWindowed();
        break;
    case HostUiAction::ArmFieldCapture:
        if (gsFieldHotkeyEnabled()) armGsFieldCapture();
        break;
    case HostUiAction::TogglePerfOverlay: perfOverlayToggleFromMain(); break;
    case HostUiAction::ResetDirectInputMouseLook: directInputResetMouseLook(); break;
    }
}

void testMenuApplyNativeInput(const TestMenuNativeInput& frame) {
    static bool nativeMenuUiOpen{};
    std::lock_guard lock(uiMutex);
    nativeInput=frame; nativeInputActive=true;
    pointerX.store(frame.mouseX,std::memory_order_relaxed); pointerY.store(frame.mouseY,std::memory_order_relaxed);
    if (frame.focused && frame.keyTapped[static_cast<std::size_t>(ControlKey::F10)]) {
        const bool open=!testMenuEnabled(); configureTestMenu(open);
        captureType=captureIndex=-1; bindingCaptureCompleted=false;
        if (!open) resume();
    }
    if (testMenuEnabled() && !nativeMenuUiOpen) {
        testMenuQueueUiAction(HostUiAction::EnableCursor); nativeMenuUiOpen=true;
    } else if (!testMenuEnabled() && nativeMenuUiOpen) {
        testMenuQueueUiAction(HostUiAction::RestoreExitKey); nativeMenuUiOpen=false;
    }
    if (!testMenuEnabled()) return;
    inputPass=true; drawPass=false; testMenuLayout(); inputPass=false;
}

void testMenuUpdateInput() {
    std::lock_guard lock(uiMutex);
    if (!IsWindowReady()) return;
    nativeInputActive=false;
    pointerX.store(GetMousePosition().x,std::memory_order_relaxed);
    pointerY.store(GetMousePosition().y,std::memory_order_relaxed);
    if (IsKeyPressed(KEY_F10)) {
        const bool open = !testMenuEnabled(); configureTestMenu(open);
        captureType = captureIndex = -1; bindingCaptureCompleted = false;
        if (open) EnableCursor(); else { resume(); restoreHostPadExitKey(); }
    }
    if (!testMenuEnabled()) return;
    static bool exitKeyDisabled;
    if (!exitKeyDisabled) { SetExitKey(KEY_NULL); exitKeyDisabled = true; }
    inputPass = true; drawPass = false; testMenuLayout(); inputPass = false;
}

void testMenuDrawOverlay() {
    std::lock_guard lock(uiMutex);
    if (!IsWindowReady() || !testMenuEnabled()) return;
    inputPass = false; drawPass = true; testMenuLayout(); drawPass = false;
}

void testMenuLayout() {
    Snapshot s;
    { std::lock_guard lock(mutex); s = latest; }
    if (drawPass) {
        DrawRectangle(18, 18, 780, 500, Fade(BLACK, 0.88f));
        DrawRectangleLines(18, 18, 780, 500, SKYBLUE);
    }
    text(32, 24, "TEST MENU  |  F10 close", 18);
    const int fps = liveFpsValue().load(std::memory_order_relaxed);
    text(330, 28, fps < 0 ? "FPS: --" : TextFormat("FPS: %d", fps), 18);
    if (button({568, 24, 96, 26}, "Control")) { view = 0; captureType = captureIndex = -1; }
    if (button({670, 24, 112, 26}, "Diagnostics")) { view = 1; captureType = captureIndex = -1; }
    if (view == 0) {
        const char* tabs[] = {"Profiles", "Actions", "Axes", "Mouse"};
        for (int i = 0; i < 4; ++i)
            if (button({32.f + i * 112.f, 62, 104, 26}, tabs[i])) {
                if (page != i) captureType = captureIndex = -1;
                page = i;
            }
        if (!configManager) text(32, 104, "Configuration unavailable");
        else {
            auto snapshot = configManager->snapshot();
            auto& controls = snapshot.controls;
            auto profileIt = controls.profiles.find(controls.active);
            if (profileIt == controls.profiles.end()) text(32, 104, "Control profile unavailable");
            else if (page == 0) {
                auto& profile = profileIt->second;
                std::vector<std::string> names;
                for (const auto& [name, unused] : controls.profiles) { (void)unused; names.push_back(name); }
                auto selected = std::find(names.begin(), names.end(), controls.active);
                int index = selected == names.end() ? 0 : static_cast<int>(selected - names.begin());
                if (button({32, 110, 42, 28}, "<") && names.size() > 1) {
                    captureType = captureIndex = -1;
                    controls.active = names[(index + static_cast<int>(names.size()) - 1) % names.size()];
                    if (updateSettings(snapshot, &error)) error.clear();
                }
                if (button({78, 110, 42, 28}, ">") && names.size() > 1) {
                    captureType = captureIndex = -1;
                    controls.active = names[(index + 1) % names.size()];
                    if (updateSettings(snapshot, &error)) error.clear();
                }
                text(132, 116, TextFormat("Profile: %s", controls.active.c_str()));
                if (button({32, 150, 42, 28}, "-")) {
                    captureType = captureIndex = -1;
                    std::string next = profile.device;
                    if (isKeyboardDevice(next)) next = "keyboard";
                    else { const int n = gamepadIndex(next); next = n <= 0 ? "keyboard" : "gamepad" + std::to_string(n - 1); }
                    if (next != profile.device) {
                        const auto oldProfile = profile;
                        const auto oldBindingsPath = bindingsPath(controls.active);
                        bool hadFile{};
                        std::string operationError;
                        if (!safeExistingFile(oldBindingsPath, hadFile, &operationError)) error = operationError;
                        else {
                            std::string oldBytes;
                            bool previousRead = !hadFile;
                            if (hadFile) previousRead = readFileBytes(oldBindingsPath, oldBytes, &operationError);
                            auto newBindings = ActionBindings::defaults(controls.active, next);
                            newBindings.profile = controls.active;
                            newBindings.device = next;
                            if (!previousRead) error = operationError;
                            else if (!newBindings.saveFile(oldBindingsPath, &operationError)) error = operationError;
                            else {
                                profile = ControlSettings::defaultProfile(next);
                                profile.axes = oldProfile.axes;
                                if (!updateSettings(snapshot, &operationError)) {
                                    if (previousRead) {
                                        std::string rollbackError;
                                        if (!restoreBindingsFile(oldBindingsPath, hadFile, oldBytes, &rollbackError))
                                            operationError += "; bindings rollback failed: " + rollbackError;
                                    }
                                    error = operationError;
                                } else { error.clear(); loadedProfile.clear(); }
                            }
                        }
                    }
                }
                if (button({78, 150, 42, 28}, "+")) {
                    captureType = captureIndex = -1;
                    std::string next = isKeyboardDevice(profile.device) ? "gamepad0" :
                        "gamepad" + std::to_string(std::min<long long>(std::numeric_limits<int>::max(), static_cast<long long>(gamepadIndex(profile.device)) + 1));
                    const auto path = bindingsPath(controls.active);
                    bool hadFile{}; std::string operationError;
                    if (!safeExistingFile(path, hadFile, &operationError)) error = operationError;
                    else {
                        std::string oldBytes;
                        bool previousRead = !hadFile;
                        if (hadFile) previousRead = readFileBytes(path, oldBytes, &operationError);
                        auto newBindings = ActionBindings::defaults(controls.active, next);
                        newBindings.profile = controls.active;
                        newBindings.device = next;
                        if (!previousRead) error = operationError;
                        else if (!newBindings.saveFile(path, &operationError)) error = operationError;
                        else {
                            const auto axes = profile.axes;
                            profile = ControlSettings::defaultProfile(next); profile.axes = axes;
                            if (!updateSettings(snapshot, &operationError)) {
                                if (previousRead) {
                                    std::string rollbackError;
                                    if (!restoreBindingsFile(path, hadFile, oldBytes, &rollbackError))
                                        operationError += "; bindings rollback failed: " + rollbackError;
                                }
                                error = operationError;
                            } else { error.clear(); loadedProfile.clear(); }
                        }
                    }
                }
                text(132, 156, TextFormat("Device: %s", profile.device.c_str()));
                if (!error.empty()) text(32, 274, error, 13);
            } else if (page == 1) {
                const auto profileName = controls.active;
                const auto device = profileIt->second.device;
                if (inputPass && (loadedProfile != profileName || loadedDevice != device)) {
                    captureType = captureIndex = -1;
                    loadedProfile = profileName; loadedDevice = device;
                    bindings = ActionBindings::fromProfile(profileName, profileIt->second);
                    const auto path = bindingsPath(profileName);
                    bool exists{}; std::string why;
                    if (!safeExistingFile(path, exists, &why)) error = why;
                    else if (exists && !bindings.loadFile(path, profileName, device, &why)) error = "Bindings load failed: " + why;
                    else if (!exists) error = "Bindings file missing; using control profile";
                    else error.clear();
                }
                if (inputPass) {
                    contexts.clear();
                    for (const auto& action : actionCatalog())
                        if (std::find(contexts.begin(), contexts.end(), action.context) == contexts.end())
                            contexts.emplace_back(action.context);
                }
                if (!contexts.empty()) {
                    if (inputPass) contextIndex = std::clamp(contextIndex, 0, static_cast<int>(contexts.size()) - 1);
                    if (button({32, 102, 36, 26}, "<")) {
                        captureType = captureIndex = -1;
                        bindingScroll = 0;
                        contextIndex = (contextIndex + contexts.size() - 1) % contexts.size();
                    }
                    if (button({72, 102, 36, 26}, ">")) {
                        captureType = captureIndex = -1;
                        bindingScroll = 0;
                        contextIndex = (contextIndex + 1) % contexts.size();
                    }
                    const std::string context = contexts[contextIndex];
                    text(118, 108, context);
                    if (inputPass) bindingScroll -= static_cast<int>(nativeInputActive ? nativeInput.mouseWheel : GetMouseWheelMove());
                    std::vector<const ActionDescriptor*> actions;
                    for (const auto& action : actionCatalog()) if (action.context == context) actions.push_back(&action);
                    if (inputPass) bindingScroll = std::clamp(bindingScroll, 0, std::max(0, static_cast<int>(actions.size()) - 12));
                    int row = 0;
                    for (int i = bindingScroll; i < static_cast<int>(actions.size()) && row < 12; ++i, ++row) {
                        const auto* action = actions[i]; const int y = 136 + row * 24;
                        const auto current = bindings.binding(action->context, action->id);
                        text(32, y + 4, std::string(action->id));
                    if (button({300, float(y), 330, 22}, captureType >= 0 && captureIndex == i ?
                                (isKeyboardDevice(device) ? "Press key..." : "Press pad button...") :
                                TextFormat("%s", tokenText(current).c_str()))) {
                            captureType = isKeyboardDevice(device) ? 0 : 1;
                            captureIndex = i;
                        }
                    }
                    if (captureType >= 0 && button({644, 102, 86, 24}, "Cancel")) captureType = captureIndex = -1;
                    const int gamepad = gamepadIndex(device);
                    auto commit = [&](const ActionDescriptor* action, Binding binding) {
                        if (!action) { error = "Captured action is no longer available"; return; }
                        auto candidate = bindings;
                        std::string why;
                        if (!setBindingWithSwap(candidate, *action, binding, &why)) { error = why; return; }
                        const auto validation = candidate.validate(); const auto conflicts = candidate.findConflicts();
                        if (!validation.empty() || !conflicts.empty()) { error = !validation.empty() ? validation.front() : conflicts.front(); return; }
                        const auto path = bindingsPath(profileName);
                        bool existed{};
                        if (!safeExistingFile(path, existed, &why)) { error = why; return; }
                        std::string previous;
                        if (existed && !readFileBytes(path, previous, &why)) { error = why; return; }
                        if (!candidate.saveFile(path, &why)) { error = why; return; }
                        if (!applyBindings || !applyBindings(candidate, &why)) {
                            error = why.empty() ? "Runtime rejected bindings" : why;
                            std::string rollbackError;
                            if (!restoreBindingsFile(path, existed, previous, &rollbackError))
                                error += "; bindings rollback failed: " + rollbackError;
                        } else { bindings = std::move(candidate); error.clear(); }
                    };
                    const auto captureAt = [&](int selected) -> const ActionDescriptor* {
                        if (selected < 0 || selected >= static_cast<int>(actions.size())) return nullptr;
                        const auto* action = actions[selected];
                        return action->context == context ? action : nullptr;
                    };
                    if (inputPass && captureType == 0 && captureIndex >= 0 && captureIndex < static_cast<int>(actions.size())) {
                        if (nativeInputActive) {
                            for (std::size_t key=1; key<static_cast<std::size_t>(ControlKey::Count); ++key) if (nativeInput.keyTapped[key] && key!=static_cast<std::size_t>(ControlKey::F10)) {
                                commit(captureAt(captureIndex), Binding{static_cast<ControlKey>(key)});
                                bindingCaptureCompleted=true; captureType=captureIndex=-1; break;
                            }
                        } else for (int key = GetKeyPressed(); key; key = GetKeyPressed()) if (key != KEY_F10) {
                            const auto mapped = hostControlKeyFromRaylibKey(key);
                            if (mapped != ControlKey::None) { commit(captureAt(captureIndex), Binding{mapped}); bindingCaptureCompleted = true; captureType = captureIndex = -1; break; }
                        }
                    } else if (inputPass && captureType == 1 && captureIndex >= 0 && captureIndex < static_cast<int>(actions.size()) &&
                               (nativeInputActive ? nativeInput.focused && nativeInput.gamepadConnected : gamepad >= 0 && IsGamepadAvailable(gamepad))) {
                        constexpr int buttons[]{GAMEPAD_BUTTON_RIGHT_FACE_DOWN,GAMEPAD_BUTTON_RIGHT_FACE_RIGHT,
                            GAMEPAD_BUTTON_RIGHT_FACE_UP,GAMEPAD_BUTTON_RIGHT_FACE_LEFT,GAMEPAD_BUTTON_LEFT_FACE_UP,
                            GAMEPAD_BUTTON_LEFT_FACE_DOWN,GAMEPAD_BUTTON_LEFT_FACE_LEFT,GAMEPAD_BUTTON_LEFT_FACE_RIGHT,
                            GAMEPAD_BUTTON_MIDDLE_RIGHT,GAMEPAD_BUTTON_MIDDLE_LEFT,GAMEPAD_BUTTON_LEFT_TRIGGER_1,
                            GAMEPAD_BUTTON_RIGHT_TRIGGER_1,GAMEPAD_BUTTON_LEFT_TRIGGER_2,GAMEPAD_BUTTON_RIGHT_TRIGGER_2,
                            GAMEPAD_BUTTON_LEFT_THUMB,GAMEPAD_BUTTON_RIGHT_THUMB};
                        constexpr PadToken tokens[]{PadToken::SOUTH,PadToken::EAST,PadToken::NORTH,PadToken::WEST,
                            PadToken::DPAD_UP,PadToken::DPAD_DOWN,PadToken::DPAD_LEFT,PadToken::DPAD_RIGHT,
                            PadToken::START,PadToken::SELECT,PadToken::L1,PadToken::R1,PadToken::L2,PadToken::R2,
                            PadToken::L3,PadToken::R3};
                        for (int i = 0; i < 16; ++i) if (nativeInputActive ? nativeInput.padTapped[i] : IsGamepadButtonPressed(gamepad, buttons[i])) {
                            commit(captureAt(captureIndex), Binding{tokens[i]});
                            bindingCaptureCompleted = true; captureType = captureIndex = -1; break;
                        }
                    }
                    if (button({32, 456, 120, 24}, "Reset layout")) {
                        captureType = captureIndex = -1;
                        auto defaultsBindings = ActionBindings::defaults(profileName, device);
                        std::string why;
                        const auto path = bindingsPath(profileName);
                        bool existed{};
                        std::string previous;
                        if (!safeExistingFile(path, existed, &why)) error = why;
                        else {
                            bool previousRead = !existed;
                            if (existed) previousRead = readFileBytes(path, previous, &why);
                            if (previousRead && defaultsBindings.profile == profileName &&
                                defaultsBindings.device == device && defaultsBindings.validate().empty() &&
                                defaultsBindings.findConflicts().empty() &&
                                defaultsBindings.saveFile(path, &why) && applyBindings && applyBindings(defaultsBindings, &why)) {
                                bindings = std::move(defaultsBindings); error.clear();
                            } else {
                                error = why.empty() ? "Could not apply default bindings" : why;
                                if (previousRead) {
                                    std::string rollbackError;
                                    if (!restoreBindingsFile(path, existed, previous, &rollbackError))
                                        error += "; bindings rollback failed: " + rollbackError;
                                }
                            }
                        }
                    }
                }
                if (!error.empty()) text(32, 430, error, 13);
            } else if (page == 2) {
                static const char* axisNames[] = {"LX", "LY", "RX", "RY"};
                bool changed = false;
                for (int i = 0; i < 4; ++i) {
                    auto& axis = profileIt->second.axes[i]; const int y = 110 + i * 78;
                    text(32, y + 5, axisNames[i]);
                    if (button({88, float(y), 30, 28}, "-")) {
                        const auto previous = axis.deadzone;
                        axis.deadzone = std::clamp(axis.deadzone - .05, 0., 1.);
                        changed |= axis.deadzone != previous;
                    }
                    text(126, y + 5, TextFormat("Deadzone %.2f", axis.deadzone));
                    if (button({242, float(y), 30, 28}, "+")) {
                        const auto previous = axis.deadzone;
                        axis.deadzone = std::clamp(axis.deadzone + .05, 0., 1.);
                        changed |= axis.deadzone != previous;
                    }
                    if (button({286, float(y), 30, 28}, "-")) {
                        const auto previous = axis.sensitivity;
                        axis.sensitivity = std::clamp(axis.sensitivity - .1, .1, 4.);
                        changed |= axis.sensitivity != previous;
                    }
                    text(324, y + 5, TextFormat("Sensitivity %.1f", axis.sensitivity));
                    if (button({438, float(y), 30, 28}, "+")) {
                        const auto previous = axis.sensitivity;
                        axis.sensitivity = std::clamp(axis.sensitivity + .1, .1, 4.);
                        changed |= axis.sensitivity != previous;
                    }
                    if (button({484, float(y), 120, 28}, axis.invert ? "Invert: on" : "Invert: off")) {
                        axis.invert = !axis.invert;
                        changed = true;
                    }
                }
                if (changed && updateSettings(snapshot, &error)) error.clear();
                if (button({32, 414, 112, 28}, "Reset axes")) {
                    const auto defaults = ControlSettings::defaultProfile(profileIt->second.device).axes;
                    if (profileIt->second.axes != defaults) {
                        profileIt->second.axes = defaults;
                        if (updateSettings(snapshot, &error)) error.clear();
                    } else error.clear();
                }
                if (!error.empty()) text(32, 458, error, 13);
            } else {
                auto mouse = snapshot.mouse; bool changed = false;
                if (button({32, 112, 34, 28}, "-")) { mouse.sensitivity = std::clamp(mouse.sensitivity - .0005f, .0001f, 1.f); changed = true; }
                text(74, 117, TextFormat("Sensitivity %.4f", mouse.sensitivity));
                if (button({270, 112, 34, 28}, "+")) { mouse.sensitivity = std::clamp(mouse.sensitivity + .0005f, .0001f, 1.f); changed = true; }
                if (button({32, 154, 150, 28}, mouse.invertX ? "Invert X: on" : "Invert X: off")) { mouse.invertX = !mouse.invertX; changed = true; }
                if (button({190, 154, 150, 28}, mouse.invertY ? "Invert Y: on" : "Invert Y: off")) { mouse.invertY = !mouse.invertY; changed = true; }
                if (button({32, 196, 34, 28}, "-")) { mouse.centerRate = std::clamp(mouse.centerRate - .01f, 0.f, 1.f); changed = true; }
                text(74, 201, TextFormat("Center rate %.2f", mouse.centerRate));
                if (button({270, 196, 34, 28}, "+")) { mouse.centerRate = std::clamp(mouse.centerRate + .01f, 0.f, 1.f); changed = true; }
                if (changed && configManager->updateMouse(mouse, &error)) error.clear();
                if (!error.empty()) text(32, 244, error, 14);
            }
        }
    } else {
    const auto tapped=[&](ControlKey key,int fallback) { return nativeInputActive ? nativeInput.focused && nativeInput.keyTapped[static_cast<std::size_t>(key)] : IsKeyPressed(fallback); };
    if (inputPass && (tapped(ControlKey::P,KEY_P) || tapped(ControlKey::F1,KEY_F1))) togglePause();
    if (inputPass && tapped(ControlKey::Space,KEY_SPACE)) requestStep();
    if (inputPass && tapped(ControlKey::R,KEY_R)) resume();
    if (inputPass && tapped(ControlKey::PageUp,KEY_PAGE_UP)) debugPage = (debugPage + 4) % 5;
    if (inputPass && tapped(ControlKey::PageDown,KEY_PAGE_DOWN)) debugPage = (debugPage + 1) % 5;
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
