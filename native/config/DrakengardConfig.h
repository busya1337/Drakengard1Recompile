#pragma once

#include "ControlSettings.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace drakengard::config {

struct Firmware {
    std::string bootElf, iso, bootPlan, bootPlanSha256, hardwareState, hardwareStateSha256;
    std::string bios, biosSha256, mec, mecSha256;
};
struct DrakengardConfig {
    int configVersion{1};
    Firmware firmware;
    drakengard::ControlSettings controls{drakengard::ControlSettings::defaults()};
    int volume{5}, lastVolume{5}, liveScale{1};
    int windowWidth{1280}, windowHeight{800};
    std::string activeCard{"saves/Slot1.ps2"};
};

const char* defaultTemplateText();
DrakengardConfig defaults();
bool parseText(std::string_view text, DrakengardConfig* out, std::string* error = nullptr);
bool hasValidFirmwareShape(const DrakengardConfig& config);
std::optional<std::filesystem::path> resolveSafeActiveCard(const std::filesystem::path& gameDir,
                                                           const std::string& activeCard);
bool ensureConfig(const std::filesystem::path& gameDir, std::string* error = nullptr);
bool loadConfig(const std::filesystem::path& gameDir, DrakengardConfig* out, std::string* raw = nullptr, std::string* error = nullptr);
bool updateConfig(const std::filesystem::path& gameDir, const std::string& expectedRaw,
                  const std::function<bool(DrakengardConfig&)>& mutate,
                  std::string* newRaw = nullptr, std::string* error = nullptr);
void setActiveConfigPath(const std::filesystem::path& path);
bool readActiveLiveScale(int* scale);

} // namespace drakengard::config
