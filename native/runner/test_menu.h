#pragma once

#include <cstdint>
#include <cstddef>
#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include "ActionBindings.h"
#include "ConfigManager.h"

struct R5900Context;
class PS2Runtime;

namespace drakengard {
struct TestMenuNativeInput {
    bool focused{};
    bool keyDown[static_cast<std::size_t>(ControlKey::Count)]{};
    bool keyTapped[static_cast<std::size_t>(ControlKey::Count)]{};
    float mouseX{}, mouseY{};
    bool mouseLeftDown{}, mouseLeftTapped{};
    int mouseWheel{};
    bool gamepadConnected{};
    bool padDown[16]{}, padTapped[16]{};
};
enum class HostUiAction : uint32_t {
    EnableCursor=1u, RestoreExitKey=2u, ToggleBorderless=4u, ArmFieldCapture=8u,
    TogglePerfOverlay=16u, ResetDirectInputMouseLook=32u
};
void testMenuApplyNativeInput(const TestMenuNativeInput& input);
void testMenuQueueUiAction(HostUiAction action);
void testMenuApplyMainUiActions();
void configureTestMenu(bool enabled, config::ConfigManager* config = nullptr);
using ActionBindingsRefresh = std::function<bool(const drakengard::ActionBindings&, std::string*)>;
void configureTestMenuControls(const std::filesystem::path& configDir, ActionBindingsRefresh applyBindings);
bool testMenuEnabled();
bool testMenuBindingCaptureActive();
bool testMenuGameTick(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void testMenuUpdateInput();
void testMenuDrawOverlay();
void testMenuShutdown();
}
