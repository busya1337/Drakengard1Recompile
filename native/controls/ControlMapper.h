#pragma once

#include "ControlSettings.h"
#include <array>
#include <cstdint>

namespace drakengard {

struct RawInputState {
    std::array<bool, static_cast<std::size_t>(ControlKey::Count)> keyDown{};
    std::array<bool, static_cast<std::size_t>(ControlKey::Count)> keyTapped{};
    bool gamepadConnected{false};
    std::array<bool, 16> padButtons{};
    std::array<bool, 16> padTapped{};
    std::array<float, 4> padAxes{};
};

struct MappedPadState {
    std::uint16_t buttons{0xffff};
    std::array<std::uint8_t, 4> axes{127, 127, 127, 127};
    std::array<std::uint8_t, 12> pressure{};
};

MappedPadState mapInput(const ControlProfile& profile, const RawInputState& raw);
MappedPadState mapInput(const ControlProfile& keyboardProfile, const ControlProfile& gamepadProfile,
                        const RawInputState& raw);

} // namespace drakengard
