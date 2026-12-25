#include "DrakengardConfig.h"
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
    const auto temp=std::filesystem::temp_directory_path()/"drakengard-config-test";
    std::error_code ec;std::filesystem::remove_all(temp,ec);std::filesystem::create_directories(temp);
    CHECK(ensureConfig(temp));std::string raw;CHECK(loadConfig(temp,&c,&raw));CHECK(hasValidFirmwareShape(c));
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
    CHECK(!updateConfig(temp,raw,[](auto&){return true;}));
    CHECK(loadConfig(temp,&c));CHECK(c.volume==33&&c.activeSlot==3);
    {std::ofstream f(temp/"config"/"Drakengard.ini",std::ios::app);f<<"\n[Unknown]\nx=kept\n; user comment\n";}
    CHECK(loadConfig(temp,&c,&raw));
    CHECK(updateConfig(temp,raw,[](auto& v){v.volume=34;return true;}));
    CHECK(loadConfig(temp,&c,&raw)&&c.volume==34&&raw.find("; user comment")!=std::string::npos&&raw.find("x=kept")!=std::string::npos);
    const std::string inputText="[Input]\nversion=2\nactive=custom\n; preserve input\n[Input.profile.custom]\ndevice=9\ncustom_binding=YES\n";
    {std::ofstream f(temp/"config"/"Drakengard.ini",std::ios::trunc);f<<raw<<inputText;}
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
    {std::ofstream f(temp/"config"/"Drakengard.ini",std::ios::trunc);f<<"invalid\n";}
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
