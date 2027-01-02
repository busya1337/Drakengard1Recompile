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
#include <thread>
#include <sstream>
#include <fstream>
#include <system_error>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <cstdarg>
#include <cstdio>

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
struct MenuDrawCommand {
    enum class Kind { Text, Rect, RectLines } kind{};
    Rectangle rect{};
    std::string value;
    int x{}, y{}, size{};
    Color color{};
    bool hover{};
};
using MenuDrawList = std::vector<MenuDrawCommand>;
std::mutex drawMutex;
std::shared_ptr<const MenuDrawList> publishedDrawList;
MenuDrawList buildingDrawList;
std::mutex persistenceMutex;
std::condition_variable persistenceCv;
std::deque<std::function<void()>> persistenceQueue;
std::thread persistenceThread;
bool persistenceStopping{}, persistenceAccepting{true};
config::DrakengardConfig cachedConfig{};
config::DrakengardConfig persistedConfig{};
bool cachedConfigAvailable{};
TestMenuNativeInput nativeInput{};
TestMenuNativeInput queuedNativeInput{};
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
std::atomic<bool> publishedCaptureActive{}, publishedCaptureCompleted{};
bool nativeInputPending{};
bool nativeMenuUiOpen{};
bool paused;
unsigned steps;
bool loggedEntry;
bool loggedPause;
bool inputPass, drawPass;
static std::array<bool, 4> axisCaptureArmed{};
static int view{}, page{}, debugPage{}, bindingScroll{}, contextIndex{};
static std::string error, loadedProfile, loadedDevice;
static ActionBindings bindings;
static ActionBindings persistedBindings;
static uint64_t controlsRevision{}, mouseRevision{}, bindingsRevision{}, loadToken{};
static bool bindingsReady{};
static bool deviceChangePending{};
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
    if (drawPass) buildingDrawList.push_back({MenuDrawCommand::Kind::Text, {}, value, x, y, size, RAYWHITE});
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
std::string formatText(const char* format, ...) {
    char buffer[2048];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    return buffer;
}
bool button(Rectangle r, const char* label) {
    const Vector2 pointer = nativeInputActive ? Vector2{nativeInput.mouseX,nativeInput.mouseY} :
        Vector2{pointerX.load(std::memory_order_relaxed),pointerY.load(std::memory_order_relaxed)};
    const bool hover = pointer.x >= r.x && pointer.x <= r.x + r.width &&
                       pointer.y >= r.y && pointer.y <= r.y + r.height;
    if (drawPass) {
        buildingDrawList.push_back({MenuDrawCommand::Kind::Rect, r, {}, 0, 0, 0, hover ? DARKBLUE : BLUE, hover});
        buildingDrawList.push_back({MenuDrawCommand::Kind::RectLines, r, {}, 0, 0, 0, SKYBLUE, hover});
        buildingDrawList.push_back({MenuDrawCommand::Kind::Text, {}, label, static_cast<int>(r.x) + 6, static_cast<int>(r.y) + 5, 14, RAYWHITE, hover});
    }
    return inputPass && hover && (nativeInputActive ? nativeInput.mouseLeftTapped : IsMouseButtonPressed(MOUSE_BUTTON_LEFT));
}
bool editableButton(Rectangle r, const char* label) {
    const bool pressed = button(r, label);
    return pressed && !deviceChangePending;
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
void startPersistenceLocked() {
    if (persistenceThread.joinable()) return;
    persistenceThread = std::thread([] {
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock lock(persistenceMutex);
                persistenceCv.wait(lock, [] { return persistenceStopping || !persistenceQueue.empty(); });
                if (persistenceQueue.empty() && persistenceStopping) return;
                task = std::move(persistenceQueue.front());
                persistenceQueue.pop_front();
            }
            if (const char* delay = std::getenv("DRAKENGARD_MENU_SAVE_DELAY_MS"))
                std::this_thread::sleep_for(std::chrono::milliseconds(std::clamp(std::atoi(delay), 0, 10000)));
            task();
        }
    });
}
bool queuePersistence(std::function<void()> task) {
    {
        std::lock_guard lock(persistenceMutex);
        if (!persistenceAccepting) return false;
        persistenceQueue.push_back(std::move(task));
        startPersistenceLocked();
    }
    persistenceCv.notify_one();
    return true;
}
bool updateSettings(config::DrakengardConfig& snapshot, std::string* operationError) {
    if (!cachedConfigAvailable) { if (operationError) *operationError = "Configuration unavailable"; return false; }
    const auto candidate = snapshot;
    const auto revision = ++controlsRevision;
    cachedConfig = candidate;
    if (!queuePersistence([candidate, revision] {
        std::string why;
        const bool ok = configManager && configManager->updateControls(candidate.controls, &why);
        std::lock_guard lock(uiMutex);
        if (ok) persistedConfig.controls = candidate.controls;
        if (revision == controlsRevision) {
            if (!ok) { cachedConfig.controls = persistedConfig.controls; error = why; }
            else { error.clear(); }
        }
    })) {
        cachedConfig.controls = persistedConfig.controls;
        if (operationError) *operationError = "Menu persistence is stopped";
        return false;
    }
    return true;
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
void queueDeviceChange(config::DrakengardConfig snapshot, std::string profileName, std::string next) {
    if (deviceChangePending) return;
    auto& profile = snapshot.controls.profiles[profileName];
    const auto axes = profile.axes;
    profile = ControlSettings::defaultProfile(next);
    profile.axes = axes;
    snapshot.controls.setActiveProfile(profileName);
    snapshot.controls.normalizeActiveProfiles();
    auto bindingsCandidate = ActionBindings::defaults(profileName, next);
    bindingsCandidate.profile = profileName;
    bindingsCandidate.device = next;
    const auto previousConfig = cachedConfig;
    const auto previousBindings = bindings;
    const bool previousBindingsReady = bindingsReady;
    const auto controlsRev = ++controlsRevision;
    const auto bindingRev = ++bindingsRevision;
    ++loadToken;
    cachedConfig = snapshot;
    bindings = bindingsCandidate;
    loadedProfile.clear();
    loadedDevice = next;
    bindingsReady = true;
    deviceChangePending = true;
    if (!queuePersistence([snapshot = std::move(snapshot), bindingsCandidate = std::move(bindingsCandidate),
                           profileName = std::move(profileName), previousConfig, previousBindings,
                           controlsRev, bindingRev]() mutable {
        std::string operationError;
        const auto oldBindingsPath = bindingsPath(profileName);
        bool existed{};
        bool ok = safeExistingFile(oldBindingsPath, existed, &operationError);
        std::string oldBytes;
        if (ok && existed) ok = readFileBytes(oldBindingsPath, oldBytes, &operationError);
        if (ok) ok = bindingsCandidate.saveFile(oldBindingsPath, &operationError);
        if (ok) {
            ok = configManager && configManager->updateControls(snapshot.controls, &operationError);
            if (!ok) {
                std::string rollbackError;
                if (!restoreBindingsFile(oldBindingsPath, existed, oldBytes, &rollbackError))
                    operationError += "; bindings rollback failed: " + rollbackError;
            }
        }
        std::lock_guard lock(uiMutex);
        if (ok) {
            persistedConfig.controls = snapshot.controls;
            persistedBindings = bindingsCandidate;
        }
        if (!ok) {
            if (controlsRev == controlsRevision) cachedConfig.controls = previousConfig.controls;
            if (bindingRev == bindingsRevision) {
                bindings = previousBindings;
                bindingsReady = true;
            }
            error = operationError;
        } else if (controlsRev == controlsRevision || bindingRev == bindingsRevision) {
            error.clear();
        }
        deviceChangePending = false;
    })) {
        cachedConfig = previousConfig;
        bindings = previousBindings;
        bindingsReady = previousBindingsReady;
        deviceChangePending = false;
        error = "Menu persistence is stopped";
    }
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
    cachedConfigAvailable = configManager != nullptr;
    if (configManager) cachedConfig = persistedConfig = configManager->snapshot();
    persistenceStopping = false;
    persistenceAccepting = true;
    controlsRevision = mouseRevision = bindingsRevision = loadToken = 0;
    deviceChangePending = false;
    const auto active = cachedConfig.controls.profiles.find(cachedConfig.controls.active);
    if (active != cachedConfig.controls.profiles.end())
        bindings = persistedBindings = ActionBindings::fromProfile(cachedConfig.controls.active, active->second);
    bindingsReady = false;
}

bool testMenuEnabled() {
    return enabled.load();
}

bool testMenuBindingCaptureActive() {
    return testMenuEnabled() && (publishedCaptureActive.load(std::memory_order_acquire) ||
        publishedCaptureCompleted.exchange(false, std::memory_order_acq_rel));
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
    case HostUiAction::ResetDirectInputMouseLook: directInputRequestMouseLookReset(); break;
    }
}

void testMenuApplyNativeInput(const TestMenuNativeInput& frame) {
    std::lock_guard lock(uiMutex);
    nativeInput = frame; nativeInputActive = true;
    pointerX.store(frame.mouseX,std::memory_order_relaxed); pointerY.store(frame.mouseY,std::memory_order_relaxed);
    if (frame.focused && frame.keyTapped[static_cast<std::size_t>(ControlKey::F10)]) {
        const bool open = !testMenuEnabled(); configureTestMenu(open);
        captureType = captureIndex = -1; bindingCaptureCompleted = false;
        publishedCaptureActive.store(false, std::memory_order_release);
        if (open) testMenuQueueUiAction(HostUiAction::EnableCursor);
        else { resume(); testMenuQueueUiAction(HostUiAction::RestoreExitKey); }
        nativeMenuUiOpen = open;
    }
    if (!testMenuEnabled()) {
        std::lock_guard drawLock(drawMutex);
        publishedDrawList.reset();
        return;
    }
    inputPass = true; drawPass = true;
    buildingDrawList.clear();
    testMenuLayout();
    inputPass = drawPass = false;
    {
        std::lock_guard drawLock(drawMutex);
        publishedDrawList = std::make_shared<const MenuDrawList>(std::move(buildingDrawList));
        buildingDrawList.clear();
    }
}

void testMenuUpdateInput() {
    if (hostInputThreadActive()) return;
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
    if (!testMenuEnabled()) {
        std::lock_guard drawLock(drawMutex);
        publishedDrawList.reset();
        return;
    }
    static bool exitKeyDisabled;
    if (!exitKeyDisabled) { SetExitKey(KEY_NULL); exitKeyDisabled = true; }
    inputPass = true; drawPass = true; buildingDrawList.clear(); testMenuLayout(); inputPass = drawPass = false;
    std::lock_guard drawLock(drawMutex);
    publishedDrawList = std::make_shared<const MenuDrawList>(std::move(buildingDrawList));
    buildingDrawList.clear();
}

void testMenuDrawOverlay() {
    if (!IsWindowReady()) return;
    std::shared_ptr<const MenuDrawList> list;
    { std::lock_guard lock(drawMutex); list = publishedDrawList; }
    if (!list) return;
    if(const char* delay=std::getenv("DRAKENGARD_MENU_DRAW_DELAY_MS"))
        std::this_thread::sleep_for(std::chrono::milliseconds(std::clamp(std::atoi(delay),0,10000)));
    for (const auto& command : *list) switch (command.kind) {
    case MenuDrawCommand::Kind::Text:
        DrawText(command.value.c_str(), command.x, command.y, command.size, command.color); break;
    case MenuDrawCommand::Kind::Rect: DrawRectangleRec(command.rect, command.color); break;
    case MenuDrawCommand::Kind::RectLines: DrawRectangleLinesEx(command.rect, 1, command.color); break;
    }
}

void testMenuShutdown() {
    {
        std::lock_guard lock(persistenceMutex);
        persistenceAccepting = false;
        persistenceStopping = true;
    }
    persistenceCv.notify_all();
    if (persistenceThread.joinable()) persistenceThread.join();
}

void testMenuLayout() {
    Snapshot s;
    { std::lock_guard lock(mutex); s = latest; }
    if (drawPass) {
        buildingDrawList.push_back({MenuDrawCommand::Kind::Rect, {18, 18, 780, 500}, {}, 0, 0, 0, Color{0, 0, 0, 224}});
        buildingDrawList.push_back({MenuDrawCommand::Kind::RectLines, {18, 18, 780, 500}, {}, 0, 0, 0, SKYBLUE});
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
        if (!cachedConfigAvailable) text(32, 104, "Configuration unavailable");
        else {
            auto snapshot = cachedConfig;
            auto& controls = snapshot.controls;
            auto profileIt = controls.profiles.find(controls.active);
            if (profileIt == controls.profiles.end()) text(32, 104, "Control profile unavailable");
            else if (page == 0) {
                auto& profile = profileIt->second;
                std::vector<std::string> names;
                for (const auto& [name, unused] : controls.profiles) { (void)unused; names.push_back(name); }
                auto selected = std::find(names.begin(), names.end(), controls.active);
                int index = selected == names.end() ? 0 : static_cast<int>(selected - names.begin());
                if (editableButton({32, 110, 42, 28}, "<") && names.size() > 1) {
                    captureType = captureIndex = -1;
                    controls.setActiveProfile(names[(index + static_cast<int>(names.size()) - 1) % names.size()]);
                    if (updateSettings(snapshot, &error)) error.clear();
                }
                if (editableButton({78, 110, 42, 28}, ">") && names.size() > 1) {
                    captureType = captureIndex = -1;
                    controls.setActiveProfile(names[(index + 1) % names.size()]);
                    if (updateSettings(snapshot, &error)) error.clear();
                }
                text(132, 116, formatText("Profile: %s", controls.active.c_str()));
                if (editableButton({32, 150, 42, 28}, "-")) {
                    captureType = captureIndex = -1;
                    std::string next = profile.device;
                    if (isKeyboardDevice(next)) next = "keyboard";
                    else { const int n = gamepadIndex(next); next = n <= 0 ? "keyboard" : "gamepad" + std::to_string(n - 1); }
                    if (next != profile.device) {
                        queueDeviceChange(snapshot, controls.active, next);
                    }
                }
                if (editableButton({78, 150, 42, 28}, "+")) {
                    captureType = captureIndex = -1;
                    std::string next = isKeyboardDevice(profile.device) ? "gamepad0" :
                        "gamepad" + std::to_string(std::min<long long>(std::numeric_limits<int>::max(), static_cast<long long>(gamepadIndex(profile.device)) + 1));
                    queueDeviceChange(snapshot, controls.active, next);
                }
                text(132, 156, formatText("Device: %s", profile.device.c_str()));
                if (!error.empty()) text(32, 274, error, 13);
            } else if (page == 1) {
                const auto profileName = controls.active;
                const auto device = profileIt->second.device;
                if (inputPass && (loadedProfile != profileName || loadedDevice != device)) {
                    captureType = captureIndex = -1;
                    loadedProfile = profileName; loadedDevice = device;
                    bindings = ActionBindings::fromProfile(profileName, profileIt->second);
                    bindingsReady = false;
                    const auto token = ++loadToken;
                    const auto profile = profileIt->second;
                    queuePersistence([profileName, device, profile, token] {
                        auto loaded = ActionBindings::fromProfile(profileName, profile);
                        const auto path = bindingsPath(profileName);
                        bool exists{}; std::string why;
                        if (!safeExistingFile(path, exists, &why)) {}
                        else if (exists && !loaded.loadFile(path, profileName, device, &why)) why = "Bindings load failed: " + why;
                        else if (!exists) why = "Bindings file missing; using control profile";
                        std::lock_guard lock(uiMutex);
                        if (token == loadToken && loadedProfile == profileName && loadedDevice == device) {
                            bindings = std::move(loaded);
                            persistedBindings = bindings;
                            bindingsReady = true;
                            error = why;
                        }
                    });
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
                        if (editableButton({300, float(y), 330, 22}, captureType >= 0 && captureIndex == i ?
                                (isKeyboardDevice(device) ? "Press key..." : "Press pad button...") :
                                formatText("%s", tokenText(current).c_str()).c_str())) {
                            if (!bindingsReady) { error = "Bindings are still loading"; continue; }
                            captureType = isKeyboardDevice(device) ? 0 : 1;
                            captureIndex = i;
                        }
                    }
                    if (captureType >= 0 && button({644, 102, 86, 24}, "Cancel")) captureType = captureIndex = -1;
                    const int gamepad = gamepadIndex(device);
                    auto commit = [&](const ActionDescriptor* action, Binding binding) {
                        if (!bindingsReady || deviceChangePending) return;
                        if (!action) { error = "Captured action is no longer available"; return; }
                        auto candidate = bindings;
                        std::string why;
                        if (!setBindingWithSwap(candidate, *action, binding, &why)) { error = why; return; }
                        const auto validation = candidate.validate(); const auto conflicts = candidate.findConflicts();
                        if (!validation.empty() || !conflicts.empty()) { error = !validation.empty() ? validation.front() : conflicts.front(); return; }
                        const auto revision = ++bindingsRevision;
                        ++loadToken;
                        bindings = candidate;
                        if (!queuePersistence([candidate = std::move(candidate), profileName, revision]() mutable {
                            std::string why;
                            const auto path = bindingsPath(profileName);
                            bool existed{};
                            if (!safeExistingFile(path, existed, &why)) {}
                            else {
                                std::string previous;
                                if (existed && !readFileBytes(path, previous, &why)) {}
                                else if (!candidate.saveFile(path, &why)) {}
                                else if (!applyBindings || !applyBindings(candidate, &why)) {
                                    if (why.empty()) why = "Runtime rejected bindings";
                                    std::string rollbackError;
                                    if (!restoreBindingsFile(path, existed, previous, &rollbackError))
                                        why += "; bindings rollback failed: " + rollbackError;
                                } else {
                                    std::lock_guard lock(uiMutex);
                                    persistedBindings = candidate;
                                    if (revision == bindingsRevision) error.clear();
                                    return;
                                }
                            }
                            std::lock_guard lock(uiMutex);
                            if (revision == bindingsRevision) {
                                bindings = persistedBindings;
                                error = why;
                                bindingsReady = true;
                            }
                        })) {
                            bindings = persistedBindings;
                            error = "Menu persistence is stopped";
                        }
                    };
                    const auto captureAt = [&](int selected) -> const ActionDescriptor* {
                        if (selected < 0 || selected >= static_cast<int>(actions.size())) return nullptr;
                        const auto* action = actions[selected];
                        return action->context == context ? action : nullptr;
                    };
                    if (inputPass && captureType == 0 && captureIndex >= 0 && captureIndex < static_cast<int>(actions.size())) {
                        if (nativeInputActive) {
                            for (std::size_t key=1; key<static_cast<std::size_t>(ControlKey::Count); ++key) if (nativeInput.keyTapped[key] && !isReservedControlKey(static_cast<ControlKey>(key))) {
                                commit(captureAt(captureIndex), Binding{static_cast<ControlKey>(key)});
                                bindingCaptureCompleted=true; captureType=captureIndex=-1; break;
                            }
                        } else for (int key = GetKeyPressed(); key; key = GetKeyPressed()) {
                            const auto mapped = hostControlKeyFromRaylibKey(key);
                            if (mapped != ControlKey::None && !isReservedControlKey(mapped)) { commit(captureAt(captureIndex), Binding{mapped}); bindingCaptureCompleted = true; captureType = captureIndex = -1; break; }
                        }
                    } else if (inputPass && captureType == 1 && captureIndex >= 0 && captureIndex < static_cast<int>(actions.size()) &&
                               (nativeInputActive ? nativeInput.focused && nativeInput.gamepadConnected : gamepad >= 0 && IsGamepadAvailable(gamepad))) {
                        constexpr int buttons[]{GAMEPAD_BUTTON_RIGHT_FACE_DOWN,GAMEPAD_BUTTON_RIGHT_FACE_RIGHT,
                            GAMEPAD_BUTTON_RIGHT_FACE_UP,GAMEPAD_BUTTON_RIGHT_FACE_LEFT,GAMEPAD_BUTTON_LEFT_FACE_UP,
                            GAMEPAD_BUTTON_LEFT_FACE_DOWN,GAMEPAD_BUTTON_LEFT_FACE_LEFT,GAMEPAD_BUTTON_LEFT_FACE_RIGHT,
                            GAMEPAD_BUTTON_MIDDLE_RIGHT,GAMEPAD_BUTTON_MIDDLE_LEFT,GAMEPAD_BUTTON_LEFT_TRIGGER_1,
                            GAMEPAD_BUTTON_RIGHT_TRIGGER_1,GAMEPAD_BUTTON_LEFT_TRIGGER_2,GAMEPAD_BUTTON_RIGHT_TRIGGER_2,
                            GAMEPAD_BUTTON_LEFT_THUMB,GAMEPAD_BUTTON_RIGHT_THUMB};
                        constexpr PadToken tokens[]{PadToken::CROSS,PadToken::CIRCLE,PadToken::TRIANGLE,PadToken::SQUARE,
                            PadToken::DPAD_UP,PadToken::DPAD_DOWN,PadToken::DPAD_LEFT,PadToken::DPAD_RIGHT,
                            PadToken::START,PadToken::SELECT,PadToken::L1,PadToken::R1,PadToken::L2,PadToken::R2,
                            PadToken::L3,PadToken::R3};
                        for (int i = 0; i < 16; ++i) if (nativeInputActive ? nativeInput.padTapped[i] : IsGamepadButtonPressed(gamepad, buttons[i])) {
                            commit(captureAt(captureIndex), Binding{tokens[i]});
                            bindingCaptureCompleted = true; captureType = captureIndex = -1; break;
                        }
                    }
                    if (editableButton({32, 456, 120, 24}, "Reset layout")) {
                        if (!bindingsReady) { error = "Bindings are still loading"; }
                        else {
                        captureType = captureIndex = -1;
                        const auto previousBindings = bindings;
                        const bool previousBindingsReady = bindingsReady;
                        auto defaultsBindings = ActionBindings::defaults(profileName, device);
                        const auto revision = ++bindingsRevision;
                        ++loadToken;
                        bindings = defaultsBindings;
                        bindingsReady = true;
                        if (!queuePersistence([defaultsBindings = std::move(defaultsBindings), previousBindings,
                                               previousBindingsReady, profileName, device, revision]() mutable {
                            std::string why;
                            const auto path = bindingsPath(profileName);
                            bool existed{};
                            std::string previous;
                            bool previousRead = false;
                            if (!safeExistingFile(path, existed, &why)) {}
                            else {
                                previousRead = !existed || readFileBytes(path, previous, &why);
                                if (previousRead && defaultsBindings.profile == profileName &&
                                    defaultsBindings.device == device && defaultsBindings.validate().empty() &&
                                    defaultsBindings.findConflicts().empty() &&
                                    defaultsBindings.saveFile(path, &why) && applyBindings && applyBindings(defaultsBindings, &why)) {
                                    std::lock_guard lock(uiMutex);
                                    persistedBindings = defaultsBindings;
                                    if (revision == bindingsRevision) { bindingsReady = true; error.clear(); }
                                    return;
                                }
                                if (why.empty()) why = "Could not apply default bindings";
                                if (previousRead) {
                                    std::string rollbackError;
                                    if (!restoreBindingsFile(path, existed, previous, &rollbackError))
                                        why += "; bindings rollback failed: " + rollbackError;
                                }
                            }
                            std::lock_guard lock(uiMutex);
                            if (revision == bindingsRevision) {
                                bindings = previousBindings;
                                bindingsReady = previousBindingsReady;
                                error = why;
                                bindingsReady = true;
                            }
                        })) {
                            bindings = previousBindings;
                            bindingsReady = previousBindingsReady;
                            error = "Menu persistence is stopped";
                            bindingsReady = true;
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
                    if (editableButton({88, float(y), 30, 28}, "-")) {
                        const auto previous = axis.deadzone;
                        axis.deadzone = std::clamp(axis.deadzone - .05, 0., 1.);
                        changed |= axis.deadzone != previous;
                    }
                    text(126, y + 5, formatText("Deadzone %.2f", axis.deadzone));
                    if (editableButton({242, float(y), 30, 28}, "+")) {
                        const auto previous = axis.deadzone;
                        axis.deadzone = std::clamp(axis.deadzone + .05, 0., 1.);
                        changed |= axis.deadzone != previous;
                    }
                    if (editableButton({286, float(y), 30, 28}, "-")) {
                        const auto previous = axis.sensitivity;
                        axis.sensitivity = std::clamp(axis.sensitivity - .1, .1, 4.);
                        changed |= axis.sensitivity != previous;
                    }
                    text(324, y + 5, formatText("Sensitivity %.1f", axis.sensitivity));
                    if (editableButton({438, float(y), 30, 28}, "+")) {
                        const auto previous = axis.sensitivity;
                        axis.sensitivity = std::clamp(axis.sensitivity + .1, .1, 4.);
                        changed |= axis.sensitivity != previous;
                    }
                    if (editableButton({484, float(y), 120, 28}, axis.invert ? "Invert: on" : "Invert: off")) {
                        axis.invert = !axis.invert;
                        changed = true;
                    }
                }
                if (changed && updateSettings(snapshot, &error)) error.clear();
                if (editableButton({32, 414, 112, 28}, "Reset axes")) {
                    const auto defaults = ControlSettings::defaultProfile(profileIt->second.device).axes;
                    if (profileIt->second.axes != defaults) {
                        profileIt->second.axes = defaults;
                        if (updateSettings(snapshot, &error)) error.clear();
                    } else error.clear();
                }
                if (!error.empty()) text(32, 458, error, 13);
            } else {
                auto mouse = snapshot.mouse; bool changed = false;
                if (editableButton({32, 112, 34, 28}, "-")) { mouse.sensitivity = std::clamp(mouse.sensitivity - .0005f, .0001f, 1.f); changed = true; }
                text(74, 117, formatText("Sensitivity %.4f", mouse.sensitivity));
                if (editableButton({270, 112, 34, 28}, "+")) { mouse.sensitivity = std::clamp(mouse.sensitivity + .0005f, .0001f, 1.f); changed = true; }
                if (editableButton({32, 154, 150, 28}, mouse.invertX ? "Invert X: on" : "Invert X: off")) { mouse.invertX = !mouse.invertX; changed = true; }
                if (editableButton({190, 154, 150, 28}, mouse.invertY ? "Invert Y: on" : "Invert Y: off")) { mouse.invertY = !mouse.invertY; changed = true; }
                if (editableButton({32, 196, 34, 28}, "-")) { mouse.centerRate = std::clamp(mouse.centerRate - .01f, 0.f, 1.f); changed = true; }
                text(74, 201, formatText("Center rate %.2f", mouse.centerRate));
                if (editableButton({270, 196, 34, 28}, "+")) { mouse.centerRate = std::clamp(mouse.centerRate + .01f, 0.f, 1.f); changed = true; }
                if (changed) {
                    snapshot.mouse = mouse;
                    const auto candidate = mouse;
                    const auto revision = ++mouseRevision;
                    cachedConfig = snapshot;
                    if (!queuePersistence([candidate, revision] {
                            std::string why;
                            const bool ok = configManager && configManager->updateMouse(candidate, &why);
                            std::lock_guard lock(uiMutex);
                            if (ok) persistedConfig.mouse = candidate;
                            if (revision == mouseRevision) {
                                if (!ok) { cachedConfig.mouse = persistedConfig.mouse; error = why; }
                                else error.clear();
                            }
                        })) {
                        cachedConfig.mouse = persistedConfig.mouse;
                        error = "Menu persistence is stopped";
                    }
                }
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
    text(32, 110, formatText("tick %llu  %s  [P/F1] pause [SPACE] step [R] run [PageUp/PageDown] page",
         static_cast<unsigned long long>(s.entries), s.paused ? "PAUSED" : "RUNNING"));
    const char* tabs[] = {"Gameplay", "Embedded", "Camera", "Generic", "Manager"};
    for (int i = 0; i < 5; ++i)
        if (button({32.0f + i * 112.0f, 78, 106, 24}, tabs[i])) debugPage = i;
    const int page=debugPage;
    const uint8_t* records[] = {s.gameplay.data(), s.embedded.data(), s.camera.data(), s.generic.data()};
    const size_t sizes[] = {s.gameplay.size(), s.embedded.size(), s.camera.size(), s.generic.size()};
    if (page < 4) {
        text(32, 136, formatText("record @ %08X", page == 0 ? 0x3aa100 : page == 1 ? 0x3b0c54 : page == 2 ? 0x346f80 : 0x346850));
        int lines = (static_cast<int>(sizes[page]) + 15) / 16;
        for (int i = 0; i < lines; ++i)
            text(32, 160 + i * 20, formatText("+%02X  %s", i * 16, hex(records[page] + i * 16, std::min<size_t>(16, sizes[page] - i * 16)).c_str()));
        if (page == 2) {
            float a{}, b{}; std::memcpy(&a, s.camera.data() + 8, 4); std::memcpy(&b, s.camera.data() + 12, 4);
            uint32_t flag{}; std::memcpy(&flag, s.camera.data() + 0x10, 4);
            text(32, 180, formatText("camera floats: %.4f  %.4f  flag +10=%08X", a, b, flag));
        }
        if (page == 3) {
            uint32_t priorityA{}, priorityB{};
            std::memcpy(&priorityA, s.generic.data() + 0x7c, 4); std::memcpy(&priorityB, s.generic.data() + 0x80, 4);
            text(32, 326, formatText("mode=%02X", s.generic[0x11]));
            text(32, 348, formatText("state words=%s", hex(s.generic.data() + 0x30, 0x30).c_str()));
            text(32, 370, formatText("priority +7C=%08X +80=%08X", priorityA, priorityB));
        }
    } else {
        for (int i = 0; i < 48; ++i)
            text(32 + (i / 24) * 370, 140 + (i % 24) * 14, formatText("%08X: %08X", 0x3b4c20 + i * 4, s.manager[i]), 14);
        text(32, 480, formatText("flags @ 003B4C9C = %08X (highlight=%u)", s.flags, (s.flags >> 4) & 1));
    }
    }
    publishedCaptureActive.store(testMenuEnabled() && captureType>=0,std::memory_order_release);
    if(bindingCaptureCompleted) {
        publishedCaptureCompleted.store(true,std::memory_order_release);
        bindingCaptureCompleted=false;
    }
}
}
