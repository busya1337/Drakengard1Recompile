#pragma once

#include <cstdint>
#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include "ActionBindings.h"
#include "ConfigManager.h"

struct R5900Context;
class PS2Runtime;

namespace drakengard {
void configureTestMenu(bool enabled, config::ConfigManager* config = nullptr);
using ActionBindingsRefresh = std::function<bool(const drakengard::ActionBindings&, std::string*)>;
void configureTestMenuControls(const std::filesystem::path& configDir, ActionBindingsRefresh applyBindings);
bool testMenuEnabled();
bool testMenuBindingCaptureActive();
bool testMenuGameTick(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void testMenuUpdateInput();
void testMenuDrawOverlay();
}
