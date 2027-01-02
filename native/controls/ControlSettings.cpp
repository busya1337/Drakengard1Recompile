#include "ControlSettings.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace drakengard {
namespace {

constexpr std::array<std::string_view, static_cast<std::size_t>(ControlKey::Count)> keyNames{
    "None", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z",
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "Up", "Down", "Left", "Right", "Enter", "Backspace", "Tab", "Space", "Escape",
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12", "Insert", "Delete", "Home", "End", "PageUp", "PageDown",
    "Minus", "Equal", "LeftBracket", "RightBracket", "Backslash", "Semicolon", "Apostrophe", "Comma", "Period", "Slash", "Grave",
    "LeftShift", "RightShift", "LeftCtrl", "RightCtrl", "LeftAlt", "RightAlt"
};
constexpr std::array<std::string_view, static_cast<std::size_t>(PadToken::Count)> padNames{
    "None", "SOUTH", "EAST", "NORTH", "WEST", "L1", "R1", "L2", "R2", "L3", "R3", "START", "SELECT", "DPAD_UP", "DPAD_DOWN", "DPAD_LEFT", "DPAD_RIGHT",
    "LX-", "LX+", "LY-", "LY+", "RX-", "RX+", "RY-", "RY+"
};
constexpr std::array<std::string_view, 16> buttonNames{
    "select", "l3", "r3", "start", "dpad_up", "dpad_right", "dpad_down", "dpad_left",
    "l2", "r2", "l1", "r1", "triangle", "circle", "cross", "square"
};
constexpr std::array<std::string_view, 4> axisNames{"lx", "ly", "rx", "ry"};
constexpr std::array<PadToken, 16> buttonTokens{
    PadToken::SELECT, PadToken::L3, PadToken::R3, PadToken::START, PadToken::DPAD_UP, PadToken::DPAD_RIGHT, PadToken::DPAD_DOWN, PadToken::DPAD_LEFT,
    PadToken::L2, PadToken::R2, PadToken::L1, PadToken::R1, PadToken::NORTH, PadToken::EAST, PadToken::SOUTH, PadToken::WEST
};
constexpr std::array<ControlKey, 16> buttonKeys{
    ControlKey::Backspace, ControlKey::Num2, ControlKey::Num4, ControlKey::Enter, ControlKey::Up, ControlKey::Right, ControlKey::Down, ControlKey::Left,
    ControlKey::Num1, ControlKey::Num3, ControlKey::Q, ControlKey::E, ControlKey::V, ControlKey::C, ControlKey::X, ControlKey::Z
};
constexpr std::array<ControlKey, 8> axisKeys{ControlKey::A, ControlKey::D, ControlKey::W, ControlKey::S, ControlKey::J, ControlKey::L, ControlKey::I, ControlKey::K};
constexpr std::array<PadToken, 8> axisTokens{PadToken::LX_NEG, PadToken::LX_POS, PadToken::LY_NEG, PadToken::LY_POS, PadToken::RX_NEG, PadToken::RX_POS, PadToken::RY_NEG, PadToken::RY_POS};

std::string trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    return std::string(text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
}

bool safeProfileName(std::string_view name) {
    if (name.empty() || name.size() > 32) return false;
    return std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

std::string legacyProfileName(std::string_view name, std::string_view suffix) {
    if (name.size() + suffix.size() + 1 <= 32) return std::string(name) + "_" + std::string(suffix);
    std::uint64_t hash = 14695981039346656037ull;
    for (const unsigned char c : name) hash = (hash ^ c) * 1099511628211ull;
    std::ostringstream out;
    out << name.substr(0, 32 - suffix.size() - 18) << '_' << std::hex << std::setw(16)
        << std::setfill('0') << hash << '_' << suffix;
    return out.str();
}

bool parseInt(std::string_view text, int& value) {
    try {
        std::size_t used = 0;
        value = std::stoi(std::string(text), &used);
        return used == text.size();
    } catch (...) {
        return false;
    }
}

std::string number(double value) {
    std::ostringstream out;
    out << std::setprecision(15) << value;
    auto result = out.str();
    if (result.find('.') == std::string::npos && result.find('e') == std::string::npos) result += ".0";
    return result;
}

bool parseBindingValue(std::string_view device, std::string_view value, Binding& out) {
    if (isKeyboardDevice(device)) {
        const auto key = parseControlKey(value);
        if (controlKeyName(key) != value) return false;
        if (isReservedControlKey(key)) {
            out = Binding{ControlKey::None};
            return true;
        }
        out = key;
        return true;
    }
    if (gamepadIndex(device) < 0) return false;
    const auto pad = parsePadToken(value);
    if (padTokenName(pad) != value) return false;
    out = pad;
    return true;
}

bool validBindingForDevice(std::string_view device, const Binding& binding) {
    if (isKeyboardDevice(device)) {
        if (!std::holds_alternative<ControlKey>(binding.token)) return false;
        const auto key = std::get<ControlKey>(binding.token);
        return static_cast<std::size_t>(key) < keyNames.size() && !isReservedControlKey(key);
    }
    if (gamepadIndex(device) < 0) return false;
    if (!std::holds_alternative<PadToken>(binding.token)) return false;
    const auto pad = std::get<PadToken>(binding.token);
    return static_cast<std::size_t>(pad) < padNames.size();
}

} // namespace

std::string_view controlKeyName(ControlKey key) {
    const auto i = static_cast<std::size_t>(key);
    return i < keyNames.size() ? keyNames[i] : std::string_view{"None"};
}
ControlKey parseControlKey(std::string_view name) {
    for (std::size_t i = 0; i < keyNames.size(); ++i) if (keyNames[i] == name) return static_cast<ControlKey>(i);
    return ControlKey::None;
}
std::string_view padTokenName(PadToken token) {
    const auto i = static_cast<std::size_t>(token);
    return i < padNames.size() ? padNames[i] : std::string_view{"None"};
}
PadToken parsePadToken(std::string_view name) {
    for (std::size_t i = 0; i < padNames.size(); ++i) if (padNames[i] == name) return static_cast<PadToken>(i);
    return PadToken::None;
}

bool validInputDevice(std::string_view device) {
    if (device == "keyboard") return true;
    if (!device.starts_with("gamepad")) return false;
    const auto digits = device.substr(7);
    if (digits.empty() || (digits.size() > 1 && digits.front() == '0')) return false;
    for (const char c : digits) if (c < '0' || c > '9') return false;
    int index{};
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), index);
    return error == std::errc{} && end == digits.data() + digits.size() && index >= 0;
}
bool isKeyboardDevice(std::string_view device) { return device == "keyboard"; }
int gamepadIndex(std::string_view device) {
    if (!validInputDevice(device) || isKeyboardDevice(device)) return -1;
    const auto digits = device.substr(7);
    int index{};
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), index);
    (void)end;
    return error == std::errc{} ? index : -1;
}

ControlKey bindingKey(const Binding& binding) {
    if (const auto* key = std::get_if<ControlKey>(&binding.token)) return *key;
    return ControlKey::None;
}
PadToken bindingPad(const Binding& binding) {
    if (const auto* pad = std::get_if<PadToken>(&binding.token)) return *pad;
    return PadToken::None;
}
std::string_view bindingName(const Binding& binding) {
    if (const auto* key = std::get_if<ControlKey>(&binding.token)) return controlKeyName(*key);
    if (const auto* pad = std::get_if<PadToken>(&binding.token)) return padTokenName(*pad);
    return {};
}
bool bindingIsNone(const Binding& binding) {
    if (const auto* key = std::get_if<ControlKey>(&binding.token)) return *key == ControlKey::None;
    if (const auto* pad = std::get_if<PadToken>(&binding.token)) return *pad == PadToken::None;
    return true;
}

ControlProfile ControlSettings::defaultProfile(std::string_view device) {
    ControlProfile profile;
    if (!validInputDevice(device)) device = "keyboard";
    profile.device = std::string(device);
    if (isKeyboardDevice(device)) {
        for (std::size_t i = 0; i < 16; ++i) profile.buttons[i] = buttonKeys[i];
        for (std::size_t i = 0; i < 8; ++i) profile.directions[i / 2][i % 2] = axisKeys[i];
    } else {
        for (std::size_t i = 0; i < 16; ++i) profile.buttons[i] = buttonTokens[i];
        for (std::size_t i = 0; i < 8; ++i) profile.directions[i / 2][i % 2] = axisTokens[i];
    }
    return profile;
}

ControlSettings ControlSettings::defaults() {
    ControlSettings settings;
    settings.active = "default_keyboard";
    settings.activeKeyboard = "default_keyboard";
    settings.activeGamepad = "default_gamepad";
    settings.profiles.emplace("default_keyboard", defaultProfile("keyboard"));
    settings.profiles.emplace("default_gamepad", defaultProfile("gamepad0"));
    return settings;
}

ControlSettings ControlSettings::parse(std::string_view text) {
    auto result = defaults();
    std::map<std::string, ControlProfile> parsed;
    std::map<std::string, std::string> profileDevices;
    std::map<std::string, bool> legacyProfiles;
    {
        // The device can appear after any binding in sorted INI files; resolve it first.
        std::istringstream pre{std::string(text)};
        std::string preSection;
        std::string raw;
        while (std::getline(pre, raw)) {
            auto item = trim(raw);
            if (item.empty() || item[0] == ';' || item[0] == '#') continue;
            if (item.front() == '[') {
                preSection.clear();
                if (item.size() < 3 || item.back() != ']') continue;
                const auto inner = std::string_view(item).substr(1, item.size() - 2);
                if (inner.find_first_of("[]") != std::string_view::npos) continue;
                preSection = trim(inner);
                const auto prefix = preSection.starts_with("Input.profile.") ? 14
                    : preSection.starts_with("profile.") ? 8 : std::string::npos;
                if (prefix != std::string::npos) {
                    const auto name = preSection.substr(prefix);
                    if (safeProfileName(name)) profileDevices.try_emplace(name, "keyboard");
                }
                continue;
            }
            const auto equals = item.find('=');
            if (equals == std::string::npos) continue;
            const auto key = trim(std::string_view(item).substr(0, equals));
            const auto prefix = preSection.starts_with("Input.profile.") ? 14
                : preSection.starts_with("profile.") ? 8 : std::string::npos;
            if (prefix == std::string::npos) continue;
            const auto name = preSection.substr(prefix);
            const auto it = profileDevices.find(name);
            if (it == profileDevices.end()) continue;
            const auto value = trim(std::string_view(item).substr(equals + 1));
            if (key == "device") {
                std::string next(value);
                if (value.size() == 1 && value[0] >= '0' && value[0] <= '3') {
                    next = "gamepad" + std::string(value);
                    legacyProfiles[name] = true;
                }
                if (validInputDevice(next)) it->second = next;
            } else if (key.ends_with(".key") || key.ends_with(".pad")) {
                legacyProfiles[name] = true;
            }
        }
    }
    std::string active = "default_keyboard";
    std::string activeKeyboard, activeGamepad;
    int version = 1;
    std::string section;
    std::istringstream input{std::string(text)};
    std::string line;
    while (std::getline(input, line)) {
        auto item = trim(line);
        if (item.empty() || item[0] == ';' || item[0] == '#') continue;
        if (item.front() == '[') {
            section.clear();
            if (item.size() < 3 || item.back() != ']') continue;
            const auto inner = std::string_view(item).substr(1, item.size() - 2);
            if (inner.find_first_of("[]") != std::string_view::npos) continue;
            section = trim(inner);
            const auto profilePrefix = section.starts_with("Input.profile.") ? 14 : section.starts_with("profile.") ? 8 : std::string::npos;
            if (profilePrefix != std::string::npos) {
                const auto name = section.substr(profilePrefix);
                if (safeProfileName(name) && legacyProfiles[name]) {
                    const auto keyboardName = legacyProfileName(name, "keyboard");
                    const auto gamepadName = legacyProfileName(name, "gamepad");
                    parsed.try_emplace(keyboardName, defaultProfile("keyboard"));
                    const auto device = profileDevices[name];
                    auto gamepad = parsed.try_emplace(gamepadName, defaultProfile(gamepadIndex(device) >= 0 ? device : "gamepad0")).first;
                    if (gamepadIndex(device) >= 0) gamepad->second.device = device;
                } else if (safeProfileName(name) && !parsed.contains(name)) {
                    const auto device = profileDevices.find(name);
                    parsed.emplace(name, defaultProfile(device != profileDevices.end() ? device->second : "keyboard"));
                }
            }
            continue;
        }
        const auto equals = item.find('=');
        if (equals == std::string::npos) continue;
        const auto key = trim(std::string_view(item).substr(0, equals));
        const auto value = trim(std::string_view(item).substr(equals + 1));
        if (section == "controls" || section == "Input") {
            if (key == "version") {
                int parsedVersion = 0;
                version = parseInt(value, parsedVersion) ? parsedVersion : 0;
            } else if (key == "active") active = value;
            else if (key == "active_keyboard") activeKeyboard = value;
            else if (key == "active_gamepad") activeGamepad = value;
            continue;
        }
        const auto profilePrefix = section.starts_with("Input.profile.") ? 14 : section.starts_with("profile.") ? 8 : std::string::npos;
        if (profilePrefix == std::string::npos) continue;
        const auto name = section.substr(profilePrefix);
        const bool legacy = legacyProfiles[name];
        const auto targetName = legacy ? legacyProfileName(name,
            key.ends_with(".pad") ? "gamepad" : "keyboard") : name;
        const auto p = parsed.find(targetName);
        if (p == parsed.end()) continue;
        auto& profile = p->second;
        if (key == "device") continue;
        bool handled = false;
        for (std::size_t i = 0; i < buttonNames.size() && !handled; ++i) {
            if (key == buttonNames[i]) {
                Binding binding = profile.buttons[i];
                if (parseBindingValue(profile.device, value, binding)) profile.buttons[i] = binding;
                handled = true;
                break;
            }
            const std::string prefix = std::string(buttonNames[i]) + ".";
            if (!key.starts_with(prefix)) continue;
            const auto part = std::string_view(key).substr(prefix.size());
            if ((part == "key" && isKeyboardDevice(profile.device)) ||
                (part == "pad" && !isKeyboardDevice(profile.device))) {
                Binding binding = profile.buttons[i];
                if (parseBindingValue(profile.device, value, binding)) profile.buttons[i] = binding;
            }
            handled = true;
        }
        if (handled) continue;
        for (std::size_t i = 0; i < axisNames.size() && !handled; ++i) {
            const std::string prefix = std::string(axisNames[i]) + ".";
            if (!key.starts_with(prefix)) continue;
            const auto part = std::string_view(key).substr(prefix.size());
            if (part == "deadzone" || part == "sensitivity") {
                try {
                    std::size_t used = 0;
                    const double v = std::stod(value, &used);
                    if (used != value.size() || !std::isfinite(v)) throw 0;
                    if (part == "deadzone") profile.axes[i].deadzone = v >= 0 && v <= 1 ? v : 0.15;
                    else profile.axes[i].sensitivity = v >= 0.1 && v <= 4 ? v : 1.0;
                } catch (...) {
                    if (part == "deadzone") profile.axes[i].deadzone = 0.15;
                    else profile.axes[i].sensitivity = 1.0;
                }
            } else if (part == "invert") {
                if (value == "true" || value == "1") profile.axes[i].invert = true;
                else profile.axes[i].invert = false;
            } else if (part == "negative" || part == "positive") {
                const std::size_t d = part == "negative" ? 0 : 1;
                Binding binding = profile.directions[i][d];
                if (parseBindingValue(profile.device, value, binding)) profile.directions[i][d] = binding;
            } else {
                for (std::size_t d = 0; d < 2; ++d) {
                    const std::string dir = d == 0 ? "negative." : "positive.";
                    if (!part.starts_with(dir)) continue;
                    const auto type = part.substr(dir.size());
                    if ((type == "key" && isKeyboardDevice(profile.device)) ||
                        (type == "pad" && !isKeyboardDevice(profile.device))) {
                        Binding binding = profile.directions[i][d];
                        if (parseBindingValue(profile.device, value, binding)) profile.directions[i][d] = binding;
                    }
                }
            }
            handled = true;
            if (legacy && (part == "deadzone" || part == "sensitivity" || part == "invert"))
                parsed.at(legacyProfileName(name, "gamepad")).axes[i] = profile.axes[i];
        }
    }
    if (version != 1) return defaults();
    if (parsed.empty()) return defaults();
    result.profiles = std::move(parsed);
    if (legacyProfiles[active]) {
        result.active = legacyProfileName(active, "keyboard");
        activeKeyboard = legacyProfileName(active, "keyboard");
        activeGamepad = legacyProfileName(active, "gamepad");
    } else result.active = active;
    if (!result.profiles.contains(result.active))
        result.active = result.profiles.contains("default_keyboard") ? "default_keyboard"
            : result.profiles.contains("default") ? "default" : result.profiles.begin()->first;
    result.activeKeyboard = activeKeyboard.empty() ? result.active : activeKeyboard;
    result.activeGamepad = activeGamepad.empty() ? result.active : activeGamepad;
    result.normalizeActiveProfiles();
    return result;
}

bool ControlSettings::loadFile(const std::string& path) {
    try {
        std::ifstream file(path, std::ios::binary);
        if (!file) { *this = defaults(); return false; }
        std::ostringstream contents;
        contents << file.rdbuf();
        if (file.bad()) { *this = defaults(); return false; }
        *this = parse(contents.str());
        return true;
    } catch (...) {
        *this = defaults();
        return false;
    }
}

std::string ControlSettings::serialize() const {
    std::ostringstream out;
    out << "[Input]\nversion=" << version << "\nactive=" << active << "\n";
    if (!activeKeyboard.empty()) out << "active_keyboard=" << activeKeyboard << "\n";
    if (!activeGamepad.empty()) out << "active_gamepad=" << activeGamepad << "\n";
    for (const auto& [name, profile] : profiles) {
        out << "\n[Input.profile." << name << "]\ndevice=" << profile.device << "\n";
        for (std::size_t i = 0; i < buttonNames.size(); ++i)
            out << buttonNames[i] << "=" << bindingName(profile.buttons[i]) << "\n";
        for (std::size_t i = 0; i < axisNames.size(); ++i) {
            out << axisNames[i] << ".negative=" << bindingName(profile.directions[i][0]) << "\n"
                << axisNames[i] << ".positive=" << bindingName(profile.directions[i][1]) << "\n"
                << axisNames[i] << ".deadzone=" << number(profile.axes[i].deadzone) << "\n"
                << axisNames[i] << ".sensitivity=" << number(profile.axes[i].sensitivity) << "\n"
                << axisNames[i] << ".invert=" << (profile.axes[i].invert ? "true" : "false") << "\n";
        }
    }
    return out.str();
}

const ControlProfile& ControlSettings::activeProfile() const {
    const auto it = profiles.find(active);
    if (it != profiles.end()) return it->second;
    if (const auto d = profiles.find("default_keyboard"); d != profiles.end()) return d->second;
    if (const auto d = profiles.find("default"); d != profiles.end()) return d->second;
    if (!profiles.empty()) return profiles.begin()->second;
    static const ControlProfile empty{};
    return empty;
}

void ControlSettings::normalizeActiveProfiles() {
    if (!profiles.contains(active))
        active = profiles.contains("default_keyboard") ? "default_keyboard"
            : profiles.empty() ? std::string{} : profiles.begin()->first;
    const auto findDevice = [&](std::string& slot, bool keyboard, std::string_view fallback) {
        const auto matches = [&](const auto& entry) {
            return keyboard ? isKeyboardDevice(entry.second.device) : gamepadIndex(entry.second.device) >= 0;
        };
        auto it = profiles.find(slot);
        if (it == profiles.end() || !matches(*it)) {
            it = profiles.find(std::string(fallback));
            if (it == profiles.end() || !matches(*it))
                it = std::find_if(profiles.begin(), profiles.end(), matches);
            slot = it == profiles.end() ? std::string{} : it->first;
        }
    };
    findDevice(activeKeyboard, true, "default_keyboard");
    findDevice(activeGamepad, false, "default_gamepad");
}

void ControlSettings::setActiveProfile(const std::string& name) {
    const auto it = profiles.find(name);
    if (it == profiles.end()) return;
    active = name;
    if (isKeyboardDevice(it->second.device)) activeKeyboard = name;
    else activeGamepad = name;
}

const ControlProfile& ControlSettings::activeKeyboardProfile() const {
    const auto it = profiles.find(activeKeyboard);
    if (it != profiles.end() && isKeyboardDevice(it->second.device)) return it->second;
    if (const auto d = profiles.find("default_keyboard"); d != profiles.end() && isKeyboardDevice(d->second.device)) return d->second;
    for (const auto& [name, profile] : profiles) if (isKeyboardDevice(profile.device)) return profile;
    static const ControlProfile fallback = defaultProfile("keyboard");
    return fallback;
}

const ControlProfile& ControlSettings::activeGamepadProfile() const {
    const auto it = profiles.find(activeGamepad);
    if (it != profiles.end() && gamepadIndex(it->second.device) >= 0) return it->second;
    if (const auto d = profiles.find("default_gamepad"); d != profiles.end() && gamepadIndex(d->second.device) >= 0) return d->second;
    for (const auto& [name, profile] : profiles) if (gamepadIndex(profile.device) >= 0) return profile;
    static const ControlProfile fallback = defaultProfile("gamepad0");
    return fallback;
}

std::vector<std::string> ControlSettings::validate() const {
    std::vector<std::string> errors;
    if (version != 1) errors.emplace_back("Unsupported controls version");
    if (!safeProfileName(active)) errors.emplace_back("Invalid active profile name");
    if (profiles.empty()) errors.emplace_back("No profiles configured");
    else if (!profiles.contains(active)) errors.emplace_back("Active profile does not exist: " + active);
    if (!activeKeyboard.empty() &&
        (!profiles.contains(activeKeyboard) || !isKeyboardDevice(profiles.at(activeKeyboard).device)))
        errors.emplace_back("Active keyboard profile is missing or is not a keyboard profile");
    if (!activeGamepad.empty() &&
        (!profiles.contains(activeGamepad) || gamepadIndex(profiles.at(activeGamepad).device) < 0))
        errors.emplace_back("Active gamepad profile is missing or is not a gamepad profile");
    for (const auto& [name, profile] : profiles) {
        if (!safeProfileName(name)) errors.emplace_back("Invalid profile name: " + name);
        if (!validInputDevice(profile.device))
            errors.emplace_back("Invalid device in profile: " + name);
        for (std::size_t i = 0; i < 16; ++i)
            if (!validBindingForDevice(profile.device, profile.buttons[i]))
                errors.emplace_back("Invalid button binding in profile: " + name);
        for (const auto& bindingPair : profile.directions) for (const auto& b : bindingPair)
            if (!validBindingForDevice(profile.device, b))
                errors.emplace_back("Invalid axis binding in profile: " + name);
        for (const auto& axis : profile.axes) {
            if (!std::isfinite(axis.deadzone) || axis.deadzone < 0 || axis.deadzone > 1) errors.emplace_back("Invalid deadzone in profile: " + name);
            if (!std::isfinite(axis.sensitivity) || axis.sensitivity < 0.1 || axis.sensitivity > 4) errors.emplace_back("Invalid sensitivity in profile: " + name);
        }
    }
    return errors;
}

std::vector<std::string> ControlSettings::findConflicts() const {
    std::vector<std::string> conflicts;
    std::map<ControlKey, int> keys;
    std::map<PadToken, int> pads;
    const auto& p = activeProfile();
    const auto add = [&](const Binding& b) {
        if (isKeyboardDevice(p.device)) {
            if (!std::holds_alternative<ControlKey>(b.token)) return;
            const auto key = bindingKey(b);
            if (key != ControlKey::None && ++keys[key] == 2)
                conflicts.emplace_back("Duplicate keyboard binding: " + std::string(controlKeyName(key)));
        } else if (gamepadIndex(p.device) >= 0) {
            if (!std::holds_alternative<PadToken>(b.token)) return;
            const auto pad = bindingPad(b);
            if (pad != PadToken::None && ++pads[pad] == 2)
                conflicts.emplace_back("Duplicate pad binding: " + std::string(padTokenName(pad)));
        }
    };
    for (const auto& b : p.buttons) add(b);
    for (const auto& pair : p.directions) for (const auto& b : pair) add(b);
    return conflicts;
}

} // namespace drakengard
