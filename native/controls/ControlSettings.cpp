#include "ControlSettings.h"

#include <algorithm>
#include <cmath>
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

ControlSettings ControlSettings::defaults() {
    ControlSettings settings;
    ControlProfile profile;
    for (std::size_t i = 0; i < 16; ++i) profile.buttons[i] = {buttonKeys[i], buttonTokens[i]};
    for (std::size_t i = 0; i < 8; ++i) profile.directions[i / 2][i % 2] = {axisKeys[i], axisTokens[i]};
    settings.profiles.emplace("default", profile);
    return settings;
}

ControlSettings ControlSettings::parse(std::string_view text) {
    auto result = defaults();
    std::map<std::string, ControlProfile> parsed;
    std::string active = "default";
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
                if (safeProfileName(name) && !parsed.contains(name))
                    parsed.emplace(name, result.profiles.at("default"));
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
            continue;
        }
        const auto profilePrefix = section.starts_with("Input.profile.") ? 14 : section.starts_with("profile.") ? 8 : std::string::npos;
        if (profilePrefix == std::string::npos) continue;
        const auto name = section.substr(profilePrefix);
        const auto p = parsed.find(name);
        if (p == parsed.end()) continue;
        auto& profile = p->second;
        if (key == "device") {
            int v = 0;
            profile.device = parseInt(value, v) && v >= 0 && v <= 3 ? v : 0;
            continue;
        }
        bool handled = false;
        for (std::size_t i = 0; i < buttonNames.size() && !handled; ++i) {
            const std::string prefix = std::string(buttonNames[i]) + ".";
            if (!key.starts_with(prefix)) continue;
            const auto part = std::string_view(key).substr(prefix.size());
            if (part == "key") {
                const auto v = parseControlKey(value);
                profile.buttons[i].key = v;
                if (v == ControlKey::None && value != "None") profile.buttons[i].key = result.profiles.at("default").buttons[i].key;
            } else if (part == "pad") {
                const auto v = parsePadToken(value);
                profile.buttons[i].pad = v;
                if (v == PadToken::None && value != "None") profile.buttons[i].pad = result.profiles.at("default").buttons[i].pad;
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
            } else {
                for (std::size_t d = 0; d < 2; ++d) {
                    const std::string dir = d == 0 ? "negative." : "positive.";
                    if (!part.starts_with(dir)) continue;
                    const auto type = part.substr(dir.size());
                    auto& binding = profile.directions[i][d];
                    if (type == "key") {
                        const auto v = parseControlKey(value);
                        binding.key = v == ControlKey::None && value != "None" ? result.profiles.at("default").directions[i][d].key : v;
                    } else if (type == "pad") {
                        const auto v = parsePadToken(value);
                        binding.pad = v == PadToken::None && value != "None" ? result.profiles.at("default").directions[i][d].pad : v;
                    }
                }
            }
            handled = true;
        }
    }
    if (version != 1) return defaults();
    if (parsed.empty()) return defaults();
    result.profiles = std::move(parsed);
    result.active = active;
    if (!result.profiles.contains(result.active)) result.active = result.profiles.contains("default") ? "default" : result.profiles.begin()->first;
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
    for (const auto& [name, profile] : profiles) {
        out << "\n[Input.profile." << name << "]\ndevice=" << profile.device << "\n";
        for (std::size_t i = 0; i < buttonNames.size(); ++i) {
            out << buttonNames[i] << ".key=" << controlKeyName(profile.buttons[i].key) << "\n"
                << buttonNames[i] << ".pad=" << padTokenName(profile.buttons[i].pad) << "\n";
        }
        for (std::size_t i = 0; i < axisNames.size(); ++i) {
            out << axisNames[i] << ".negative.key=" << controlKeyName(profile.directions[i][0].key) << "\n"
                << axisNames[i] << ".negative.pad=" << padTokenName(profile.directions[i][0].pad) << "\n"
                << axisNames[i] << ".positive.key=" << controlKeyName(profile.directions[i][1].key) << "\n"
                << axisNames[i] << ".positive.pad=" << padTokenName(profile.directions[i][1].pad) << "\n"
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
    if (const auto d = profiles.find("default"); d != profiles.end()) return d->second;
    if (!profiles.empty()) return profiles.begin()->second;
    static const ControlProfile empty{};
    return empty;
}

std::vector<std::string> ControlSettings::validate() const {
    std::vector<std::string> errors;
    if (version != 1) errors.emplace_back("Unsupported controls version");
    if (!safeProfileName(active)) errors.emplace_back("Invalid active profile name");
    if (profiles.empty()) errors.emplace_back("No profiles configured");
    else if (!profiles.contains(active)) errors.emplace_back("Active profile does not exist: " + active);
    for (const auto& [name, profile] : profiles) {
        if (!safeProfileName(name)) errors.emplace_back("Invalid profile name: " + name);
        if (profile.device < 0 || profile.device > 3) errors.emplace_back("Invalid device in profile: " + name);
        for (std::size_t i = 0; i < 16; ++i) {
            if (static_cast<std::size_t>(profile.buttons[i].key) >= keyNames.size() || static_cast<std::size_t>(profile.buttons[i].pad) >= padNames.size())
                errors.emplace_back("Invalid button binding in profile: " + name);
        }
        for (const auto& bindingPair : profile.directions) for (const auto& b : bindingPair)
            if (static_cast<std::size_t>(b.key) >= keyNames.size() || static_cast<std::size_t>(b.pad) >= padNames.size())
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
    const auto add = [&](const Binding& b) {
        if (b.key != ControlKey::None && ++keys[b.key] == 2) conflicts.emplace_back("Duplicate keyboard binding: " + std::string(controlKeyName(b.key)));
        if (b.pad != PadToken::None && ++pads[b.pad] == 2) conflicts.emplace_back("Duplicate pad binding: " + std::string(padTokenName(b.pad)));
    };
    const auto& p = activeProfile();
    for (const auto& b : p.buttons) add(b);
    for (const auto& pair : p.directions) for (const auto& b : pair) add(b);
    return conflicts;
}

} // namespace drakengard
