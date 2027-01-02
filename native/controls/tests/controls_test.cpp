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
    for (const auto key : {ControlKey::F8, ControlKey::F9, ControlKey::F10, ControlKey::F11})
        CHECK(isReservedControlKey(key));
    for (const auto key : {ControlKey::F7, ControlKey::F12, ControlKey::A, ControlKey::None})
        CHECK(!isReservedControlKey(key));
    const auto defaults = ControlSettings::defaults();
    CHECK(defaults.active == "default_keyboard");
    CHECK(defaults.activeKeyboard == "default_keyboard" && defaults.activeGamepad == "default_gamepad");
    CHECK(defaults.profiles.size() == 2);
    CHECK(defaults.profiles.contains("default_keyboard") && defaults.profiles.contains("default_gamepad"));
    CHECK(defaults.validate().empty() && defaults.findConflicts().empty());
    const auto& p = defaults.activeProfile();
    CHECK(p.device == "keyboard");
    const std::array<ControlKey, 16> keys{
        ControlKey::Backspace, ControlKey::Num2, ControlKey::Num4, ControlKey::Enter, ControlKey::Up, ControlKey::Right, ControlKey::Down, ControlKey::Left,
        ControlKey::Num1, ControlKey::Num3, ControlKey::Q, ControlKey::E, ControlKey::V, ControlKey::C, ControlKey::X, ControlKey::Z
    };
    const std::array<PadToken, 16> tokens{
        PadToken::SELECT, PadToken::L3, PadToken::R3, PadToken::START, PadToken::DPAD_UP, PadToken::DPAD_RIGHT, PadToken::DPAD_DOWN, PadToken::DPAD_LEFT,
        PadToken::L2, PadToken::R2, PadToken::L1, PadToken::R1, PadToken::TRIANGLE, PadToken::CIRCLE, PadToken::CROSS, PadToken::SQUARE
    };
    for (std::size_t i = 0; i < keys.size(); ++i) CHECK((p.buttons[i] == Binding{keys[i]}));
    CHECK((p.directions[0][0] == Binding{ControlKey::A}));
    CHECK((p.directions[0][1] == Binding{ControlKey::D}));
    CHECK((p.directions[1][0] == Binding{ControlKey::W}));
    CHECK((p.directions[1][1] == Binding{ControlKey::S}));
    CHECK((p.directions[2][0] == Binding{ControlKey::J}));
    CHECK((p.directions[2][1] == Binding{ControlKey::L}));
    CHECK((p.directions[3][0] == Binding{ControlKey::I}));
    CHECK((p.directions[3][1] == Binding{ControlKey::K}));
    for (const auto& a : p.axes) CHECK((a == AxisSettings{0.15, 1.0, false}));
    const auto& gp = defaults.profiles.at("default_gamepad");
    CHECK(gp.device == "gamepad0");
    for (std::size_t i = 0; i < tokens.size(); ++i) CHECK((gp.buttons[i] == Binding{tokens[i]}));
    CHECK(gp.directions[0][0] == Binding{PadToken::LX_NEG});
    CHECK(gp.directions[3][1] == Binding{PadToken::RY_POS});

    CHECK(validInputDevice("keyboard") && validInputDevice("gamepad0") && validInputDevice("gamepad12"));
    for (const std::string bad : {"", "gamepad", "gamepad-1", "gamepad01", "gamepadx", "mouse"})
        CHECK(!validInputDevice(bad));
    CHECK(gamepadIndex("keyboard") == -1 && gamepadIndex("gamepad0") == 0 && gamepadIndex("gamepad12") == 12);
    CHECK(isKeyboardDevice("keyboard") && !isKeyboardDevice("gamepad0"));
    CHECK(parseControlKey("X") == ControlKey::X && controlKeyName(ControlKey::Num2) == "2");
    CHECK(parsePadToken("LX-") == PadToken::LX_NEG && padTokenName(PadToken::CROSS) == "CROSS");
    CHECK(parsePadToken("SOUTH") == PadToken::None && parsePadToken("EAST") == PadToken::None &&
          parsePadToken("NORTH") == PadToken::None && parsePadToken("WEST") == PadToken::None);
    CHECK(bindingKey(Binding{ControlKey::X}) == ControlKey::X);
    CHECK(bindingPad(Binding{PadToken::CROSS}) == PadToken::CROSS);
    CHECK(bindingName(Binding{ControlKey::X}) == "X" && bindingName(Binding{PadToken::CROSS}) == "CROSS");

    const auto sample = ControlSettings::parse(
        "[inputs]\nversion=1\nactive=default_keyboard\n"
        "[profile.default_keyboard]\ndevice=keyboard\ncross=X\nlx.negative=A\nlx.deadzone=0.15\nlx.sensitivity=1.0\nlx.invert=false\n"
        "[profile.pad]\ndevice=gamepad2\ncross=CROSS\nlx.negative=LX-\n");
    CHECK(sample.activeProfile().buttons[14] == Binding{ControlKey::X});
    CHECK(sample.profiles.at("pad").device == "gamepad2");
    CHECK(sample.profiles.at("pad").buttons[14] == Binding{PadToken::CROSS});
    CHECK(sample.profiles.at("pad").directions[0][0] == Binding{PadToken::LX_NEG});
    CHECK(sample.serialize() == ControlSettings::parse(sample.serialize()).serialize());
    CHECK(sample.serialize().starts_with("[Input]\nversion=1\nactive=default_keyboard\n"));
    const auto reserved = ControlSettings::parse(
        "[Input]\nversion=1\nactive=default_keyboard\n"
        "[Input.profile.default_keyboard]\ndevice=keyboard\ncross=F8\nlx.negative=F9\ncircle=Q\n");
    CHECK(reserved.activeProfile().buttons[14] == Binding{ControlKey::X});
    CHECK(reserved.activeProfile().directions[0][0] == Binding{ControlKey::A});
    CHECK(reserved.activeProfile().buttons[13] == Binding{ControlKey::Q});
    const auto reservedConflict = ControlSettings::parse(
        "[Input]\nversion=1\nactive=default_keyboard\n"
        "[Input.profile.default_keyboard]\ndevice=keyboard\ncross=F8\ncircle=P\n");
    CHECK(reservedConflict.activeProfile().buttons[14] == Binding{ControlKey::X});
    CHECK(reservedConflict.activeProfile().buttons[13] == Binding{ControlKey::P});
    CHECK(reservedConflict.validate().empty() && reservedConflict.findConflicts().empty());
    auto invalidReserved = defaults;
    invalidReserved.profiles["default_keyboard"].buttons[0] = Binding{ControlKey::F8};
    CHECK(!invalidReserved.validate().empty());
    RawInputState reservedRaw;
    reservedRaw.keyDown[static_cast<std::size_t>(ControlKey::F8)] = true;
    CHECK(mapInput(reserved.activeProfile(), reservedRaw).buttons == 0xffff);
    CHECK(mapInput(reservedConflict.activeProfile(), reservedRaw).buttons == 0xffff);
    CHECK(ControlSettings::parse("[Input]\nversion=1\nactive=default_keyboard\n[Input.profile.default_keyboard]\ndevice=keyboard\ncross=Q\n").activeProfile().buttons[14] == Binding{ControlKey::Q});
    const auto reordered = ControlSettings::parse(
        "[Input]\nversion=1\nactive=default_gamepad\n"
        "[Input.profile.default_gamepad]\ncircle=CIRCLE\ncross=TRIANGLE\ndevice=gamepad0\n");
    CHECK(reordered.profiles.at("default_gamepad").device == "gamepad0");
    CHECK(reordered.profiles.at("default_gamepad").buttons[13] == Binding{PadToken::CIRCLE});
    CHECK(reordered.profiles.at("default_gamepad").buttons[14] == Binding{PadToken::TRIANGLE});
    const auto rejectedFaceName = ControlSettings::parse(
        "[Input]\nversion=1\nactive=default_gamepad\n"
        "[Input.profile.default_gamepad]\ndevice=gamepad0\ncross=SOUTH\n");
    CHECK(rejectedFaceName.profiles.at("default_gamepad").buttons[14] == Binding{PadToken::CROSS});
    const auto fallbackActive = ControlSettings::parse(
        "[Input]\nversion=1\nactive=missing\n"
        "[Input.profile.default_gamepad]\ndevice=gamepad0\n"
        "[Input.profile.default_keyboard]\ndevice=keyboard\n");
    CHECK(fallbackActive.active == "default_keyboard");
    CHECK(ControlSettings::parse("; comment\n# comment\n[other]\nabc=1\n[controls]\nversion=1\nactive=gone\n[profile.zed]\ndevice=99\nwat=x\n").active == "zed");
    CHECK(ControlSettings::parse("[controls]\nversion=2\n[profile.default]\n").serialize() == defaults.serialize());
    const auto brokenHeader = ControlSettings::parse("[profile.default]\ncross=X\n[profile.other\ncross=Q\n");
    CHECK(brokenHeader.activeProfile().buttons[14] == Binding{ControlKey::X});
    CHECK(ControlSettings::parse("[profile.bad name]\ncross=Q\n").profiles.size() == 2);
    const auto malformed = ControlSettings::parse("[controls]\nversion=1\n[profile.default]\ncross=invalid\nlx.deadzone=NaN\nlx.sensitivity=9\nlx.invert=bad\ndevice=-1\n");
    CHECK(malformed.activeProfile().buttons[14] == Binding{ControlKey::X});
    CHECK((malformed.activeProfile().axes[0] == AxisSettings{0.15, 1.0, false}));
    CHECK(malformed.activeProfile().device == "keyboard");
    CHECK(ControlSettings::parse("[controls]\nactive=absent\n[profile.other]\n").active == "other");
    auto slots = defaults;
    slots.profiles.emplace("pad2", ControlSettings::defaultProfile("gamepad2"));
    slots.setActiveProfile("pad2");
    CHECK(slots.active == "pad2" && slots.activeGamepad == "pad2");
    slots.setActiveProfile("default_keyboard");
    CHECK(slots.activeKeyboard == "default_keyboard" && slots.activeGamepad == "pad2");
    CHECK(ControlSettings::parse(slots.serialize()).activeGamepad == "pad2");
    auto wrongSlot = defaults;
    wrongSlot.activeGamepad = "default_keyboard";
    CHECK(!wrongSlot.validate().empty());

    const auto path = std::filesystem::temp_directory_path() / "drakengard-controls-test-missing.ini";
    std::filesystem::remove(path);
    ControlSettings loaded;
    CHECK(!loaded.loadFile(path.string()) && loaded.serialize() == defaults.serialize());
    auto invalid = defaults;
    invalid.profiles["default_keyboard"].device = "bogus";
    invalid.profiles["default_keyboard"].axes[0].deadzone = 2;
    CHECK(!invalid.validate().empty());
    invalid = defaults;
    invalid.profiles["default_keyboard"].buttons[0] = Binding{PadToken::CROSS};
    CHECK(!invalid.validate().empty());
    invalid = defaults;
    invalid.profiles["default_gamepad"].buttons[0] = Binding{ControlKey::X};
    CHECK(!invalid.validate().empty());
    auto conflict = defaults;
    conflict.profiles["default_keyboard"].buttons[0] = Binding{ControlKey::X};
    conflict.profiles["default_keyboard"].directions[0][0] = Binding{ControlKey::X};
    CHECK(conflict.findConflicts().size() == 1);
    conflict = defaults;
    conflict.active = "default_gamepad";
    conflict.profiles["default_gamepad"].buttons[0] = Binding{PadToken::CROSS};
    conflict.profiles["default_gamepad"].directions[0][0] = Binding{PadToken::CROSS};
    CHECK(conflict.findConflicts().size() == 1);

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

    // Keyboard profiles ignore gamepad input, and gamepad profiles ignore keyboard input.
    raw.gamepadConnected = true;
    raw.padButtons[static_cast<std::size_t>(PhysicalPadButton::Cross)] = true;
    raw.padAxes[0] = 0.15f;
    CHECK((mapInput(p, raw).buttons & (1u << 14)) != 0 && mapInput(p, raw).axes[2] == 127);
    auto gpProfile = ControlSettings::defaultProfile("gamepad3");
    CHECK(gpProfile.device == "gamepad3");
    raw.padAxes.fill(0);
    raw.keyDown[static_cast<std::size_t>(ControlKey::X)] = true;
    raw.keyDown[static_cast<std::size_t>(ControlKey::A)] = true;
    mapped = mapInput(gpProfile, raw);
    CHECK((mapped.buttons & (1u << 14)) == 0 && mapped.axes[2] == 127);

    raw.keyDown.fill(false);
    raw.padButtons.fill(false);
    raw.padAxes.fill(0);
    raw.padAxes[0] = 0.149f;
    mapped = mapInput(gpProfile, raw);
    CHECK((mapped.buttons & (1u << 14)) != 0 && mapped.axes[2] == 127);
    raw.padAxes[0] = 0.15f;
    CHECK(mapInput(gpProfile, raw).axes[2] > 127);
    raw.padAxes[0] = 1;
    CHECK(mapInput(gpProfile, raw).axes[2] == 255);

    auto adjusted = gpProfile;
    adjusted.axes[0].sensitivity = 2;
    adjusted.axes[0].invert = true;
    raw.padAxes[0] = 0.15f;
    CHECK(mapInput(adjusted, raw).axes[2] < 127);
    raw.padAxes[0] = 1;
    CHECK(mapInput(adjusted, raw).axes[2] == 0);
    raw.gamepadConnected = false;
    raw.keyDown.fill(false);
    CHECK(mapInput(gpProfile, raw).buttons == 0xffff && mapInput(gpProfile, raw).axes[2] == 127);

    auto remapped = gpProfile;
    remapped.buttons[0] = Binding{PadToken::LX_POS};
    raw.gamepadConnected = true;
    raw.padAxes[0] = 0.8f;
    mapped = mapInput(remapped, raw);
    CHECK((mapped.buttons & 1u) == 0);
    remapped.directions[0][0] = Binding{PadToken::CROSS};
    remapped.directions[0][1] = Binding{PadToken::None};
    raw.padButtons[static_cast<std::size_t>(PhysicalPadButton::Cross)] = true;
    raw.padAxes[0] = 0;
    CHECK(mapInput(remapped, raw).axes[2] == 0);

    auto remappedAxis = gpProfile;
    remappedAxis.directions[0][0] = Binding{PadToken::RX_NEG};
    remappedAxis.directions[0][1] = Binding{PadToken::RX_POS};
    remappedAxis.axes[0].deadzone = 0.1;
    remappedAxis.axes[2].deadzone = 0.8;
    raw.padButtons.fill(false);
    raw.padAxes[2] = 0.5f;
    CHECK(mapInput(remappedAxis, raw).axes[2] > 127);
    remappedAxis.buttons[0] = Binding{PadToken::RX_POS};
    CHECK((mapInput(remappedAxis, raw).buttons & 1u) != 0);

    RawInputState both;
    both.keyDown[static_cast<std::size_t>(ControlKey::Q)] = true;
    both.gamepadConnected = true;
    both.padButtons[static_cast<std::size_t>(PhysicalPadButton::Cross)] = true;
    auto keyboard = ControlSettings::defaultProfile("keyboard");
    auto gamepad = ControlSettings::defaultProfile("gamepad0");
    const auto combined = mapInput(keyboard, gamepad, both);
    CHECK((combined.buttons & (1u << 14)) == 0);
}
