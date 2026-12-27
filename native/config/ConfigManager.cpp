#include "ConfigManager.h"

#include <cmath>
#include <filesystem>

namespace drakengard::config {

ConfigManager::ConfigManager() = default;

bool ConfigManager::load(const std::filesystem::path& gameDir, bool createIfMissing, std::string* error) {
    if (createIfMissing && !ensureConfig(gameDir, error)) return false;
    std::error_code ec;
    const auto path = gameDir / "config" / "Drakengard.ini";
    if (!std::filesystem::is_regular_file(path, ec)) {
        std::lock_guard lock(mutex_);
        value_ = defaults();
        raw_.clear();
        gameDir_.reset();
        loaded_ = false;
        return !ec || ec == std::errc::no_such_file_or_directory;
    }
    DrakengardConfig value;
    std::string raw;
    if (!loadConfig(gameDir, &value, &raw, error)) return false;
    std::lock_guard lock(mutex_);
    value_ = std::move(value);
    raw_ = std::move(raw);
    gameDir_ = gameDir;
    loaded_ = true;
    return true;
}

bool ConfigManager::loaded() const {
    std::lock_guard lock(mutex_);
    return loaded_;
}

DrakengardConfig ConfigManager::snapshot() const {
    std::lock_guard lock(mutex_);
    return value_;
}

bool ConfigManager::update(const std::function<bool(DrakengardConfig&)>& mutate, std::string* error) {
    std::vector<std::function<void(const DrakengardConfig&)>> listeners;
    DrakengardConfig snapshot;
    {
        std::lock_guard lock(mutex_);
        auto candidate = value_;
        if (!mutate(candidate)) {
            if (error) *error = "config update rejected";
            return false;
        }
        if (!hasValidFirmwareShape(candidate) ||
            !validGameWindowSize(candidate.gameWidth, candidate.gameHeight) ||
            !validAspect(candidate.aspect) ||
            !validGpuScale(candidate.gpuScale) ||
            !std::isfinite(candidate.mouse.sensitivity) || candidate.mouse.sensitivity < .0001f || candidate.mouse.sensitivity > 1.f ||
            !std::isfinite(candidate.mouse.centerRate) || candidate.mouse.centerRate < 0.f || candidate.mouse.centerRate > 1.f ||
            !candidate.controls.validate().empty()) {
            if (error) *error = "invalid config update";
            return false;
        }
        std::string nextRaw = raw_;
        if (gameDir_ && !updateConfig(*gameDir_, raw_, [&](DrakengardConfig& disk) {
                disk = candidate;
                return true;
            }, &nextRaw, error)) return false;
        value_ = std::move(candidate);
        raw_ = std::move(nextRaw);
        snapshot = value_;
        listeners = listeners_;
    }
    for (const auto& listener : listeners) listener(snapshot);
    return true;
}

bool ConfigManager::updateMouse(const Mouse& mouse, std::string* error) {
    return update([&](DrakengardConfig& value) { value.mouse = mouse; return true; }, error);
}

bool ConfigManager::updateControls(const drakengard::ControlSettings& controls, std::string* error) {
    return update([&](DrakengardConfig& value) { value.controls = controls; return true; }, error);
}

void ConfigManager::addListener(std::function<void(const DrakengardConfig&)> listener) {
    std::lock_guard lock(mutex_);
    listeners_.push_back(std::move(listener));
}

} // namespace drakengard::config
