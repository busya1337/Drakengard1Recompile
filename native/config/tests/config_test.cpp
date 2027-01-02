#include "DrakengardConfig.h"
#include "ConfigManager.h"
#include "IniFile.h"
#include "ActionBindings.h"

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#ifndef _WIN32
#include <unistd.h>
#endif

#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " #x "\n"; std::exit(1); } } while (false)
using namespace drakengard::config;
int main() {
    auto c=defaults();
    CHECK(parseText(defaultTemplateText(),&c));
    CHECK(hasValidFirmwareShape(c));
    CHECK(c.activeSlot==1);
    CHECK(c.perfOverlay=="simple");
    for (const auto* mode : {"off","simple","detailed","profiler"}) {
        CHECK(validPerfOverlay(mode));
        auto text=std::string(defaultTemplateText());
        const auto at=text.find("perf_overlay=simple");
        CHECK(at!=std::string::npos);
        text.replace(at,19,std::string("perf_overlay=")+mode);
        CHECK(parseText(text,&c)&&c.perfOverlay==mode);
    }
    for (const auto* mode : {"", "Simple", "detailedx", "unknown"}) {
        auto text=std::string(defaultTemplateText());
        const auto at=text.find("perf_overlay=simple");
        CHECK(at!=std::string::npos);
        text.replace(at,19,std::string("perf_overlay=")+mode);
        CHECK(parseText(text,&c)&&c.perfOverlay=="simple");
    }
    for (const int slot : {1,2,10,999}) {
        auto text=std::string(defaultTemplateText());
        const auto at=text.find("active_slot=1");
        CHECK(at!=std::string::npos);
        text.replace(at,13,"active_slot="+std::to_string(slot));
        CHECK(parseText(text,&c)&&c.activeSlot==slot);
    }
    for (const auto& slot : {"0","-1","garbage"}) {
        auto text=std::string(defaultTemplateText());
        const auto at=text.find("active_slot=1");
        CHECK(at!=std::string::npos);
        text.replace(at,13,"active_slot="+std::string(slot));
        CHECK(parseText(text,&c)&&c.activeSlot==1);
    }
    auto oldTemplate=std::string(defaultTemplateText());
    const auto activeSlotAt=oldTemplate.find("active_slot=1");
    CHECK(activeSlotAt!=std::string::npos);
    oldTemplate.erase(activeSlotAt,std::string("active_slot=1\n").size());
    const auto overlayAt=oldTemplate.find("perf_overlay=simple\n");
    CHECK(overlayAt!=std::string::npos);
    oldTemplate.erase(overlayAt,std::string("perf_overlay=simple\n").size());
    CHECK(parseText(oldTemplate,&c)&&c.activeSlot==1);
    CHECK(c.perfOverlay=="simple");
    CHECK(c.mouse.sensitivity==0.003f&&c.mouse.centerRate==0.01f&&!c.mouse.invertX&&c.mouse.invertY);
    CHECK(!c.debug.testMenu);
    IniFile doc; CHECK(IniFile::parse("; keep\n[Unknown]\nx=one\nx=two\n",&doc));
    CHECK(doc.get("Unknown","x")=="two"); doc.set("Unknown","x","three");
    CHECK(doc.serialize().find("; keep")!=std::string::npos && doc.serialize().find("[Unknown]")!=std::string::npos);
    CHECK(!IniFile::parse("[bad\nx=1\n",&doc)); CHECK(!IniFile::parse("x=1\n",&doc));
    CHECK(!IniFile::parse("\xef\xbb\xbf[Config]\nversion=1\n",&doc));
    CHECK(!parseText("[Config]\nversion=2\n",&c));
    auto invalidSettings=std::string(defaultTemplateText());
    const auto volumeAt=invalidSettings.find("volume=5");
    invalidSettings.replace(volumeAt,8,"volume=900");
    CHECK(parseText(invalidSettings,&c)&&c.volume==5);
    auto invalidMouse=std::string(defaultTemplateText());
    auto sensitivityAt=invalidMouse.find("sensitivity=0.003");
    invalidMouse.replace(sensitivityAt,17,"sensitivity=+0.005");
    const auto invertAt=invalidMouse.find("invert_x=0");
    invalidMouse.replace(invertAt,9,"invert_x=yes");
    CHECK(parseText(invalidMouse,&c)&&c.mouse.sensitivity==0.003f&&!c.mouse.invertX);
    const auto underscored=std::string(defaultTemplateText());
    auto underscoreText=underscored;
    sensitivityAt=underscoreText.find("sensitivity=0.003");
    underscoreText.replace(sensitivityAt,17,"sensitivity=0.0_05");
    CHECK(parseText(underscoreText,&c)&&c.mouse.sensitivity==0.003f);
    invalidMouse += "\n[Debug]\ntest_menu=invalid\n";
    CHECK(parseText(invalidMouse,&c)&&!c.debug.testMenu);
    auto enabledDebug=std::string(defaultTemplateText());
    enabledDebug += "\n[Debug]\ntest_menu=1\n";
    CHECK(parseText(enabledDebug,&c)&&c.debug.testMenu);
    auto oldMouseTemplate=std::string(defaultTemplateText());
    oldMouseTemplate.erase(oldMouseTemplate.find("[Mouse]"),oldMouseTemplate.find("[Audio]")-oldMouseTemplate.find("[Mouse]"));
    CHECK(parseText(oldMouseTemplate,&c)&&c.mouse.sensitivity==0.003f&&c.mouse.centerRate==0.01f&&c.mouse.invertY);
    const auto temp=std::filesystem::temp_directory_path()/"drakengard-config-test";
    std::error_code ec;std::filesystem::remove_all(temp,ec);std::filesystem::create_directories(temp);
    CHECK(ensureConfig(temp));std::string raw;CHECK(loadConfig(temp,&c,&raw));CHECK(hasValidFirmwareShape(c));
    CHECK(raw.find("perf_overlay=simple")!=std::string::npos);
    {
        ConfigManager manager;
        const auto managerDir=temp/"manager";
        std::filesystem::path missing=managerDir/"missing";
        CHECK(manager.load(missing,false));CHECK(!manager.loaded());
        int notifications=0;manager.addListener([&](const auto&){++notifications;});
        CHECK(manager.updateMouse(Mouse{.125f,true,false,.2f}));
        CHECK(manager.snapshot().mouse.sensitivity==.125f&&notifications==1);
        CHECK(!std::filesystem::exists(missing/"config"/"Drakengard.ini"));
        ConfigManager created;
        CHECK(created.load(missing,true));CHECK(created.loaded());
        CHECK(std::filesystem::is_regular_file(missing/"config"/"Drakengard.ini"));
        CHECK(created.snapshot().perfOverlay=="simple");
        CHECK(!created.update([](auto& v){v.perfOverlay="Simple";return true;}));
        CHECK(manager.load(managerDir,true));CHECK(manager.loaded());
        CHECK(manager.updateMouse(Mouse{.25f,false,true,.3f}));
        DrakengardConfig reloaded;CHECK(loadConfig(managerDir,&reloaded));
        CHECK(reloaded.mouse.sensitivity==.25f&&reloaded.mouse.invertY);
        auto bothDevices=manager.snapshot().controls;
        bothDevices.profiles.emplace("pad2",drakengard::ControlSettings::defaultProfile("gamepad2"));
        bothDevices.setActiveProfile("pad2");
        bothDevices.setActiveProfile("default_keyboard");
        CHECK(manager.updateControls(bothDevices));
        CHECK(loadConfig(managerDir,&reloaded));
        CHECK(reloaded.controls.active=="default_keyboard" &&
              reloaded.controls.activeKeyboard=="default_keyboard" &&
              reloaded.controls.activeGamepad=="pad2");
        CHECK(!manager.updateMouse(Mouse{2.f,false,false,.1f}));
        CHECK(manager.snapshot().mouse.sensitivity==.25f);
        auto invalidControls=manager.snapshot().controls;
        invalidControls.profiles.at(invalidControls.active).buttons[0] = drakengard::Binding{drakengard::PadToken::SOUTH};
        CHECK(!manager.updateControls(invalidControls));
        CHECK(manager.snapshot().controls.validate().empty());
        CHECK(notifications==3);
    }
    CHECK(std::filesystem::exists(temp/"config"/"Drakengard.ini.lock"));
    const auto atomicTarget=temp/"atomic.ini", victim=temp/"victim";
    {std::ofstream f(victim);f<<"victim";}
    CHECK(writeAtomic(atomicTarget,"normal"));
    CHECK(std::filesystem::is_regular_file(atomicTarget));
#ifndef _WIN32
    const auto link=temp/"atomic-link.ini";
    std::filesystem::create_symlink(victim,link);
    CHECK(writeAtomic(link,"replacement"));
    {std::ifstream f(victim);std::string value;f>>value;CHECK(value=="victim");}
    CHECK(!std::filesystem::is_symlink(link));
#endif
    CHECK(updateConfig(temp,raw,[](auto& v){v.volume=33;v.activeSlot=3;return true;}));
    CHECK(!updateConfig(temp,{},[](auto& v){v.activeSlot=0;return true;}));
    CHECK(!updateConfig(temp,{},[](auto& v){v.activeSlot=-1;return true;}));
    CHECK(!updateConfig(temp,{},[](auto& v){v.perfOverlay="Simple";return true;}));
    CHECK(loadConfig(temp,&c,&raw));CHECK(c.volume==33&&c.activeSlot==3);
    CHECK(updateConfig(temp,raw,[](auto& v){v.volume=33;v.mouse.sensitivity=0.125f;v.mouse.invertY=true;v.debug.testMenu=true;return true;}));
    CHECK(!updateConfig(temp,raw,[](auto&){return true;}));
    CHECK(loadConfig(temp,&c));CHECK(c.volume==33&&c.mouse.sensitivity==0.125f&&c.mouse.invertY&&c.debug.testMenu);
    CHECK(loadConfig(temp,&c,&raw));
    CHECK(updateConfig(temp,raw,[](auto& v){v.perfOverlay="profiler";return true;},&raw));
    CHECK(loadConfig(temp,&c,&raw)&&c.perfOverlay=="profiler"&&raw.find("perf_overlay=profiler")!=std::string::npos);
    CHECK(loadConfig(temp,&c,&raw));
    CHECK(updateConfig(temp,raw,[](auto& v){v.mouse.sensitivity=0.0001f;v.mouse.centerRate=1.0f;return true;},&raw));
    CHECK(loadConfig(temp,&c)&&c.mouse.sensitivity==0.0001f&&c.mouse.centerRate==1.0f);
    {std::ofstream f(temp/"config"/"Drakengard.ini",std::ios::app);f<<"\n[Unknown]\nx=kept\n; user comment\n[Debug]\ncustom_flag=kept\n; debug comment\n";}
    CHECK(loadConfig(temp,&c,&raw));
    CHECK(updateConfig(temp,raw,[](auto& v){v.volume=34;return true;}));
    CHECK(loadConfig(temp,&c,&raw)&&c.volume==34&&raw.find("; user comment")!=std::string::npos&&raw.find("x=kept")!=std::string::npos&&raw.find("custom_flag=kept")!=std::string::npos&&raw.find("; debug comment")!=std::string::npos);
    CHECK(updateConfig(temp,raw,[](auto& v){v.perfOverlay="detailed";return true;}));
    CHECK(loadConfig(temp,&c,&raw)&&c.perfOverlay=="detailed"&&c.liveScale==1&&raw.find("live_scale=1")!=std::string::npos&&raw.find("; user comment")!=std::string::npos&&raw.find("x=kept")!=std::string::npos&&raw.find("custom_flag=kept")!=std::string::npos&&raw.find("; debug comment")!=std::string::npos);
    const std::string inputText="[Input]\nversion=2\nactive=custom\n; preserve input\n[Input.profile.custom]\ndevice=9\ncustom_binding=YES\n";
    {std::ofstream f(temp/"config"/"Drakengard.ini",std::ios::trunc);f<<raw<<inputText;}
    CHECK(loadConfig(temp,&c,&raw));
    CHECK(updateConfig(temp,raw,[](auto& v){v.volume=35;return true;},&raw));
    CHECK(raw.find(inputText)!=std::string::npos);
    CHECK(updateConfig(temp,raw,[](auto& v){v.controls.profiles["default_keyboard"].buttons[0]=drakengard::Binding{drakengard::ControlKey::Z};return true;},&raw));
    CHECK(raw.find("version=2")==std::string::npos&&raw.find("custom_binding=YES")==std::string::npos);
    auto active=resolveSafeActiveCard(temp,"saves/custom.ps2");
    CHECK(active&&*active==std::filesystem::weakly_canonical(temp/"saves"/"custom.ps2"));
    std::filesystem::create_directories(temp/"saves"/"backups");
    active=resolveSafeActiveCard(temp,"saves/backups/card.ps2");
    CHECK(active&&*active==std::filesystem::weakly_canonical(temp/"saves"/"Slot1.ps2"));
    active=resolveSafeActiveCard(temp,(temp/"saves"/"backups"/"absolute.ps2").string());
    CHECK(active&&*active==std::filesystem::weakly_canonical(temp/"saves"/"Slot1.ps2"));
#ifndef _WIN32
    std::filesystem::create_symlink(temp/"saves"/"custom.ps2",temp/"saves"/"backups"/"linked.ps2");
    active=resolveSafeActiveCard(temp,"saves/backups/linked.ps2");
    CHECK(active&&*active==std::filesystem::weakly_canonical(temp/"saves"/"Slot1.ps2"));
#endif
    active=resolveSafeActiveCard(temp,"saves/Slot1.ps2");
    CHECK(active&&*active==std::filesystem::weakly_canonical(temp/"saves"/"Slot1.ps2"));
    {std::ofstream f(temp/"config"/"Drakengard.ini",std::ios::trunc);f<<"invalid\n";}
    std::string bad="";CHECK(!loadConfig(temp,&c));CHECK(ensureConfig(temp)); // existing malformed file is untouched
    {std::ifstream f(temp/"config"/"Drakengard.ini");std::stringstream bytes;bytes<<f.rdbuf();CHECK(bytes.str()=="invalid\n");}
    std::filesystem::remove(temp/"config"/"Drakengard.ini");
    {std::ofstream f(temp/"Drakengard.ini");f<<"boot.elf\niso.iso\nplan.bin\nlegacy-extra\n";}
    {std::ofstream f(temp/"config"/"controls.ini");f<<"[controls]\nversion=1\nactive=custom\n[profile.custom]\ndevice=keyboard\ncross.key=Q\ncross.pad=SOUTH\n";}
    {std::ofstream f(temp/"config"/"launcher.ini");f<<"[window]\nwidth=1111\nheight=777\n[audio]\nlastVolume=22\n[saves]\nactiveCard=saves/custom.ps2\n";}
    {std::ofstream f(temp/"volume.txt");f<<"44 junk\n";}{std::ofstream f(temp/"gs-live-scale.txt");f<<"3\n4\n";}
    CHECK(ensureConfig(temp));CHECK(loadConfig(temp,&c));
    CHECK(c.firmware.bootElf=="boot.elf"&&c.controls.activeProfile().buttons[14]==drakengard::Binding{drakengard::ControlKey::Q});
    CHECK(c.controls.active == "custom_keyboard" &&
          c.controls.activeKeyboard == "custom_keyboard" &&
          c.controls.activeGamepad == "custom_gamepad");
    CHECK(c.controls.activeKeyboardProfile().buttons[14]==drakengard::Binding{drakengard::ControlKey::Q});
    CHECK(c.controls.activeGamepadProfile().buttons[14]==drakengard::Binding{drakengard::PadToken::SOUTH});
    CHECK(c.volume==5&&c.lastVolume==22&&c.liveScale==1&&c.windowWidth==1111&&c.activeCard=="saves/custom.ps2");
    CHECK(std::filesystem::exists(temp/"config"/"controls.ini")&&std::filesystem::exists(temp/"volume.txt"));
    CHECK(loadConfig(temp,&c,&raw));
    CHECK(updateConfig(temp,raw,[](auto& v){
        auto& gp=v.controls.profiles["default_gamepad"];
        gp=drakengard::ControlSettings::defaultProfile("gamepad0");
        gp.buttons[13]=drakengard::Binding{drakengard::PadToken::NORTH};
        gp.buttons[14]=drakengard::Binding{drakengard::PadToken::EAST};
        return true;
    },&raw));
    CHECK(loadConfig(temp,&c));
    CHECK(c.controls.profiles.at("default_gamepad").device=="gamepad0");
    CHECK(c.controls.profiles.at("default_gamepad").buttons[13]==drakengard::Binding{drakengard::PadToken::NORTH});
    CHECK(c.controls.profiles.at("default_gamepad").buttons[14]==drakengard::Binding{drakengard::PadToken::EAST});
    {
        using namespace drakengard;
        const auto& catalog = actionCatalog();
        CHECK(catalog.size() == 45);
        const auto settingsDefaults = ControlSettings::defaults();
        CHECK(settingsDefaults.active == "default_keyboard");
        CHECK(settingsDefaults.profiles.contains("default_keyboard") && settingsDefaults.profiles.contains("default_gamepad"));
        const auto& keyboardDefaults = settingsDefaults.profiles.at("default_keyboard");
        const auto& gamepadDefaults = settingsDefaults.profiles.at("default_gamepad");
        CHECK(keyboardDefaults.device == "keyboard" && gamepadDefaults.device == "gamepad0");
        constexpr std::array<PadToken, 16> slotTokens{
            PadToken::SELECT, PadToken::L3, PadToken::R3, PadToken::START,
            PadToken::DPAD_UP, PadToken::DPAD_RIGHT, PadToken::DPAD_DOWN, PadToken::DPAD_LEFT,
            PadToken::L2, PadToken::R2, PadToken::L1, PadToken::R1,
            PadToken::NORTH, PadToken::EAST, PadToken::SOUTH, PadToken::WEST};
        for (std::size_t i = 0; i < slotTokens.size(); ++i)
            CHECK(gamepadDefaults.buttons[i] == Binding{slotTokens[i]});
        for (const auto& descriptor : catalog) {
            CHECK(!descriptor.context.empty() && !descriptor.contextLabel.empty());
            CHECK(!descriptor.id.empty() && !descriptor.label.empty());
            bool found = false;
            for (std::size_t i = 0; i < slotTokens.size(); ++i) {
                if (slotTokens[i] != descriptor.output) continue;
                found = true;
                CHECK(descriptor.defaultBinding("keyboard") == keyboardDefaults.buttons[i]);
                CHECK(descriptor.defaultBinding("gamepad0") == gamepadDefaults.buttons[i]);
                CHECK(descriptor.defaultKey == bindingKey(descriptor.defaultBinding("keyboard")));
                CHECK(descriptor.defaultPad == bindingPad(descriptor.defaultBinding("gamepad0")));
            }
            CHECK(found);
        }

        const auto defaults = ActionBindings::defaults();
        CHECK(defaults.version == 2 && defaults.profile == "default_keyboard" && defaults.device == "keyboard");
        CHECK(defaults.validate().empty() && defaults.findConflicts().empty());
        const auto gamepadBindings = ActionBindings::defaults("default_gamepad", "gamepad0");
        CHECK(gamepadBindings.device == "gamepad0" && gamepadBindings.profile == "default_gamepad");
        CHECK(gamepadBindings.validate().empty() && gamepadBindings.findConflicts().empty());
        for (const auto& descriptor : catalog) {
            CHECK(defaults.binding(descriptor.context, descriptor.id) == descriptor.defaultBinding("keyboard"));
            CHECK(gamepadBindings.binding(descriptor.context, descriptor.id) == descriptor.defaultBinding("gamepad0"));
        }
        auto keyboardProfile = ControlSettings::defaultProfile("keyboard");
        keyboardProfile.buttons[14] = Binding{ControlKey::G};
        const auto keyboardFromProfile = ActionBindings::fromProfile("custom_profile", keyboardProfile);
        CHECK(keyboardFromProfile.version == 2 && keyboardFromProfile.profile == "custom_profile");
        CHECK(keyboardFromProfile.device == "keyboard");
        CHECK(keyboardFromProfile.binding("Menu", "menu_confirm") == Binding{ControlKey::G});
        CHECK(keyboardFromProfile.binding("Ground", "ground_jump_talk") == Binding{ControlKey::G});
        CHECK(keyboardFromProfile.binding("Menu", "menu_back") == catalog[1].defaultBinding("keyboard"));
        CHECK(keyboardFromProfile.validate().empty() && keyboardFromProfile.findConflicts().empty());
        keyboardProfile.buttons[14] = Binding{ControlKey::F11};
        const auto reservedProfile = ActionBindings::fromProfile("reserved_profile", keyboardProfile);
        CHECK(reservedProfile.binding("Menu", "menu_confirm") == Binding{ControlKey::None});
        auto gamepadProfile = ControlSettings::defaultProfile("gamepad7");
        gamepadProfile.buttons[15] = Binding{PadToken::None};
        const auto gamepadFromProfile = ActionBindings::fromProfile("custom_gamepad", gamepadProfile);
        CHECK(gamepadFromProfile.version == 2 && gamepadFromProfile.profile == "custom_gamepad");
        CHECK(gamepadFromProfile.device == "gamepad7");
        CHECK(gamepadFromProfile.binding("Ground", "ground_attack") == Binding{PadToken::None});
        CHECK(gamepadFromProfile.binding("Strafe", "strafe_fire") == Binding{PadToken::None});
        CHECK(gamepadFromProfile.binding("Menu", "menu_confirm") == catalog[0].defaultBinding("gamepad7"));
        CHECK(gamepadFromProfile.validate().empty() && gamepadFromProfile.findConflicts().empty());
        const auto readTemplate = [&](const char* name) {
            std::ifstream templateFile(std::filesystem::path(DRAKENGARD_SOURCE_DIR) / "config" / name, std::ios::binary);
            CHECK(templateFile);
            std::ostringstream templateBytes;
            templateBytes << templateFile.rdbuf();
            return templateBytes.str();
        };
        const auto keyboardTemplate = readTemplate("Bindings.default_keyboard.ini");
        const auto gamepadTemplate = readTemplate("Bindings.default_gamepad.ini");
        CHECK(keyboardTemplate == defaults.serialize());
        CHECK(gamepadTemplate == gamepadBindings.serialize());
        CHECK(keyboardTemplate.find(".key=") == std::string::npos && keyboardTemplate.find(".pad=") == std::string::npos);
        CHECK(gamepadTemplate.find(".key=") == std::string::npos && gamepadTemplate.find(".pad=") == std::string::npos);
        CHECK(keyboardTemplate.find("device=keyboard") != std::string::npos);
        CHECK(gamepadTemplate.find("device=gamepad0") != std::string::npos);

        std::string error = "sentinel";
        auto parsed = ActionBindings::parse(keyboardTemplate, "default_keyboard", "keyboard", &error);
        CHECK(error.empty());
        CHECK(parsed.validate().empty() && parsed.findConflicts().empty());
        CHECK(parsed.serialize() == keyboardTemplate);
        auto parsedGamepad = ActionBindings::parse(gamepadTemplate, "default_gamepad", "gamepad0", &error);
        CHECK(error.empty() && parsedGamepad.device == "gamepad0");
        CHECK(parsedGamepad.validate().empty() && parsedGamepad.findConflicts().empty());
        CHECK(parsedGamepad.serialize() == gamepadTemplate);
        auto legacyReserved = keyboardTemplate;
        const auto confirmLine = legacyReserved.find("menu_confirm=X");
        CHECK(confirmLine != std::string::npos);
        legacyReserved.replace(confirmLine, std::string("menu_confirm=X").size(), "menu_confirm=F8");
        const auto backLine = legacyReserved.find("menu_up=Up");
        CHECK(backLine != std::string::npos);
        legacyReserved.replace(backLine, std::string("menu_up=Up").size(), "menu_up=F12");
        auto parsedReserved = ActionBindings::parse(legacyReserved, "default_keyboard", "keyboard", &error);
        CHECK(error.empty());
        CHECK(parsedReserved.binding("Menu", "menu_confirm") == Binding{ControlKey::None});
        CHECK(parsedReserved.binding("Menu", "menu_up") == Binding{ControlKey::F12});
        auto reservedCollision = keyboardTemplate;
        const auto reservedMenuUp = reservedCollision.find("menu_up=Up");
        CHECK(reservedMenuUp != std::string::npos);
        reservedCollision.replace(reservedMenuUp, std::string("menu_up=Up").size(), "menu_up=F8");
        const auto menuDown = reservedCollision.find("menu_down=Down");
        CHECK(menuDown != std::string::npos);
        reservedCollision.replace(menuDown, std::string("menu_down=Down").size(), "menu_down=Up");
        auto parsedCollision = ActionBindings::parse(reservedCollision, "default_keyboard", "keyboard", &error);
        CHECK(error.empty());
        CHECK(parsedCollision.binding("Menu", "menu_up") == Binding{ControlKey::None});
        CHECK(parsedCollision.binding("Menu", "menu_down") == Binding{ControlKey::Up});
        CHECK(parsedCollision.validate().empty() && parsedCollision.findConflicts().empty());
        for (const auto key : {ControlKey::F8, ControlKey::F9, ControlKey::F10, ControlKey::F11})
            CHECK(!parsedReserved.setBinding("Menu", "menu_confirm", Binding{key}));
        CHECK(parsedReserved.setBinding("Menu", "menu_confirm", Binding{ControlKey::F12}));
        auto padSet = ActionBindings::defaults("default_gamepad", "gamepad0");
        CHECK(padSet.setBinding("Menu", "menu_confirm", Binding{PadToken::EAST}));

        auto annotated = keyboardTemplate;
        annotated = "; keep header\n" + annotated;
        annotated += "\n[Unknown]\nkeep=value\n; keep trailer\n";
        auto annotatedParsed = ActionBindings::parse(annotated, "default_keyboard", "keyboard", &error);
        CHECK(error.empty() && annotatedParsed.validate().empty());
        const auto annotatedOut = annotatedParsed.serialize();
        CHECK(annotatedOut.find("; keep header") != std::string::npos);
        CHECK(annotatedOut.find("[Unknown]") != std::string::npos);
        CHECK(annotatedOut.find("keep=value") != std::string::npos);
        CHECK(annotatedOut.find("; keep trailer") != std::string::npos);

        auto aliased = ActionBindings::defaults();
        const Binding rebound{ControlKey::G};
        CHECK(aliased.setBinding("Menu", "menu_confirm", rebound));
        CHECK(aliased.binding("Menu", "menu_confirm") == rebound);
        CHECK(aliased.binding("Ground", "ground_jump_talk") == rebound);
        CHECK(aliased.binding("Strafe", "strafe_accelerate_turn") == rebound);
        CHECK(aliased.binding("Aerial", "aerial_accelerate_turn") == rebound);
        CHECK(aliased.binding("Cutscene", "cutscene_skip") == rebound);
        CHECK(aliased.binding("Pause", "pause_resume") == rebound);
        CHECK(aliased.validate().empty() && aliased.findConflicts().empty());
        CHECK(!aliased.setBinding("Menu", "missing_action", rebound));
        CHECK(aliased.binding("Menu", "missing_action") == Binding{});
        CHECK(aliased.binding("Missing", "menu_confirm") == Binding{});

        auto duplicateKey = ActionBindings::defaults();
        CHECK(duplicateKey.setBinding("Menu", "menu_confirm", Binding{ControlKey::Z}));
        CHECK(duplicateKey.validate().empty());
        const auto keyConflicts = duplicateKey.findConflicts();
        CHECK(!keyConflicts.empty());
        bool foundDuplicateKey = false;
        for (const auto& conflict : keyConflicts)
            if (conflict.find("Duplicate keyboard binding Z") != std::string::npos) foundDuplicateKey = true;
        CHECK(foundDuplicateKey);

        auto duplicatePad = ActionBindings::defaults("default_gamepad", "gamepad0");
        CHECK(duplicatePad.setBinding("Menu", "menu_confirm", Binding{PadToken::L1}));
        CHECK(duplicatePad.validate().empty());
        const auto padConflicts = duplicatePad.findConflicts();
        CHECK(!padConflicts.empty());
        bool foundDuplicatePad = false;
        for (const auto& conflict : padConflicts)
            if (conflict.find("Duplicate pad binding L1") != std::string::npos) foundDuplicatePad = true;
        CHECK(foundDuplicatePad);

        auto mismatchText = keyboardTemplate;
        const auto confirmKey = mismatchText.find("menu_back=V");
        CHECK(confirmKey != std::string::npos);
        mismatchText.replace(confirmKey, std::string("menu_back=V").size(), "menu_back=Y");
        error.clear();
        auto mismatchParsed = ActionBindings::parse(mismatchText, "default_keyboard", "keyboard", &error);
        CHECK(!error.empty() && error.find("alias") != std::string::npos);
        CHECK(mismatchParsed.validate().empty()); // parse failure returned safe defaults
        auto mismatchPadText = gamepadTemplate;
        const auto talkPad = mismatchPadText.find("ground_jump_talk=SOUTH");
        CHECK(talkPad != std::string::npos);
        mismatchPadText.replace(talkPad, std::string("ground_jump_talk=SOUTH").size(), "ground_jump_talk=EAST");
        error.clear();
        ActionBindings::parse(mismatchPadText, "default_gamepad", "gamepad0", &error);
        CHECK(!error.empty() && error.find("alias") != std::string::npos);

        error.clear();
        ActionBindings::parse(keyboardTemplate, "other", "keyboard", &error);
        CHECK(!error.empty() && error.find("expected profile") != std::string::npos);
        error.clear();
        ActionBindings::parse(keyboardTemplate, "default_keyboard", "gamepad0", &error);
        CHECK(!error.empty() && error.find("expected device") != std::string::npos);
        auto badVersion = keyboardTemplate;
        badVersion.replace(badVersion.find("version=2"), 9, "version=1");
        error.clear();
        ActionBindings::parse(badVersion, "default_keyboard", "keyboard", &error);
        CHECK(!error.empty());
        auto badProfile = keyboardTemplate;
        badProfile.replace(badProfile.find("profile=default_keyboard"), std::string("profile=default_keyboard").size(), "profile=bad name");
        error.clear();
        ActionBindings::parse(badProfile, "default_keyboard", "keyboard", &error);
        CHECK(!error.empty());
        auto missingProfile = keyboardTemplate;
        const auto profileLine = missingProfile.find("profile=default_keyboard\n");
        CHECK(profileLine != std::string::npos);
        missingProfile.erase(profileLine, std::string("profile=default_keyboard\n").size());
        error.clear();
        ActionBindings::parse(missingProfile, "default_keyboard", "keyboard", &error);
        CHECK(!error.empty() && error.find("profile") != std::string::npos);
        auto badDevice = keyboardTemplate;
        badDevice.replace(badDevice.find("device=keyboard"), 15, "device=gamepad01");
        error.clear();
        ActionBindings::parse(badDevice, "default_keyboard", "keyboard", &error);
        CHECK(!error.empty());
        auto badKey = keyboardTemplate;
        badKey.replace(badKey.find("menu_confirm=X"), 14, "menu_confirm=Nope");
        error.clear();
        ActionBindings::parse(badKey, "default_keyboard", "keyboard", &error);
        CHECK(!error.empty());
        auto badPad = gamepadTemplate;
        badPad.replace(badPad.find("menu_confirm=SOUTH"), std::string("menu_confirm=SOUTH").size(), "menu_confirm=LX-");
        error.clear();
        ActionBindings::parse(badPad, "default_gamepad", "gamepad0", &error);
        CHECK(!error.empty());
        auto badIni = ActionBindings::parse("[Bindings\nversion=2\n", "default_keyboard", "keyboard", &error);
        CHECK(!error.empty() && badIni.profile == "default_keyboard");

        auto invalidBindings = ActionBindings::defaults();
        invalidBindings.bindings["Menu"]["unknown_action"] = rebound;
        CHECK(!invalidBindings.validate().empty());
        invalidBindings = ActionBindings::defaults();
        invalidBindings.bindings["Menu"]["menu_confirm"] = Binding{PadToken::SOUTH};
        CHECK(!invalidBindings.validate().empty());
        invalidBindings = ActionBindings::defaults("default_gamepad", "gamepad0");
        invalidBindings.bindings["Menu"]["menu_confirm"] = Binding{ControlKey::X};
        CHECK(!invalidBindings.validate().empty());
        invalidBindings = ActionBindings::defaults();
        invalidBindings.bindings["Menu"]["menu_confirm"] = Binding{static_cast<ControlKey>(999)};
        CHECK(!invalidBindings.validate().empty());
        invalidBindings = ActionBindings::defaults();
        invalidBindings.version = 1;
        CHECK(!invalidBindings.validate().empty());
        invalidBindings = ActionBindings::defaults();
        invalidBindings.profile = "bad name";
        CHECK(!invalidBindings.validate().empty());
        invalidBindings = ActionBindings::defaults();
        invalidBindings.device = "mouse";
        CHECK(!invalidBindings.validate().empty());

        CHECK(validInputDevice("keyboard") && validInputDevice("gamepad0") && validInputDevice("gamepad12"));
        for (const std::string bad : {"", "gamepad", "gamepad00", "gamepad-1", "gamepadx"})
            CHECK(!validInputDevice(bad));
        const std::array<std::string, 4> validProfiles{"default_keyboard", "Profile_1-2", "pad7", std::string(32, 'a')};
        for (const auto& valid : validProfiles) CHECK(validControlProfileName(valid));
        const std::array<std::string, 5> invalidProfiles{"", "bad name", "../x", "a/b", std::string(33, 'a')};
        for (const auto& invalid : invalidProfiles) CHECK(!validControlProfileName(invalid));
        CHECK(actionBindingsPath(temp, "default_keyboard") == temp / "Bindings.default_keyboard.ini");
        CHECK(actionBindingsPath(temp, "bad name").empty());
        CHECK(actionBindingsPath(temp, "../escape").empty());

        const auto profileSource = ControlSettings::defaults().activeProfile();
        auto custom = profileSource;
        custom.device = "keyboard";
        custom.axes[0].deadzone = 0.37;
        custom.axes[0].sensitivity = 1.75;
        custom.axes[0].invert = true;
        custom.directions[0][0] = Binding{ControlKey::N};
        const auto appliedDefaults = applyActionBindings(custom, ActionBindings::defaults());
        CHECK(appliedDefaults.device == "keyboard");
        CHECK(appliedDefaults.axes == custom.axes);
        CHECK(appliedDefaults.directions == custom.directions);
        for (std::size_t i = 0; i < slotTokens.size(); ++i)
            CHECK((appliedDefaults.buttons[i] == keyboardDefaults.buttons[i]));
        const auto appliedChanged = applyActionBindings(custom, aliased);
        CHECK(appliedChanged.device == "keyboard");
        CHECK(appliedChanged.axes == custom.axes);
        CHECK(appliedChanged.directions == custom.directions);
        bool foundRebound = false;
        for (std::size_t i = 0; i < slotTokens.size(); ++i) {
            if (slotTokens[i] == PadToken::SOUTH) {
                foundRebound = true;
                CHECK(appliedChanged.buttons[i] == Binding{ControlKey::G});
            } else {
                CHECK(appliedChanged.buttons[i] == appliedDefaults.buttons[i]);
            }
        }
        CHECK(foundRebound);
        const auto shippedDefaults = ActionBindings::defaults("default_keyboard", "keyboard");
        CHECK(shippedDefaults.isDefault());
        auto modifiedBindings = shippedDefaults;
        CHECK(modifiedBindings.setBinding("Menu", "menu_confirm", Binding{ControlKey::Q}));
        const auto migrated = ControlSettings::parse(
            "[profile.default]\ndevice=keyboard\ncross.key=Q\n");
        CHECK(applyActionBindings(migrated.activeKeyboardProfile(), shippedDefaults).buttons[14] ==
              Binding{ControlKey::Q});
        CHECK(!modifiedBindings.isDefault());
        CHECK(applyActionBindings(custom, modifiedBindings).buttons[14] == Binding{ControlKey::Q});
        auto customGamepad = ControlSettings::defaultProfile("gamepad12");
        customGamepad.axes[1].invert = true;
        const auto appliedGamepad = applyActionBindings(customGamepad, ActionBindings::defaults("pad7", "gamepad12"));
        CHECK(appliedGamepad.device == "gamepad12");
        CHECK(appliedGamepad.axes == customGamepad.axes);
        for (std::size_t i = 0; i < slotTokens.size(); ++i)
            CHECK((appliedGamepad.buttons[i] == gamepadDefaults.buttons[i]));
        CHECK(applyActionBindings(custom, ActionBindings::defaults("default_gamepad", "gamepad0")) == custom);

        const auto bindingsDir = temp / "bindings";
        const auto bindingsPath = bindingsDir / "Bindings.default_keyboard.ini";
        ActionBindings untouched = ActionBindings::defaults("kept");
        error.clear();
        CHECK(!untouched.loadFile(bindingsPath, "default_keyboard", "keyboard", &error));
        CHECK(!error.empty() && untouched.profile == "kept");
        auto saved = ActionBindings::defaults();
        CHECK(saved.setBinding("Menu", "menu_confirm", rebound));
        error.clear();
        CHECK(saved.saveFile(bindingsPath, &error));
        CHECK(error.empty() && std::filesystem::is_regular_file(bindingsPath));
        CHECK(std::filesystem::is_regular_file(bindingsDir / "Bindings.default_keyboard.ini.lock"));
        ActionBindings loaded;
        error.clear();
        CHECK(loaded.loadFile(bindingsPath, "default_keyboard", "keyboard", &error));
        CHECK(error.empty() && loaded.binding("Menu", "menu_confirm") == rebound);
        CHECK(loaded.serialize() == saved.serialize());
        { std::ofstream legacyFile(bindingsPath, std::ios::binary | std::ios::trunc); legacyFile << legacyReserved; }
        error.clear();
        CHECK(loaded.loadFile(bindingsPath, "default_keyboard", "keyboard", &error));
        CHECK(error.empty());
        CHECK(loaded.binding("Menu", "menu_confirm") == Binding{ControlKey::None});
        CHECK(loaded.binding("Menu", "menu_up") == Binding{ControlKey::F12});
        { std::ofstream collisionFile(bindingsPath, std::ios::binary | std::ios::trunc); collisionFile << reservedCollision; }
        error.clear();
        CHECK(loaded.loadFile(bindingsPath, "default_keyboard", "keyboard", &error));
        CHECK(error.empty());
        CHECK(loaded.binding("Menu", "menu_up") == Binding{ControlKey::None});
        CHECK(loaded.binding("Menu", "menu_down") == Binding{ControlKey::Up});
        CHECK(loaded.validate().empty() && loaded.findConflicts().empty());
        error.clear();
        CHECK(!loaded.loadFile(bindingsPath, "other", "keyboard", &error));
        CHECK(!error.empty());
        error.clear();
        CHECK(!loaded.loadFile(bindingsPath, "default_keyboard", "gamepad0", &error));
        CHECK(!error.empty());
        CHECK(!duplicateKey.saveFile(bindingsDir / "conflict.ini", &error));
        CHECK(!error.empty() && !std::filesystem::exists(bindingsDir / "conflict.ini"));
        auto symlinkTarget = temp / "bindings-victim.ini";
        { std::ofstream f(symlinkTarget); f << "victim\n"; }
#ifndef _WIN32
        const auto symlinkPath = bindingsDir / "Bindings.linked.ini";
        std::filesystem::create_symlink(symlinkTarget, symlinkPath);
        error.clear();
        CHECK(!saved.loadFile(symlinkPath, "default_keyboard", "keyboard", &error));
        CHECK(!error.empty() && error.find("symlink") != std::string::npos);
        error.clear();
        CHECK(!saved.saveFile(symlinkPath, &error));
        CHECK(!error.empty() && error.find("symlink") != std::string::npos);
        std::ifstream victimFile(symlinkTarget);
        std::string victimText;
        std::getline(victimFile, victimText);
        CHECK(victimText == "victim" && std::filesystem::is_symlink(symlinkPath));
        const auto linkedDir = temp / "bindings-link-dir";
        std::filesystem::create_symlink(bindingsDir, linkedDir);
        error.clear();
        CHECK(!saved.saveFile(linkedDir / "Bindings.x.ini", &error));
        CHECK(!error.empty());
        const auto lockVictim = temp / "lock-victim";
        { std::ofstream f(lockVictim); f << "lock-victim\n"; }
        const auto lockBindings = bindingsDir / "Bindings.locktest.ini";
        const auto lockLink = bindingsDir / "Bindings.locktest.ini.lock";
        std::filesystem::create_symlink(lockVictim, lockLink);
        error.clear();
        CHECK(!saved.saveFile(lockBindings, &error));
        CHECK(!error.empty() && error.find("symlink") != std::string::npos);
        {
            std::ifstream victimLock(lockVictim);
            std::string victimLockText;
            std::getline(victimLock, victimLockText);
            CHECK(victimLockText == "lock-victim");
        }
        CHECK(std::filesystem::is_symlink(lockLink));
        CHECK(!std::filesystem::exists(lockBindings));
#endif
        CHECK(saved.saveFile(temp / "nested" / "Bindings.nested.ini", &error));
        CHECK(std::filesystem::is_regular_file(temp / "nested" / "Bindings.nested.ini"));
    }
    std::filesystem::remove_all(temp,ec);
}
