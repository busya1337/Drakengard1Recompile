#include "ControlMapper.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <cstdlib>

using namespace drakengard;

#define CHECK(expression) do { \
    if (!(expression)) { \
        std::cerr << __FILE__ << ':' << __LINE__ << ": check failed: " #expression << '\n'; \
        std::exit(EXIT_FAILURE); \
    } \
} while (false)

int main() {
    const auto defaults = ControlSettings::defaults();
    const auto& p = defaults.activeProfile();
    CHECK(p.device == 0 && defaults.validate().empty() && defaults.findConflicts().empty());
    const std::array<ControlKey, 16> keys{
        ControlKey::Backspace, ControlKey::Num2, ControlKey::Num4, ControlKey::Enter, ControlKey::Up, ControlKey::Right, ControlKey::Down, ControlKey::Left,
        ControlKey::Num1, ControlKey::Num3, ControlKey::Q, ControlKey::E, ControlKey::V, ControlKey::C, ControlKey::X, ControlKey::Z
    };
    const std::array<PadToken, 16> tokens{
        PadToken::SELECT, PadToken::L3, PadToken::R3, PadToken::START, PadToken::DPAD_UP, PadToken::DPAD_RIGHT, PadToken::DPAD_DOWN, PadToken::DPAD_LEFT,
        PadToken::L2, PadToken::R2, PadToken::L1, PadToken::R1, PadToken::NORTH, PadToken::EAST, PadToken::SOUTH, PadToken::WEST
    };
    for (std::size_t i = 0; i < keys.size(); ++i) {
        CHECK(p.buttons[i].key == keys[i]);
        CHECK(p.buttons[i].pad == tokens[i]);
    }
    CHECK((p.directions[0][0] == Binding{ControlKey::A, PadToken::LX_NEG}));
    CHECK((p.directions[0][1] == Binding{ControlKey::D, PadToken::LX_POS}));
    CHECK((p.directions[1][0] == Binding{ControlKey::W, PadToken::LY_NEG}));
    CHECK((p.directions[1][1] == Binding{ControlKey::S, PadToken::LY_POS}));
    CHECK((p.directions[2][0] == Binding{ControlKey::J, PadToken::RX_NEG}));
    CHECK((p.directions[2][1] == Binding{ControlKey::L, PadToken::RX_POS}));
    CHECK((p.directions[3][0] == Binding{ControlKey::I, PadToken::RY_NEG}));
    CHECK((p.directions[3][1] == Binding{ControlKey::K, PadToken::RY_POS}));
    for (const auto& a : p.axes) CHECK((a == AxisSettings{0.15, 1.0, false}));
    CHECK(parseControlKey("X") == ControlKey::X && controlKeyName(ControlKey::Num2) == "2");
    CHECK(parsePadToken("LX-") == PadToken::LX_NEG && padTokenName(PadToken::SOUTH) == "SOUTH");

    const auto sample = ControlSettings::parse(
        "[controls]\nversion=1\nactive=default\n"
        "[profile.default]\ndevice=0\ncross.key=X\ncross.pad=SOUTH\n"
        "lx.negative.key=A\nlx.negative.pad=LX-\nlx.deadzone=0.15\nlx.sensitivity=1.0\nlx.invert=false\n");
    CHECK((sample.activeProfile().buttons[14] == Binding{ControlKey::X, PadToken::SOUTH}));
    CHECK(sample.serialize() == ControlSettings::parse(sample.serialize()).serialize());
    CHECK(sample.serialize().starts_with("[Input]\nversion=1\nactive=default\n"));
    CHECK(ControlSettings::parse("[Input]\nversion=1\nactive=default\n[Input.profile.default]\ndevice=0\ncross.key=Q\n").activeProfile().buttons[14].key == ControlKey::Q);
    CHECK(ControlSettings::parse("; comment\n# comment\n[other]\nabc=1\n[controls]\nversion=1\nactive=gone\n[profile.zed]\ndevice=99\nwat=x\n").active == "zed");
    CHECK(ControlSettings::parse("[controls]\nversion=2\n[profile.default]\n").serialize() == defaults.serialize());
    const auto brokenHeader = ControlSettings::parse("[profile.default]\ncross.key=X\n[profile.other\ncross.key=Q\n");
    CHECK(brokenHeader.activeProfile().buttons[14].key == ControlKey::X);
    CHECK(ControlSettings::parse("[profile.bad name]\ncross.key=Q\n").profiles.size() == 1);
    const auto malformed = ControlSettings::parse("[controls]\nversion=1\n[profile.default]\ncross.key=invalid\nlx.deadzone=NaN\nlx.sensitivity=9\nlx.invert=bad\ndevice=-1\n");
    CHECK(malformed.activeProfile().buttons[14].key == ControlKey::X);
    CHECK((malformed.activeProfile().axes[0] == AxisSettings{0.15, 1.0, false}));
    CHECK(malformed.activeProfile().device == 0);
    CHECK(ControlSettings::parse("[controls]\nactive=absent\n[profile.other]\n").active == "other");

    const auto path = std::filesystem::temp_directory_path() / "drakengard-controls-test-missing.ini";
    std::filesystem::remove(path);
    ControlSettings loaded;
    CHECK(!loaded.loadFile(path.string()) && loaded.serialize() == defaults.serialize());
    auto invalid = defaults;
    invalid.profiles["default"].device = 4;
    invalid.profiles["default"].axes[0].deadzone = 2;
    CHECK(!invalid.validate().empty());
    auto conflict = defaults;
    conflict.profiles["default"].buttons[0].key = ControlKey::X;
    conflict.profiles["default"].directions[0][0].key = ControlKey::X;
    conflict.profiles["default"].buttons[1].pad = PadToken::SOUTH;
    CHECK(conflict.findConflicts().size() == 2);

    RawInputState raw;
    auto mapped = mapInput(p, raw);
    CHECK((mapped.buttons == 0xffff && mapped.axes == std::array<std::uint8_t, 4>{127, 127, 127, 127}));
    raw.keyDown[static_cast<std::size_t>(ControlKey::X)] = true;
    raw.keyDown[static_cast<std::size_t>(ControlKey::A)] = true;
    mapped = mapInput(p, raw);
    CHECK((mapped.buttons & (1u << 14)) == 0 && mapped.axes[2] == 0);
    CHECK(mapped.pressure[6] == 255 && mapped.pressure[0] == 0);
    raw.keyDown.fill(false);
    raw.keyTapped[static_cast<std::size_t>(ControlKey::Backspace)] = true;
    CHECK((mapInput(p, raw).buttons & 1u) == 0);
    raw.keyTapped.fill(false);
    raw.keyTapped[static_cast<std::size_t>(ControlKey::D)] = true;
    CHECK(mapInput(p, raw).axes[2] == 127);
    raw.keyTapped.fill(false);

    raw.gamepadConnected = true;
    raw.padButtons[static_cast<std::size_t>(PhysicalPadButton::South)] = true;
    raw.padAxes[0] = 0.149f;
    mapped = mapInput(p, raw);
    CHECK((mapped.buttons & (1u << 14)) == 0 && mapped.axes[2] == 127);
    raw.padAxes[0] = 0.15f;
    CHECK(mapInput(p, raw).axes[2] > 127);
    raw.padAxes[0] = 1;
    CHECK(mapInput(p, raw).axes[2] == 255);

    auto adjusted = p;
    adjusted.axes[0].sensitivity = 2;
    adjusted.axes[0].invert = true;
    CHECK(mapInput(adjusted, raw).axes[2] == 0);
    raw.keyDown[static_cast<std::size_t>(ControlKey::D)] = true;
    CHECK(mapInput(p, raw).axes[2] == 255);
    raw.gamepadConnected = false;
    raw.keyDown.fill(false);
    CHECK(mapInput(p, raw).buttons == 0xffff && mapInput(p, raw).axes[2] == 127);

    auto remapped = p;
    remapped.buttons[0].pad = PadToken::LX_POS;
    raw.gamepadConnected = true;
    raw.padAxes[0] = 0.8f;
    mapped = mapInput(remapped, raw);
    CHECK((mapped.buttons & 1u) == 0);
    remapped.directions[0][0].pad = PadToken::SOUTH;
    remapped.directions[0][1].pad = PadToken::None;
    raw.padButtons[static_cast<std::size_t>(PhysicalPadButton::South)] = true;
    raw.padAxes[0] = 0;
    CHECK(mapInput(remapped, raw).axes[2] == 0);

    auto remappedAxis = p;
    remappedAxis.directions[0][0].pad = PadToken::RX_NEG;
    remappedAxis.directions[0][1].pad = PadToken::RX_POS;
    remappedAxis.axes[0].deadzone = 0.1;
    remappedAxis.axes[2].deadzone = 0.8;
    raw.padAxes[2] = 0.5f;
    CHECK(mapInput(remappedAxis, raw).axes[2] > 127);
    remappedAxis.buttons[0].pad = PadToken::RX_POS;
    CHECK((mapInput(remappedAxis, raw).buttons & 1u) != 0);
}
