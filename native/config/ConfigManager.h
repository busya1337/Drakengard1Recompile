#pragma once

#include "DrakengardConfig.h"

#include <mutex>
#include <vector>

namespace drakengard::config {

class ConfigManager {
public:
    ConfigManager();
    bool load(const std::filesystem::path& gameDir, bool createIfMissing, std::string* error = nullptr);
    bool loaded() const;
    DrakengardConfig snapshot() const;
    bool update(const std::function<bool(DrakengardConfig&)>& mutate, std::string* error = nullptr);
    bool updateMouse(const Mouse& mouse, std::string* error = nullptr);
    bool updateControls(const drakengard::ControlSettings& controls, std::string* error = nullptr);
    void addListener(std::function<void(const DrakengardConfig&)> listener);

private:
    mutable std::mutex mutex_;
    DrakengardConfig value_{defaults()};
    std::string raw_;
    std::optional<std::filesystem::path> gameDir_;
    bool loaded_{};
    std::vector<std::function<void(const DrakengardConfig&)>> listeners_;
};

} // namespace drakengard::config
