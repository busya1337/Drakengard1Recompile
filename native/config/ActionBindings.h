#pragma once

#include "ControlSettings.h"

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace drakengard {

using ActionBinding = Binding;

struct ActionDescriptor {
    std::string_view context;
    std::string_view contextLabel;
    std::string_view id;
    std::string_view label;
    PadToken output;
    ControlKey defaultKey{ControlKey::None};
    PadToken defaultPad{PadToken::None};

    Binding defaultBinding(std::string_view device) const {
        return isKeyboardDevice(device) ? Binding{defaultKey} : Binding{defaultPad};
    }
};

const std::vector<ActionDescriptor>& actionCatalog();

class ActionBindings {
public:
    int version{2};
    std::string profile{"default"};
    std::string device{"keyboard"};
    std::map<std::string, std::map<std::string, ActionBinding>> bindings;

    static ActionBindings defaults(std::string_view profile = "default_keyboard",
                                   std::string_view device = "keyboard");
    static ActionBindings fromProfile(std::string_view profileName, const ControlProfile& profile);
    static ActionBindings parse(std::string_view text, std::string_view expectedProfile = {},
                                std::string* error = nullptr);
    static ActionBindings parse(std::string_view text, std::string_view expectedProfile,
                                std::string_view expectedDevice, std::string* error = nullptr);
    bool loadFile(const std::filesystem::path& path, std::string_view expectedProfile = {},
                  std::string* error = nullptr);
    bool loadFile(const std::filesystem::path& path, std::string_view expectedProfile,
                  std::string_view expectedDevice, std::string* error = nullptr);
    bool saveFile(const std::filesystem::path& path, std::string* error = nullptr) const;
    std::string serialize() const;
    std::vector<std::string> validate() const;
    std::vector<std::string> findConflicts() const;
    ActionBinding binding(std::string_view context, std::string_view id) const;
    bool setBinding(std::string_view context, std::string_view id, ActionBinding binding);
    bool isDefault() const;

private:
    bool preserveFormat_{false};
    std::string preservedText_;
};

bool validControlProfileName(std::string_view profile);
std::filesystem::path actionBindingsPath(const std::filesystem::path& configDir, std::string_view profile);
ControlProfile applyActionBindings(const ControlProfile& profile, const ActionBindings& bindings);

} // namespace drakengard
