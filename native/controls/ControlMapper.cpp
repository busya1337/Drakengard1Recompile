#include "ControlMapper.h"

#include <algorithm>
#include <cmath>

namespace drakengard {
namespace {

bool keyActive(ControlKey key, const RawInputState& raw) {
    const auto i = static_cast<std::size_t>(key);
    return i < raw.keyDown.size() && (raw.keyDown[i] || raw.keyTapped[i]);
}

int physicalButton(PadToken token) {
    switch (token) {
    case PadToken::CROSS: return static_cast<int>(PhysicalPadButton::Cross);
    case PadToken::CIRCLE: return static_cast<int>(PhysicalPadButton::Circle);
    case PadToken::TRIANGLE: return static_cast<int>(PhysicalPadButton::Triangle);
    case PadToken::SQUARE: return static_cast<int>(PhysicalPadButton::Square);
    case PadToken::DPAD_UP: return static_cast<int>(PhysicalPadButton::DpadUp);
    case PadToken::DPAD_DOWN: return static_cast<int>(PhysicalPadButton::DpadDown);
    case PadToken::DPAD_LEFT: return static_cast<int>(PhysicalPadButton::DpadLeft);
    case PadToken::DPAD_RIGHT: return static_cast<int>(PhysicalPadButton::DpadRight);
    case PadToken::START: return static_cast<int>(PhysicalPadButton::Start);
    case PadToken::SELECT: return static_cast<int>(PhysicalPadButton::Select);
    case PadToken::L1: return static_cast<int>(PhysicalPadButton::L1);
    case PadToken::R1: return static_cast<int>(PhysicalPadButton::R1);
    case PadToken::L2: return static_cast<int>(PhysicalPadButton::L2);
    case PadToken::R2: return static_cast<int>(PhysicalPadButton::R2);
    case PadToken::L3: return static_cast<int>(PhysicalPadButton::L3);
    case PadToken::R3: return static_cast<int>(PhysicalPadButton::R3);
    default: return -1;
    }
}

int tokenAxis(PadToken token) {
    switch (token) {
    case PadToken::LX_NEG: case PadToken::LX_POS: return 0;
    case PadToken::LY_NEG: case PadToken::LY_POS: return 1;
    case PadToken::RX_NEG: case PadToken::RX_POS: return 2;
    case PadToken::RY_NEG: case PadToken::RY_POS: return 3;
    default: return -1;
    }
}

bool tokenPositive(PadToken token) {
    return token == PadToken::LX_POS || token == PadToken::LY_POS || token == PadToken::RX_POS || token == PadToken::RY_POS;
}

float padMagnitude(PadToken token, const ControlProfile& profile, const RawInputState& raw) {
    if (!raw.gamepadConnected) return 0;
    const int button = physicalButton(token);
    if (button >= 0) return raw.padButtons[static_cast<std::size_t>(button)] ? 1.0f : 0.0f;
    const int axis = tokenAxis(token);
    if (axis < 0) return 0;
    const float value = raw.padAxes[static_cast<std::size_t>(axis)];
    const auto deadzone = static_cast<float>(profile.axes[static_cast<std::size_t>(axis)].deadzone);
    if ((tokenPositive(token) && value < deadzone) || (!tokenPositive(token) && value > -deadzone)) return 0;
    return std::abs(value);
}

float analogPadMagnitude(PadToken token, const RawInputState& raw) {
    if (!raw.gamepadConnected) return 0;
    const int axis = tokenAxis(token);
    if (axis < 0) return 0;
    const float value = raw.padAxes[static_cast<std::size_t>(axis)];
    if ((tokenPositive(token) && value <= 0) || (!tokenPositive(token) && value >= 0)) return 0;
    return std::abs(value);
}

bool keyHeld(ControlKey key, const RawInputState& raw) {
    const auto i = static_cast<std::size_t>(key);
    return i < raw.keyDown.size() && raw.keyDown[i];
}

std::uint8_t axisByte(float value) {
    return static_cast<std::uint8_t>(std::clamp(std::lround(127 + (value > 0 ? 128 : 127) * value), 0l, 255l));
}

} // namespace

MappedPadState mapInput(const ControlProfile& profile, const RawInputState& raw) {
    MappedPadState result;
    const bool keyboard = isKeyboardDevice(profile.device);
    const bool gamepad = gamepadIndex(profile.device) >= 0;
    for (std::size_t bit = 0; bit < profile.buttons.size() && (keyboard || gamepad); ++bit) {
        const auto& binding = profile.buttons[bit];
        bool active = false;
        if (keyboard) {
            active = keyActive(bindingKey(binding), raw);
        } else if (raw.gamepadConnected) {
            const auto token = bindingPad(binding);
            const int physical = physicalButton(token);
            active = (physical >= 0 && (raw.padButtons[static_cast<std::size_t>(physical)] ||
                                        raw.padTapped[static_cast<std::size_t>(physical)])) ||
                (tokenAxis(token) >= 0 && padMagnitude(token, profile, raw) > 0);
        }
        if (active) result.buttons &= static_cast<std::uint16_t>(~(1u << bit));
    }

    constexpr std::array<std::size_t, 4> outputAxis{2, 3, 0, 1};
    for (std::size_t axis = 0; axis < 4; ++axis) {
        float value = 0;
        const auto& negative = profile.directions[axis][0];
        const auto& positive = profile.directions[axis][1];
        if (keyboard) {
            if (keyHeld(bindingKey(negative), raw)) value = -1;
            if (keyHeld(bindingKey(positive), raw)) value = 1;
        } else if (raw.gamepadConnected) {
            const auto negativePad = bindingPad(negative);
            const auto positivePad = bindingPad(positive);
            value -= physicalButton(negativePad) >= 0 ? padMagnitude(negativePad, profile, raw) : analogPadMagnitude(negativePad, raw);
            value += physicalButton(positivePad) >= 0 ? padMagnitude(positivePad, profile, raw) : analogPadMagnitude(positivePad, raw);
        }
        if (std::abs(value) < profile.axes[axis].deadzone) value = 0;
        value = std::clamp(value * static_cast<float>(profile.axes[axis].sensitivity), -1.0f, 1.0f);
        if (profile.axes[axis].invert) value = -value;
        result.axes[outputAxis[axis]] = axisByte(value);
    }

    constexpr std::array<unsigned, 12> pressureBits{5, 7, 4, 6, 12, 13, 14, 15, 10, 11, 8, 9};
    for (std::size_t i = 0; i < pressureBits.size(); ++i)
        result.pressure[i] = (result.buttons & (1u << pressureBits[i])) ? 0 : 255;
    return result;
}

MappedPadState mapInput(const ControlProfile& keyboardProfile, const ControlProfile& gamepadProfile,
                        const RawInputState& raw) {
    const auto keyboard = mapInput(keyboardProfile, raw);
    const auto gamepad = mapInput(gamepadProfile, raw);
    MappedPadState result;
    result.buttons = keyboard.buttons & gamepad.buttons;
    for (std::size_t i = 0; i < result.axes.size(); ++i)
        result.axes[i] = static_cast<std::uint8_t>(std::clamp(
            static_cast<int>(keyboard.axes[i]) + static_cast<int>(gamepad.axes[i]) - 127, 0, 255));
    constexpr std::array<unsigned, 12> pressureBits{5, 7, 4, 6, 12, 13, 14, 15, 10, 11, 8, 9};
    for (std::size_t i = 0; i < pressureBits.size(); ++i)
        result.pressure[i] = (result.buttons & (1u << pressureBits[i])) ? 0 : 255;
    return result;
}

} // namespace drakengard
