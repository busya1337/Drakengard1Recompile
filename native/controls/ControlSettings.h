#pragma once

#include <array>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace drakengard {

enum class ControlKey {
    None, A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
    Up, Down, Left, Right, Enter, Backspace, Tab, Space, Escape,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    Insert, Delete, Home, End, PageUp, PageDown, Minus, Equal, LeftBracket, RightBracket,
    Backslash, Semicolon, Apostrophe, Comma, Period, Slash, Grave,
    LeftShift, RightShift, LeftCtrl, RightCtrl, LeftAlt, RightAlt, Count
};

inline bool isReservedControlKey(ControlKey key) {
    return key == ControlKey::F8 || key == ControlKey::F9 ||
           key == ControlKey::F10 || key == ControlKey::F11;
}

enum class PadToken {
    None, CROSS, CIRCLE, SQUARE, TRIANGLE, L1, R1, L2, R2, L3, R3, START, SELECT,
    DPAD_UP, DPAD_DOWN, DPAD_LEFT, DPAD_RIGHT, LX_NEG, LX_POS, LY_NEG, LY_POS,
    RX_NEG, RX_POS, RY_NEG, RY_POS, Count
};

enum class PhysicalPadButton {
    Cross, Circle, Triangle, Square, DpadUp, DpadDown, DpadLeft, DpadRight,
    Start, Select, L1, R1, L2, R2, L3, R3
};

enum class StickAxis { LeftX = 0, LeftY = 1, RightX = 2, RightY = 3, Count = 4 };

std::string_view controlKeyName(ControlKey key);
ControlKey parseControlKey(std::string_view name);
std::string_view padTokenName(PadToken token);
PadToken parsePadToken(std::string_view name);
bool validInputDevice(std::string_view device);
bool isKeyboardDevice(std::string_view device);
int gamepadIndex(std::string_view device);

struct Binding {
    std::variant<ControlKey, PadToken> token{ControlKey::None};
    Binding() = default;
    Binding(ControlKey key) : token(key) {}
    Binding(PadToken pad) : token(pad) {}
    bool operator==(const Binding&) const = default;
};

ControlKey bindingKey(const Binding& binding);
PadToken bindingPad(const Binding& binding);
std::string_view bindingName(const Binding& binding);
bool bindingIsNone(const Binding& binding);

struct AxisSettings {
    double deadzone{0.15};
    double sensitivity{1.0};
    bool invert{false};
    bool operator==(const AxisSettings&) const = default;
};

struct ControlProfile {
    std::string device{"keyboard"};
    std::array<Binding, 16> buttons{};
    std::array<std::array<Binding, 2>, 4> directions{};
    std::array<AxisSettings, 4> axes{};
    bool operator==(const ControlProfile&) const = default;
};

struct ControlSettings {
    int version{1};
    std::string active{"default_keyboard"};
    std::string activeKeyboard{"default_keyboard"};
    std::string activeGamepad{"default_gamepad"};
    std::map<std::string, ControlProfile> profiles;

    static ControlProfile defaultProfile(std::string_view device = "keyboard");
    static ControlSettings defaults();
    static ControlSettings parse(std::string_view text);
    bool loadFile(const std::string& path);
    std::string serialize() const;
    void normalizeActiveProfiles();
    void setActiveProfile(const std::string& name);
    const ControlProfile& activeProfile() const;
    const ControlProfile& activeKeyboardProfile() const;
    const ControlProfile& activeGamepadProfile() const;
    std::vector<std::string> validate() const;
    std::vector<std::string> findConflicts() const;
};

} // namespace drakengard
