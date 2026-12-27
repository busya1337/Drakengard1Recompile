#include "DrakengardConfig.h"
#include "ConfigManager.h"
#include "IniFile.h"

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
    CHECK(c.aspect=="16:9"&&validAspect("16:9")&&validAspect("4:3")&&!validAspect("16:10"));
    CHECK(c.gpuScale==1&&validGpuScale(1)&&validGpuScale(2)&&!validGpuScale(0)&&!validGpuScale(3));
    auto oldGpuScale=std::string(defaultTemplateText());
    const auto gpuScaleAt=oldGpuScale.find("gpu_scale=1\n");
    CHECK(gpuScaleAt!=std::string::npos);
    oldGpuScale.erase(gpuScaleAt,std::string("gpu_scale=1\n").size());
    CHECK(parseText(oldGpuScale,&c)&&c.gpuScale==1);
    auto invalidGpuScale=std::string(defaultTemplateText());
    invalidGpuScale.replace(invalidGpuScale.find("gpu_scale=1"),std::string("gpu_scale=1").size(),"gpu_scale=3");
    CHECK(parseText(invalidGpuScale,&c)&&c.gpuScale==1);
    CHECK(c.gameWidth==0&&c.gameHeight==0&&validGameWindowSize(0,0));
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
    CHECK(parseText(oldTemplate,&c)&&c.activeSlot==1);
    auto oneWindowKey=std::string(defaultTemplateText());
    oneWindowKey.erase(oneWindowKey.find("game_height=0\n"),std::string("game_height=0\n").size());
    CHECK(parseText(oneWindowKey,&c)&&c.gameWidth==0&&c.gameHeight==0);
    auto oldGraphics=std::string(defaultTemplateText());
    const auto graphicsAt=oldGraphics.find("game_width=0\n");
    CHECK(graphicsAt!=std::string::npos);
    oldGraphics.erase(graphicsAt,std::string("game_width=0\ngame_height=0\n").size());
    CHECK(parseText(oldGraphics,&c)&&c.gameWidth==0&&c.gameHeight==0);
    auto oldAspect=std::string(defaultTemplateText());
    const auto aspectAt=oldAspect.find("aspect=16:9\n");
    CHECK(aspectAt!=std::string::npos);
    oldAspect.erase(aspectAt,std::string("aspect=16:9\n").size());
    CHECK(parseText(oldAspect,&c)&&c.aspect=="16:9");
    auto aspect43=std::string(defaultTemplateText());
    aspect43.replace(aspect43.find("aspect=16:9"),std::string("aspect=16:9").size(),"aspect=4:3");
    CHECK(parseText(aspect43,&c)&&c.aspect=="4:3");
    aspect43.replace(aspect43.find("aspect=4:3"),std::string("aspect=4:3").size(),"aspect=16:10");
    CHECK(parseText(aspect43,&c)&&c.aspect=="16:9");
    for (const auto& pair : {"1280,720", "16384,16384"}) {
        auto text=std::string(defaultTemplateText());
        const auto at=text.find("game_width=0");
        text.replace(at,std::string("game_width=0\ngame_height=0").size(),
                     "game_width="+std::string(pair).substr(0,std::string(pair).find(','))+
                     "\ngame_height="+std::string(pair).substr(std::string(pair).find(',')+1));
        CHECK(parseText(text,&c));
        CHECK(c.gameWidth==std::stoi(std::string(pair).substr(0,std::string(pair).find(',')))&&
              c.gameHeight==std::stoi(std::string(pair).substr(std::string(pair).find(',')+1)));
    }
    for (const auto& pair : {"1280,0", "-1,720", "garbage,720", "16385,720", "2147483648,720"}) {
        auto text=std::string(defaultTemplateText());
        const auto at=text.find("game_width=0");
        text.replace(at,std::string("game_width=0\ngame_height=0").size(),
                     "game_width="+std::string(pair).substr(0,std::string(pair).find(','))+
                     "\ngame_height="+std::string(pair).substr(std::string(pair).find(',')+1));
        CHECK(parseText(text,&c)&&c.gameWidth==0&&c.gameHeight==0);
    }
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
    CHECK(c.aspect=="16:9"&&raw.find("aspect=16:9")!=std::string::npos);
    {
        std::ofstream f(temp/"config"/"Drakengard.ini",std::ios::binary|std::ios::trunc);
        f<<raw.substr(0,raw.find("aspect=16:9\n"))<<"; keep on ensure\n"
          <<raw.substr(raw.find("aspect=16:9\n")+std::string("aspect=16:9\n").size());
    }
    {std::ifstream f(temp/"config"/"Drakengard.ini",std::ios::binary);std::stringstream bytes;bytes<<f.rdbuf();raw=bytes.str();}
    CHECK(ensureConfig(temp));
    std::string afterEnsure;
    CHECK(loadConfig(temp,&c,&afterEnsure)&&c.aspect=="16:9"&&afterEnsure==raw&&
          afterEnsure.find("; keep on ensure")!=std::string::npos);
    raw=afterEnsure;
    {
        ConfigManager manager;
        const auto managerDir=temp/"manager";
        std::filesystem::path missing=managerDir/"missing";
        CHECK(manager.load(missing,false));CHECK(!manager.loaded());
        int notifications=0;manager.addListener([&](const auto&){++notifications;});
        CHECK(manager.updateMouse(Mouse{.125f,true,false,.2f}));
        CHECK(manager.snapshot().mouse.sensitivity==.125f&&notifications==1);
        CHECK(!manager.update([](auto& value){value.gameWidth=1280;return true;}));
        CHECK(!manager.update([](auto& value){value.aspect="invalid";return true;}));
        CHECK(!manager.update([](auto& value){value.gpuScale=3;return true;}));
        CHECK(!std::filesystem::exists(missing/"config"/"Drakengard.ini"));
        ConfigManager created;
        CHECK(created.load(missing,true));CHECK(created.loaded());
        CHECK(std::filesystem::is_regular_file(missing/"config"/"Drakengard.ini"));
        CHECK(manager.load(managerDir,true));CHECK(manager.loaded());
        CHECK(manager.updateMouse(Mouse{.25f,false,true,.3f}));
        DrakengardConfig reloaded;CHECK(loadConfig(managerDir,&reloaded));
        CHECK(reloaded.mouse.sensitivity==.25f&&reloaded.mouse.invertY);
        CHECK(!manager.updateMouse(Mouse{2.f,false,false,.1f}));
        CHECK(manager.snapshot().mouse.sensitivity==.25f);
        auto invalidControls=manager.snapshot().controls;
        invalidControls.profiles.at(invalidControls.active).buttons[0].key=static_cast<drakengard::ControlKey>(999);
        CHECK(!manager.updateControls(invalidControls));
        CHECK(manager.snapshot().controls.validate().empty());
        CHECK(notifications==2);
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
    CHECK(updateConfig(temp,raw,[](auto& v){v.volume=33;v.activeSlot=3;return true;},&raw));
    CHECK(updateConfig(temp,raw,[](auto& v){v.gpuScale=2;return true;},&raw));
    CHECK(raw.find("gpu_scale=2")!=std::string::npos);
    CHECK(!updateConfig(temp,raw,[](auto& v){v.gpuScale=3;return true;}));
    CHECK(updateConfig(temp,raw,[](auto& v){v.gpuScale=1;return true;},&raw));
    CHECK(updateConfig(temp,raw,[](auto& v){v.gameWidth=1280;v.gameHeight=720;return true;},&raw));
    CHECK(!updateConfig(temp,raw,[](auto& v){v.gameWidth=0;v.gameHeight=720;return true;}));
    CHECK(!updateConfig(temp,raw,[](auto& v){v.aspect="16:10";return true;}));
    CHECK(updateConfig(temp,raw,[](auto& v){v.aspect="4:3";return true;},&raw));
    CHECK(raw.find("game_width=1280")!=std::string::npos&&raw.find("game_height=720")!=std::string::npos);
    CHECK(loadConfig(temp,&c,&raw)&&c.gameWidth==1280&&c.gameHeight==720&&c.aspect=="4:3");
    CHECK(!updateConfig(temp,raw,[](auto& v){v.gameWidth=16385;v.gameHeight=720;return true;}));
    CHECK(raw.find("game_width=1280")!=std::string::npos&&raw.find("game_height=720")!=std::string::npos);
    CHECK(loadConfig(temp,&c,&raw)&&c.gameWidth==1280&&c.gameHeight==720);
    CHECK(!updateConfig(temp,{},[](auto& v){v.activeSlot=0;return true;}));
    CHECK(!updateConfig(temp,{},[](auto& v){v.activeSlot=-1;return true;}));
    CHECK(loadConfig(temp,&c,&raw));CHECK(c.volume==33&&c.activeSlot==3);
    CHECK(updateConfig(temp,raw,[](auto& v){v.volume=33;v.mouse.sensitivity=0.125f;v.mouse.invertY=true;v.debug.testMenu=true;return true;}));
    CHECK(!updateConfig(temp,raw,[](auto&){return true;}));
    CHECK(loadConfig(temp,&c));CHECK(c.volume==33&&c.mouse.sensitivity==0.125f&&c.mouse.invertY&&c.debug.testMenu);
    CHECK(loadConfig(temp,&c,&raw));
    CHECK(updateConfig(temp,raw,[](auto& v){v.mouse.sensitivity=0.0001f;v.mouse.centerRate=1.0f;return true;},&raw));
    CHECK(loadConfig(temp,&c)&&c.mouse.sensitivity==0.0001f&&c.mouse.centerRate==1.0f);
    {std::ofstream f(temp/"config"/"Drakengard.ini",std::ios::binary|std::ios::app);f<<"\n[Unknown]\nx=kept\n; user comment\n[Debug]\ncustom_flag=kept\n; debug comment\n";}
    CHECK(loadConfig(temp,&c,&raw));
    CHECK(updateConfig(temp,raw,[](auto& v){v.volume=34;return true;}));
    CHECK(loadConfig(temp,&c,&raw)&&c.volume==34&&raw.find("; user comment")!=std::string::npos&&raw.find("x=kept")!=std::string::npos&&raw.find("custom_flag=kept")!=std::string::npos&&raw.find("; debug comment")!=std::string::npos);
    const std::string inputText="[Input]\nversion=2\nactive=custom\n; preserve input\n[Input.profile.custom]\ndevice=9\ncustom_binding=YES\n";
    {std::ofstream f(temp/"config"/"Drakengard.ini",std::ios::binary|std::ios::trunc);f<<raw<<inputText;}
    CHECK(loadConfig(temp,&c,&raw));
    CHECK(updateConfig(temp,raw,[](auto& v){v.volume=35;return true;},&raw));
    CHECK(raw.find(inputText)!=std::string::npos);
    CHECK(updateConfig(temp,raw,[](auto& v){v.controls.profiles["default"].buttons[0].key=drakengard::ControlKey::Z;return true;},&raw));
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
    {std::ofstream f(temp/"config"/"Drakengard.ini",std::ios::binary|std::ios::trunc);f<<"invalid\n";}
    std::string bad="";CHECK(!loadConfig(temp,&c));CHECK(ensureConfig(temp)); // existing malformed file is untouched
    {std::ifstream f(temp/"config"/"Drakengard.ini");std::stringstream bytes;bytes<<f.rdbuf();CHECK(bytes.str()=="invalid\n");}
    std::filesystem::remove(temp/"config"/"Drakengard.ini");
    {std::ofstream f(temp/"Drakengard.ini");f<<"boot.elf\niso.iso\nplan.bin\nlegacy-extra\n";}
    {std::ofstream f(temp/"config"/"controls.ini");f<<"[controls]\nversion=1\nactive=default\n[profile.default]\ncross.key=Q\n";}
    {std::ofstream f(temp/"config"/"launcher.ini");f<<"[window]\nwidth=1111\nheight=777\n[audio]\nlastVolume=22\n[saves]\nactiveCard=saves/custom.ps2\n";}
    {std::ofstream f(temp/"volume.txt");f<<"44 junk\n";}{std::ofstream f(temp/"gs-live-scale.txt");f<<"3\n4\n";}
    CHECK(ensureConfig(temp));CHECK(loadConfig(temp,&c));
    CHECK(c.firmware.bootElf=="boot.elf"&&c.controls.activeProfile().buttons[14].key==drakengard::ControlKey::Q);
    CHECK(c.volume==5&&c.lastVolume==22&&c.liveScale==1&&c.windowWidth==1111&&c.activeCard=="saves/custom.ps2");
    CHECK(std::filesystem::exists(temp/"config"/"controls.ini")&&std::filesystem::exists(temp/"volume.txt"));
    std::filesystem::remove_all(temp,ec);
}
