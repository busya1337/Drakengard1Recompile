#include "ActionBindings.h"

#include "IniFile.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

namespace drakengard {
namespace {

constexpr std::array<std::pair<PadToken, std::size_t>, 16> buttonSlots{{
    {PadToken::SELECT, 0}, {PadToken::L3, 1}, {PadToken::R3, 2}, {PadToken::START, 3},
    {PadToken::DPAD_UP, 4}, {PadToken::DPAD_RIGHT, 5}, {PadToken::DPAD_DOWN, 6}, {PadToken::DPAD_LEFT, 7},
    {PadToken::L2, 8}, {PadToken::R2, 9}, {PadToken::L1, 10}, {PadToken::R1, 11},
    {PadToken::NORTH, 12}, {PadToken::EAST, 13}, {PadToken::SOUTH, 14}, {PadToken::WEST, 15},
}};

std::string normalizeDevice(std::string_view device) {
    return validInputDevice(device) ? std::string(device) : std::string("keyboard");
}

bool validKeyName(std::string_view value) {
    return controlKeyName(parseControlKey(value)) == value;
}

bool validPadName(std::string_view value) {
    const auto token = parsePadToken(value);
    if (padTokenName(token) != value) return false;
    if (token == PadToken::None) return true;
    for (const auto& [slot, index] : buttonSlots) {
        (void)index;
        if (slot == token) return true;
    }
    return false;
}

bool validActionBindingForDevice(std::string_view device, const Binding& binding) {
    if (isKeyboardDevice(device)) {
        const auto* key = std::get_if<ControlKey>(&binding.token);
        return key && static_cast<std::size_t>(*key) < static_cast<std::size_t>(ControlKey::Count) &&
            !isReservedControlKey(*key) && validKeyName(controlKeyName(*key));
    }
    if (gamepadIndex(device) < 0) return false;
    const auto* pad = std::get_if<PadToken>(&binding.token);
    return pad && static_cast<std::size_t>(*pad) < static_cast<std::size_t>(PadToken::Count) &&
        validPadName(padTokenName(*pad));
}

bool buttonSlot(PadToken token, std::size_t& slot) {
    for (const auto& [candidate, index] : buttonSlots) {
        if (candidate == token) {
            slot = index;
            return true;
        }
    }
    return false;
}

Binding effectiveBinding(const ActionBindings& bindings, const ActionDescriptor& descriptor) {
    if (const auto context = bindings.bindings.find(std::string(descriptor.context)); context != bindings.bindings.end()) {
        if (const auto action = context->second.find(std::string(descriptor.id)); action != context->second.end())
            return action->second;
    }
    return descriptor.defaultBinding(bindings.device);
}

const ActionDescriptor* findDescriptor(std::string_view context, std::string_view id) {
    for (const auto& descriptor : actionCatalog())
        if (descriptor.context == context && descriptor.id == id) return &descriptor;
    return nullptr;
}

std::string fallbackProfile(std::string_view profile, std::string_view expectedProfile = {}) {
    if (validControlProfileName(profile)) return std::string(profile);
    if (validControlProfileName(expectedProfile)) return std::string(expectedProfile);
    return "default";
}

void setError(std::string* error, std::string message) {
    if (error) *error = std::move(message);
}

bool aliasMismatch(const ActionBindings& bindings, std::string& message) {
    std::map<PadToken, std::pair<Binding, std::string>> groups;
    for (const auto& descriptor : actionCatalog()) {
        const auto label = std::string(descriptor.context) + "/" + std::string(descriptor.id);
        const auto binding = effectiveBinding(bindings, descriptor);
        const auto [it, inserted] = groups.emplace(descriptor.output, std::make_pair(binding, label));
        if (!inserted && !(it->second.first == binding)) {
            message = "conflicting alias bindings for output " + std::string(padTokenName(descriptor.output)) +
                      ": " + label + " (" + std::string(bindingName(binding)) + ") vs " +
                      it->second.second + " (" + std::string(bindingName(it->second.first)) + ")";
            return true;
        }
    }
    return false;
}

bool safeBindingsPath(const std::filesystem::path& path, std::string* error) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        const auto status = fs::symlink_status(parent, ec);
        if (!ec && fs::exists(status) && (fs::is_symlink(status) || !fs::is_directory(status))) {
            setError(error, "bindings directory is not a regular directory: " + parent.string());
            return false;
        }
        if (ec && ec != std::errc::no_such_file_or_directory) {
            setError(error, "cannot inspect bindings directory: " + ec.message());
            return false;
        }
    }
    ec.clear();
    const auto status = fs::symlink_status(path, ec);
    if (!ec && fs::is_symlink(status)) {
        setError(error, "bindings file must not be a symlink: " + path.string());
        return false;
    }
    if (!ec && fs::exists(status) && !fs::is_regular_file(status)) {
        setError(error, "bindings path is not a regular file: " + path.string());
        return false;
    }
    if (ec && ec != std::errc::no_such_file_or_directory) {
        setError(error, "cannot inspect bindings file: " + ec.message());
        return false;
    }
    return true;
}

void updateIni(config::IniFile& ini, const ActionBindings& bindings) {
    ini.set("Bindings", "version", std::to_string(bindings.version));
    ini.set("Bindings", "profile", bindings.profile);
    ini.set("Bindings", "device", bindings.device);
    for (const auto& descriptor : actionCatalog()) {
        const auto binding = effectiveBinding(bindings, descriptor);
        ini.set(descriptor.context, descriptor.id, bindingName(binding));
    }
}

} // namespace

const std::vector<ActionDescriptor>& actionCatalog() {
static const std::vector<ActionDescriptor> catalog{
        {"Menu", "Меню", "menu_confirm", "Подтвердить / выбрать", PadToken::SOUTH, ControlKey::X, PadToken::SOUTH},
        {"Menu", "Меню", "menu_back", "Назад", PadToken::NORTH, ControlKey::V, PadToken::NORTH},
        {"Menu", "Меню", "menu_start", "Начать / продолжить", PadToken::START, ControlKey::Enter, PadToken::START},
        {"Menu", "Меню", "menu_up", "Вверх", PadToken::DPAD_UP, ControlKey::Up, PadToken::DPAD_UP},
        {"Menu", "Меню", "menu_down", "Вниз", PadToken::DPAD_DOWN, ControlKey::Down, PadToken::DPAD_DOWN},
        {"Menu", "Меню", "menu_left", "Влево", PadToken::DPAD_LEFT, ControlKey::Left, PadToken::DPAD_LEFT},
        {"Menu", "Меню", "menu_right", "Вправо", PadToken::DPAD_RIGHT, ControlKey::Right, PadToken::DPAD_RIGHT},

        {"Ground", "Наземный бой", "ground_jump_talk", "Прыжок / разговор", PadToken::SOUTH, ControlKey::X, PadToken::SOUTH},
        {"Ground", "Наземный бой", "ground_attack", "Атака", PadToken::WEST, ControlKey::Z, PadToken::WEST},
        {"Ground", "Наземный бой", "ground_magic_finish", "Магия / добивание", PadToken::NORTH, ControlKey::V, PadToken::NORTH},
        {"Ground", "Наземный бой", "ground_ally", "Команда союзнику", PadToken::EAST, ControlKey::C, PadToken::EAST},
        {"Ground", "Наземный бой", "ground_dodge_left", "Уклонение влево", PadToken::L1, ControlKey::Q, PadToken::L1},
        {"Ground", "Наземный бой", "ground_dodge_right", "Уклонение вправо", PadToken::R1, ControlKey::E, PadToken::R1},
        {"Ground", "Наземный бой", "ground_guard", "Защита", PadToken::L2, ControlKey::Num1, PadToken::L2},
        {"Ground", "Наземный бой", "ground_weapon_wheel", "Выбор оружия", PadToken::R2, ControlKey::Num3, PadToken::R2},
        {"Ground", "Наземный бой", "ground_enemy_health", "Здоровье врагов", PadToken::L3, ControlKey::Num2, PadToken::L3},
        {"Ground", "Наземный бой", "ground_map", "Карта", PadToken::R3, ControlKey::Num4, PadToken::R3},
        {"Ground", "Наземный бой", "ground_mount", "Оседлать дракона", PadToken::SELECT, ControlKey::Backspace, PadToken::SELECT},
        {"Ground", "Наземный бой", "ground_pause", "Пауза", PadToken::START, ControlKey::Enter, PadToken::START},

        {"Strafe", "Полёт/стрейф", "strafe_fire", "Выстрел / залп", PadToken::WEST, ControlKey::Z, PadToken::WEST},
        {"Strafe", "Полёт/стрейф", "strafe_magic", "Магия", PadToken::NORTH, ControlKey::V, PadToken::NORTH},
        {"Strafe", "Полёт/стрейф", "strafe_accelerate_turn", "Ускорение / поворот", PadToken::SOUTH, ControlKey::X, PadToken::SOUTH},
        {"Strafe", "Полёт/стрейф", "strafe_roll_left", "Бочка влево", PadToken::L1, ControlKey::Q, PadToken::L1},
        {"Strafe", "Полёт/стрейф", "strafe_roll_right", "Бочка вправо", PadToken::R1, ControlKey::E, PadToken::R1},
        {"Strafe", "Полёт/стрейф", "strafe_dismount", "Спешиться", PadToken::SELECT, ControlKey::Backspace, PadToken::SELECT},
        {"Strafe", "Полёт/стрейф", "strafe_pause", "Пауза", PadToken::START, ControlKey::Enter, PadToken::START},

        {"Aerial", "Воздушный бой", "aerial_fire", "Выстрел / залп", PadToken::WEST, ControlKey::Z, PadToken::WEST},
        {"Aerial", "Воздушный бой", "aerial_magic", "Магия", PadToken::NORTH, ControlKey::V, PadToken::NORTH},
        {"Aerial", "Воздушный бой", "aerial_accelerate_turn", "Ускорение / поворот", PadToken::SOUTH, ControlKey::X, PadToken::SOUTH},
        {"Aerial", "Воздушный бой", "aerial_roll_left", "Бочка влево", PadToken::L1, ControlKey::Q, PadToken::L1},
        {"Aerial", "Воздушный бой", "aerial_roll_right", "Бочка вправо", PadToken::R1, ControlKey::E, PadToken::R1},
        {"Aerial", "Воздушный бой", "aerial_target_next", "Сменить цель", PadToken::EAST, ControlKey::C, PadToken::EAST},
        {"Aerial", "Воздушный бой", "aerial_target_camera", "Камера на цель", PadToken::L2, ControlKey::Num1, PadToken::L2},
        {"Aerial", "Воздушный бой", "aerial_face_enemy", "Развернуться к врагу", PadToken::R2, ControlKey::Num3, PadToken::R2},
        {"Aerial", "Воздушный бой", "aerial_mount_dismount", "Оседлать / спешиться", PadToken::SELECT, ControlKey::Backspace, PadToken::SELECT},
        {"Aerial", "Воздушный бой", "aerial_pause", "Пауза", PadToken::START, ControlKey::Enter, PadToken::START},

        {"WeaponWheel", "Колесо оружия", "weapon_wheel_open", "Открыть колесо оружия", PadToken::R2, ControlKey::Num3, PadToken::R2},

        {"Special.Rings", "Особые кольца", "rings_white", "Белое кольцо", PadToken::WEST, ControlKey::Z, PadToken::WEST},
        {"Special.Rings", "Особые кольца", "rings_black", "Чёрное кольцо", PadToken::NORTH, ControlKey::V, PadToken::NORTH},

        {"Cutscene", "Сцены", "cutscene_skip", "Пропустить сцену", PadToken::SOUTH, ControlKey::X, PadToken::SOUTH},
        {"Cutscene", "Сцены", "cutscene_start", "Продолжить / старт", PadToken::START, ControlKey::Enter, PadToken::START},

        {"Pause", "Пауза", "pause_resume", "Вернуться в игру", PadToken::SOUTH, ControlKey::X, PadToken::SOUTH},
        {"Pause", "Пауза", "pause_back", "Назад / закрыть меню", PadToken::NORTH, ControlKey::V, PadToken::NORTH},

        {"Common", "Общие", "common_start", "Пауза / старт", PadToken::START, ControlKey::Enter, PadToken::START},
        {"Common", "Общие", "common_select", "Select", PadToken::SELECT, ControlKey::Backspace, PadToken::SELECT},
    };
    return catalog;
}

bool validControlProfileName(std::string_view profile) {
    if (profile.empty() || profile.size() > 32) return false;
    for (const unsigned char c : profile) {
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    }
    return true;
}

std::filesystem::path actionBindingsPath(const std::filesystem::path& configDir, std::string_view profile) {
    if (!validControlProfileName(profile)) return {};
    return configDir / ("Bindings." + std::string(profile) + ".ini");
}

ActionBindings ActionBindings::defaults(std::string_view profile, std::string_view device) {
    ActionBindings result;
    result.profile = fallbackProfile(profile);
    result.device = normalizeDevice(device);
    result.bindings.clear();
    for (const auto& descriptor : actionCatalog())
        result.bindings[std::string(descriptor.context)][std::string(descriptor.id)] =
            descriptor.defaultBinding(result.device);
    return result;
}

ActionBindings ActionBindings::fromProfile(std::string_view profileName, const ControlProfile& profile) {
    ActionBindings result;
    result.version = 2;
    result.profile = fallbackProfile(profileName);
    result.device = normalizeDevice(profile.device);
    result.bindings.clear();
    for (const auto& descriptor : actionCatalog()) {
        Binding binding = descriptor.defaultBinding(result.device);
        std::size_t slot = 0;
        if (buttonSlot(descriptor.output, slot)) {
            const auto& profileBinding = profile.buttons[slot];
            if (isKeyboardDevice(result.device) &&
                std::holds_alternative<ControlKey>(profileBinding.token) &&
                isReservedControlKey(bindingKey(profileBinding)))
                binding = Binding{ControlKey::None};
            else if (validActionBindingForDevice(result.device, profileBinding))
                binding = profileBinding;
        }
        result.bindings[std::string(descriptor.context)][std::string(descriptor.id)] = binding;
    }
    return result;
}

ActionBindings ActionBindings::parse(std::string_view text, std::string_view expectedProfile, std::string* error) {
    return parse(text, expectedProfile, std::string_view{}, error);
}

ActionBindings ActionBindings::parse(std::string_view text, std::string_view expectedProfile,
                                     std::string_view expectedDevice, std::string* error) {
    const bool constrainDevice = !expectedDevice.empty();
    const std::string constrainedFallback = constrainDevice ? std::string(expectedDevice) : std::string("keyboard");
    const auto failed = [&](std::string message, std::string_view profile, std::string_view fallbackDev) {
        setError(error, std::move(message));
        return defaults(profile, fallbackDev);
    };
    config::IniFile ini;
    std::string iniError;
    if (!config::IniFile::parse(text, &ini, &iniError))
        return failed(iniError.empty() ? "malformed bindings INI" : iniError,
                      expectedProfile, constrainedFallback);
    if (ini.get("Bindings", "version") != "2")
        return failed("unsupported or missing bindings version", expectedProfile, constrainedFallback);
    if (!ini.has("Bindings", "profile"))
        return failed("missing bindings profile field", expectedProfile, constrainedFallback);
    const auto profile = ini.get("Bindings", "profile");
    if (!validControlProfileName(profile))
        return failed("invalid bindings profile name: " + profile, expectedProfile, constrainedFallback);
    if (!expectedProfile.empty() && profile != expectedProfile)
        return failed("bindings profile '" + profile + "' does not match expected profile '" +
                      std::string(expectedProfile) + "'", profile, constrainedFallback);
    const auto deviceText = ini.get("Bindings", "device");
    if (!validInputDevice(deviceText))
        return failed("missing or invalid bindings device: " + deviceText, profile, constrainedFallback);
    if (constrainDevice && deviceText != expectedDevice)
        return failed("bindings device '" + deviceText + "' does not match expected device '" +
                      std::string(expectedDevice) + "'", profile, constrainedFallback);
    const std::string parsedDevice = deviceText;
    ActionBindings result = defaults(profile, parsedDevice);
    result.preserveFormat_ = true;
    result.preservedText_ = std::string(text);
    std::vector<PadToken> reservedOutputs;
    for (const auto& descriptor : actionCatalog()) {
        const std::string section(descriptor.context);
        const std::string key(descriptor.id);
        Binding binding = descriptor.defaultBinding(parsedDevice);
        if (ini.has(section, key)) {
            const auto value = ini.get(section, key);
            if (isKeyboardDevice(parsedDevice)) {
                if (!validKeyName(value))
                    return failed("invalid keyboard binding for " + section + "/" + key + ": " + value,
                                  profile, parsedDevice);
                const auto parsedKey = parseControlKey(value);
                if (isReservedControlKey(parsedKey)) {
                    binding = Binding{ControlKey::None};
                    reservedOutputs.push_back(descriptor.output);
                } else {
                    binding = Binding{parsedKey};
                }
            } else {
                if (!validPadName(value))
                    return failed("invalid pad binding for " + section + "/" + key + ": " + value,
                                  profile, parsedDevice);
                binding = Binding{parsePadToken(value)};
            }
        }
        result.bindings[section][key] = binding;
    }
    for (const auto output : reservedOutputs)
        for (const auto& descriptor : actionCatalog())
            if (descriptor.output == output)
                result.bindings[std::string(descriptor.context)][std::string(descriptor.id)] =
                    Binding{ControlKey::None};
    std::string mismatch;
    if (aliasMismatch(result, mismatch)) return failed(mismatch, profile, parsedDevice);
    if (error) error->clear();
    return result;
}

bool ActionBindings::loadFile(const std::filesystem::path& path, std::string_view expectedProfile,
                              std::string* error) {
    return loadFile(path, expectedProfile, std::string_view{}, error);
}

bool ActionBindings::loadFile(const std::filesystem::path& path, std::string_view expectedProfile,
                              std::string_view expectedDevice, std::string* error) {
    namespace fs = std::filesystem;
    std::string pathError;
    if (!safeBindingsPath(path, &pathError)) {
        setError(error, pathError);
        return false;
    }
    std::error_code ec;
    if (!fs::is_regular_file(path, ec) || ec) {
        setError(error, "cannot read bindings file: " + path.string());
        return false;
    }
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        setError(error, "cannot read bindings file: " + path.string());
        return false;
    }
    std::ostringstream contents;
    contents << file.rdbuf();
    if (file.bad()) {
        setError(error, "failed reading bindings file: " + path.string());
        return false;
    }
    std::string parseError;
    auto parsed = parse(contents.str(), expectedProfile, expectedDevice, &parseError);
    if (!parseError.empty()) {
        setError(error, parseError);
        return false;
    }
    const auto validation = parsed.validate();
    if (!validation.empty()) {
        setError(error, validation.front());
        return false;
    }
    const auto conflicts = parsed.findConflicts();
    if (!conflicts.empty()) {
        setError(error, conflicts.front());
        return false;
    }
    *this = std::move(parsed);
    if (error) error->clear();
    return true;
}

bool ActionBindings::saveFile(const std::filesystem::path& path, std::string* error) const {
    namespace fs = std::filesystem;
    const auto validation = validate();
    if (!validation.empty()) {
        setError(error, validation.front());
        return false;
    }
    const auto conflicts = findConflicts();
    if (!conflicts.empty()) {
        setError(error, conflicts.front());
        return false;
    }
    std::string pathError;
    if (!safeBindingsPath(path, &pathError)) {
        setError(error, pathError);
        return false;
    }
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::error_code ec;
        fs::create_directories(parent, ec);
        if (ec) {
            setError(error, "cannot create bindings directory: " + ec.message());
            return false;
        }
    }
    auto lockPath = path;
    lockPath += ".lock";
    config::FileLock lock(lockPath, error);
    if (!lock.locked()) return false;
    if (!safeBindingsPath(path, &pathError)) {
        setError(error, pathError);
        return false;
    }
    const auto serialized = serialize();
    if (!config::writeAtomic(path, serialized, error)) return false;
    if (error) error->clear();
    return true;
}

std::string ActionBindings::serialize() const {
    config::IniFile preserved;
    if (preserveFormat_ && config::IniFile::parse(preservedText_, &preserved)) {
        updateIni(preserved, *this);
        return preserved.serialize();
    }
    std::ostringstream out;
    out << "[Bindings]\nversion=" << version << "\nprofile=" << profile
        << "\ndevice=" << device << "\n";
    std::vector<std::string> contexts;
    for (const auto& descriptor : actionCatalog()) {
        if (std::find(contexts.begin(), contexts.end(), descriptor.context) == contexts.end())
            contexts.emplace_back(descriptor.context);
    }
    for (const auto& context : contexts) {
        out << "\n[" << context << "]\n";
        for (const auto& descriptor : actionCatalog()) {
            if (descriptor.context != context) continue;
            const auto binding = effectiveBinding(*this, descriptor);
            out << descriptor.id << "=" << bindingName(binding) << "\n";
        }
    }
    return out.str();
}

std::vector<std::string> ActionBindings::validate() const {
    std::vector<std::string> errors;
    if (version != 2) errors.emplace_back("Unsupported bindings version");
    if (!validControlProfileName(profile)) errors.emplace_back("Invalid bindings profile name");
    if (!validInputDevice(device)) errors.emplace_back("Invalid bindings device");
    for (const auto& [context, actions] : bindings) {
        for (const auto& [id, binding] : actions) {
            if (!findDescriptor(context, id)) {
                errors.emplace_back("Unknown action binding: " + context + "/" + id);
                continue;
            }
            if (!validActionBindingForDevice(device, binding))
                errors.emplace_back("Invalid binding: " + context + "/" + id);
        }
    }
    std::map<PadToken, std::pair<Binding, std::string>> groups;
    for (const auto& descriptor : actionCatalog()) {
        const auto label = std::string(descriptor.context) + "/" + std::string(descriptor.id);
        const auto binding = effectiveBinding(*this, descriptor);
        const auto [it, inserted] = groups.emplace(descriptor.output, std::make_pair(binding, label));
        if (!inserted && !(it->second.first == binding))
            errors.emplace_back("Alias mismatch for output " + std::string(padTokenName(descriptor.output)) +
                                ": " + label + " vs " + it->second.second);
    }
    return errors;
}

std::vector<std::string> ActionBindings::findConflicts() const {
    std::vector<std::string> conflicts;
    std::map<PadToken, std::pair<Binding, std::string>> groups;
    for (const auto& descriptor : actionCatalog()) {
        const auto label = std::string(descriptor.context) + "/" + std::string(descriptor.id);
        const auto binding = effectiveBinding(*this, descriptor);
        const auto [it, inserted] = groups.emplace(descriptor.output, std::make_pair(binding, label));
        if (!inserted && !(it->second.first == binding))
            conflicts.emplace_back("Alias mismatch for output " + std::string(padTokenName(descriptor.output)) +
                                   ": " + label + " vs " + it->second.second);
    }
    if (isKeyboardDevice(device)) {
        std::map<ControlKey, std::pair<PadToken, std::string>> keys;
        for (const auto& descriptor : actionCatalog()) {
            const auto label = std::string(descriptor.context) + "/" + std::string(descriptor.id);
            const auto binding = effectiveBinding(*this, descriptor);
            if (!validActionBindingForDevice(device, binding)) continue;
            const auto key = bindingKey(binding);
            if (key == ControlKey::None) continue;
            const auto [it, inserted] = keys.emplace(key, std::make_pair(descriptor.output, label));
            if (!inserted && it->second.first != descriptor.output)
                conflicts.emplace_back("Duplicate keyboard binding " + std::string(controlKeyName(key)) +
                                       ": " + label + " (" + std::string(padTokenName(descriptor.output)) +
                                       ") conflicts with " + it->second.second + " (" +
                                       std::string(padTokenName(it->second.first)) + ")");
        }
    } else if (gamepadIndex(device) >= 0) {
        std::map<PadToken, std::pair<PadToken, std::string>> pads;
        for (const auto& descriptor : actionCatalog()) {
            const auto label = std::string(descriptor.context) + "/" + std::string(descriptor.id);
            const auto binding = effectiveBinding(*this, descriptor);
            if (!validActionBindingForDevice(device, binding)) continue;
            const auto pad = bindingPad(binding);
            if (pad == PadToken::None) continue;
            const auto [it, inserted] = pads.emplace(pad, std::make_pair(descriptor.output, label));
            if (!inserted && it->second.first != descriptor.output)
                conflicts.emplace_back("Duplicate pad binding " + std::string(padTokenName(pad)) +
                                       ": " + label + " (" + std::string(padTokenName(descriptor.output)) +
                                       ") conflicts with " + it->second.second + " (" +
                                       std::string(padTokenName(it->second.first)) + ")");
        }
    }
    return conflicts;
}

ActionBinding ActionBindings::binding(std::string_view context, std::string_view id) const {
    for (const auto& descriptor : actionCatalog()) {
        if (descriptor.context != context || descriptor.id != id) continue;
        return effectiveBinding(*this, descriptor);
    }
    return {};
}

bool ActionBindings::setBinding(std::string_view context, std::string_view id, ActionBinding binding) {
    const auto* target = findDescriptor(context, id);
    if (!target || !validActionBindingForDevice(device, binding)) return false;
    for (const auto& descriptor : actionCatalog()) {
        if (descriptor.output == target->output)
            bindings[std::string(descriptor.context)][std::string(descriptor.id)] = binding;
    }
    return true;
}

bool ActionBindings::isDefault() const {
    if (!validInputDevice(device)) return false;
    for (const auto& descriptor : actionCatalog())
        if (effectiveBinding(*this, descriptor) != descriptor.defaultBinding(device)) return false;
    return true;
}

ControlProfile applyActionBindings(const ControlProfile& profile, const ActionBindings& bindings) {
    ControlProfile result = profile;
    if (profile.device != bindings.device || bindings.isDefault()) return result;
    for (const auto& descriptor : actionCatalog()) {
        std::size_t slot = 0;
        if (!buttonSlot(descriptor.output, slot)) continue;
        const auto binding = effectiveBinding(bindings, descriptor);
        if (!validActionBindingForDevice(profile.device, binding)) continue;
        result.buttons[slot] = binding;
    }
    return result;
}

} // namespace drakengard
