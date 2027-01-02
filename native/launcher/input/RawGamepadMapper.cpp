#include "RawGamepadMapper.h"

#include <QFileInfo>
#include <algorithm>

namespace drakengard {
namespace {
constexpr const char* buttonTokens[] = {
    "CROSS", "CIRCLE", "TRIANGLE", "SQUARE", "L1", "R1", "L2", "R2", "L3", "R3",
    "START", "SELECT", "DPAD_UP", "DPAD_DOWN", "DPAD_LEFT", "DPAD_RIGHT"
};
}

bool RawGamepadMapper::isXboxEvdevDriver(const QString& canonicalDriverPath)
{
    return QFileInfo(canonicalDriverPath).fileName() == QStringLiteral("xpad");
}

bool RawGamepadMapper::mapLinuxFaceButton(unsigned code, bool xboxLayout, Button& button)
{
    switch (code) {
    case 0x130: button = Cross; return true; // BTN_SOUTH
    case 0x131: button = Circle; return true;  // BTN_EAST
    // xpad reports physical X/Y as BTN_X/BTN_Y; hid-playstation uses positional names.
    case 0x133: button = xboxLayout ? Square : Triangle; return true;
    case 0x134: button = xboxLayout ? Triangle : Square; return true;
    default: return false;
    }
}

RawGamepadMapper::Result RawGamepadMapper::update(const State& state)
{
    Result result;
    result.axes = state.axes;
    for (float& axis : result.axes) axis = std::clamp(axis, -1.0f, 1.0f);
    for (int i = 0; i < 2; ++i) result.triggers[i] = std::clamp(state.triggers[i], 0.0f, 1.0f);
    for (int i = 0; i < ButtonCount; ++i) {
        const bool pressed = i == L2 ? state.buttons[i] || state.triggers[0] > 0.5f :
                             i == R2 ? state.buttons[i] || state.triggers[1] > 0.5f : state.buttons[i];
        if (pressed) result.pressedTokens.append(QString::fromLatin1(buttonTokens[i]));
    }
    constexpr const char* axes[] = {"LX", "LY", "RX", "RY"};
    for (int i = 0; i < 4; ++i) {
        if (result.axes[i] <= -0.5f) result.pressedTokens.append(QString::fromLatin1(axes[i]) + '-');
        if (result.axes[i] >= 0.5f) result.pressedTokens.append(QString::fromLatin1(axes[i]) + '+');
    }
    for (const auto& token : result.pressedTokens)
        if (!previous_.contains(token)) result.newPresses.append(token);
    previous_ = result.pressedTokens;
    return result;
}

void RawGamepadMapper::reset()
{
    previous_.clear();
}

}
