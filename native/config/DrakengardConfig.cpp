#include "DrakengardConfig.h"
#include "IniFile.h"
#include "DrakengardDefaultConfig.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cwctype>
#include <fstream>
#include <limits>
#include <mutex>
#include <sstream>

namespace drakengard::config {
namespace {
std::mutex activeMutex;
std::filesystem::path activePath;
void error(std::string* out, std::string text) { if (out) *out = std::move(text); }
bool integer(std::string_view s, int& v) {
    try { std::size_t n=0; v=std::stoi(std::string(s),&n); return n==s.size(); } catch (...) { return false; }
}
bool windowDimension(std::string_view s, int& value) {
    if (s.empty() || !std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }))
        return false;
    const auto result = std::from_chars(s.data(), s.data() + s.size(), value);
    return result.ec == std::errc{} && result.ptr == s.data() + s.size();
}
bool decimal(std::string_view s, float& value) {
    std::size_t pos=0;
    if(pos<s.size()&&s[pos]=='-')++pos;
    const auto digits=pos;
    while(pos<s.size()&&s[pos]>='0'&&s[pos]<='9')++pos;
    if(pos==digits)return false;
    if(pos<s.size()&&s[pos]=='.') {
        ++pos;
        const auto fraction=pos;
        while(pos<s.size()&&s[pos]>='0'&&s[pos]<='9')++pos;
        if(pos==fraction)return false;
    }
    if(pos!=s.size())return false;
    const auto result=std::from_chars(s.data(),s.data()+s.size(),value,std::chars_format::general);
    return result.ec==std::errc{}&&result.ptr==s.data()+s.size()&&std::isfinite(value);
}
std::string decimal(float value) {
    char buffer[64];
    const auto result=std::to_chars(buffer,buffer+sizeof(buffer),value,std::chars_format::fixed);
    if(result.ec!=std::errc{})return {};
    std::string output(buffer,result.ptr);
    if(const auto dot=output.find('.');dot!=std::string::npos) {
        while(output.back()=='0')output.pop_back();
        if(output.back()=='.')output.pop_back();
    }
    return output;
}
bool boolean(std::string_view s, bool& value) {
    if(s=="0"){value=false;return true;}
    if(s=="1"){value=true;return true;}
    return false;
}
bool validMouse(const Mouse& mouse) {
    return std::isfinite(mouse.sensitivity)&&mouse.sensitivity>=0.0001f&&mouse.sensitivity<=1.0f&&
           std::isfinite(mouse.centerRate)&&mouse.centerRate>=0.0f&&mouse.centerRate<=1.0f;
}
std::string readRaw(const std::filesystem::path& p, bool* ok) {
    std::ifstream f(p,std::ios::binary); if (!f) { *ok=false; return {}; }
    std::ostringstream s; s<<f.rdbuf(); *ok=!f.bad(); return s.str();
}
bool safePath(std::string_view s) {
    return !s.empty() && s.find_first_of("\r\n\0",0,3)==s.npos;
}
bool insidePath(std::filesystem::path path, std::filesystem::path parent) {
    auto a=path.begin(), b=parent.begin();
    for (;b!=parent.end();++a,++b) {
        if (a==path.end()) return false;
#ifdef _WIN32
        auto x=a->wstring(), y=b->wstring();
        std::transform(x.begin(),x.end(),x.begin(),[](wchar_t c){return std::towlower(c);});
        std::transform(y.begin(),y.end(),y.begin(),[](wchar_t c){return std::towlower(c);});
        if (x!=y) return false;
#else
        if (*a!=*b) return false;
#endif
    }
    return true;
}
bool oneInteger(std::istream& in, int low, int high, int& value) {
    std::string token, extra;
    if (!(in>>token) || (in>>extra) || !integer(token,value)) return false;
    return value>=low && value<=high;
}
bool validHash(const std::string& s) {
    return s.size()==64 && std::all_of(s.begin(),s.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});
}
void setFirmware(IniFile& i, const Firmware& f) {
    i.eraseSection("Firmware");
    i.set("Firmware","boot_elf",f.bootElf); i.set("Firmware","iso",f.iso);
}
void readFirmware(const IniFile& i, Firmware& f) {
    f={i.get("Firmware","boot_elf"),i.get("Firmware","iso")};
}
bool pathSafeConfig(const std::filesystem::path& dir, std::string* err) {
    std::error_code ec;
    const auto c=dir/"config", p=c/"Drakengard.ini";
    auto st=std::filesystem::symlink_status(c,ec);
    if (!ec && std::filesystem::is_symlink(st)) { error(err,"config directory must not be a symlink"); return false; }
    if (ec && ec != std::errc::no_such_file_or_directory) { error(err,"cannot inspect config directory"); return false; }
    ec.clear(); st=std::filesystem::symlink_status(p,ec);
    if (!ec && std::filesystem::is_symlink(st)) { error(err,"config file must not be a symlink"); return false; }
    if (ec && ec != std::errc::no_such_file_or_directory) { error(err,"cannot inspect config file"); return false; }
    return true;
}
}

const char* defaultTemplateText() { return DefaultTemplateText; }
DrakengardConfig defaults() {
    DrakengardConfig c; std::string ignored; parseText(defaultTemplateText(),&c,&ignored); return c;
}
bool parseText(std::string_view text, DrakengardConfig* out, std::string* err) {
    IniFile i; if (!IniFile::parse(text,&i,err)) return false;
    int version=0; if (!integer(i.get("Config","version"),version)||version!=1) { error(err,"unsupported or missing config version"); return false; }
    DrakengardConfig c; c.configVersion=version; readFirmware(i,c.firmware);
    auto readRange=[&](const char* sec,const char* key,int fallback,int low,int high) {
        int v=0; const auto s=i.get(sec,key); return integer(s,v)&&v>=low&&v<=high?v:fallback;
    };
    c.controls=drakengard::ControlSettings::parse(text);
    float mouseValue=0;
    auto mouse=i.get("Mouse","sensitivity");
    if(decimal(mouse,mouseValue)&&mouseValue>=0.0001f&&mouseValue<=1.0f)c.mouse.sensitivity=mouseValue;
    mouse=i.get("Mouse","center_rate");
    if(decimal(mouse,mouseValue)&&mouseValue>=0.0f&&mouseValue<=1.0f)c.mouse.centerRate=mouseValue;
    bool mouseFlag=false;
    mouse=i.get("Mouse","invert_x"); if(boolean(mouse,mouseFlag))c.mouse.invertX=mouseFlag;
    mouse=i.get("Mouse","invert_y"); if(boolean(mouse,mouseFlag))c.mouse.invertY=mouseFlag;
    mouse=i.get("Debug","test_menu"); if(boolean(mouse,mouseFlag))c.debug.testMenu=mouseFlag;
    c.volume=readRange("Audio","volume",5,0,100);
    c.lastVolume=readRange("Audio","last_volume",5,1,100);
    c.liveScale=readRange("Graphics","live_scale",1,1,4);
    c.gpuScale=readRange("Graphics","gpu_scale",1,1,2);
    const auto aspect=i.get("Graphics","aspect");
    if(validAspect(aspect))c.aspect=aspect;
    int gameWidth=0, gameHeight=0;
    const auto widthText=i.get("Graphics","game_width"), heightText=i.get("Graphics","game_height");
    if (windowDimension(widthText,gameWidth) && windowDimension(heightText,gameHeight) &&
        validGameWindowSize(gameWidth,gameHeight)) {
        c.gameWidth=gameWidth;
        c.gameHeight=gameHeight;
    }
    c.windowWidth=readRange("Launcher","window_width",1280,1,100000);
    c.windowHeight=readRange("Launcher","window_height",800,1,100000);
    c.activeCard=i.get("Saves","active_card","saves/Slot1.ps2");
    if (!safePath(c.activeCard)) c.activeCard="saves/Slot1.ps2";
    c.activeSlot=readRange("Saves","active_slot",1,1,std::numeric_limits<int>::max());
    if (out) *out=std::move(c);
    return true;
}
bool hasValidFirmwareShape(const DrakengardConfig& c) {
    const auto& f=c.firmware;
    return safePath(f.bootElf)&&safePath(f.iso);
}
std::optional<std::filesystem::path> resolveSafeActiveCard(const std::filesystem::path& gameDir,
                                                           const std::string& activeCard) {
    namespace fs=std::filesystem;
    std::error_code ec;
    const auto absoluteBase=fs::absolute(gameDir,ec).lexically_normal();
    if (ec) return std::nullopt;
    const auto base=fs::weakly_canonical(absoluteBase,ec);
    if (ec) return std::nullopt;
    const auto lexicalBackups=absoluteBase/"saves"/"backups";
    const auto backups=fs::weakly_canonical(base/"saves"/"backups",ec);
    if (ec) return std::nullopt;
    const auto lexicalCandidate=fs::absolute(fs::path(activeCard).is_absolute()
        ? fs::path(activeCard) : base/fs::path(activeCard),ec).lexically_normal();
    if (ec) return std::nullopt;
    auto candidate=fs::weakly_canonical(lexicalCandidate,ec);
    if (ec) return std::nullopt;
    if (insidePath(lexicalCandidate,lexicalBackups)||insidePath(candidate,backups)) {
        candidate=fs::weakly_canonical(base/"saves"/"Slot1.ps2",ec);
        if (ec || insidePath(candidate,backups)) return std::nullopt;
    }
    return candidate;
}
bool ensureConfig(const std::filesystem::path& gameDir, std::string* err) {
    const auto dir=gameDir/"config", path=dir/"Drakengard.ini";
    std::error_code ec;
    if (!pathSafeConfig(gameDir,err)) return false;
    std::filesystem::create_directories(dir,ec);
    if (ec) { error(err,"cannot create config directory"); return false; }
    FileLock lock(dir/"Drakengard.ini.lock",err); if (!lock.locked()) return false;
    auto status=std::filesystem::symlink_status(path,ec);
    if (!ec && std::filesystem::exists(status)) {
        if (!std::filesystem::is_regular_file(status)) { error(err,"config path is not a regular file"); return false; }
        return true;
    }
    ec.clear();
    DrakengardConfig c=defaults();
    const auto legacy=gameDir/"Drakengard.ini";
    if (std::filesystem::is_regular_file(legacy)) {
        std::ifstream in(legacy); std::vector<std::string> lines; std::string line;
        while (std::getline(in,line)) {
            if (!line.empty() && line.back()=='\r') line.pop_back();
            if (!line.empty()) lines.push_back(line);
        }
        if (lines.size()>=2) {
            Firmware imported{lines[0],lines[1]};
            DrakengardConfig candidate=c; candidate.firmware=std::move(imported);
            if (hasValidFirmwareShape(candidate)) c.firmware=std::move(candidate.firmware);
        }
    }
    const auto controlsPath=dir/"controls.ini";
    if (std::filesystem::is_regular_file(controlsPath)) {
        bool ok; auto bytes=readRaw(controlsPath,&ok); if(ok) c.controls=drakengard::ControlSettings::parse(bytes);
    }
    const auto launcher=dir/"launcher.ini";
    if (std::filesystem::is_regular_file(launcher)) {
        IniFile li; std::string e;
        if (IniFile::loadFile(launcher,&li,&e)) {
            int v;
            if(integer(li.get("window","width"),v)&&v>0)c.windowWidth=v;
            if(integer(li.get("window","height"),v)&&v>0)c.windowHeight=v;
            if(integer(li.get("audio","lastVolume"),v)&&v>=1&&v<=100)c.lastVolume=v;
            if(integer(li.get("audio","volume"),v)&&v>=0&&v<=100)c.volume=v;
            const auto card=li.get("saves","activeCard"); if(safePath(card))c.activeCard=card;
        }
    }
    { std::ifstream f(gameDir/"volume.txt"); int v; if(oneInteger(f,0,100,v))c.volume=v; }
    { std::ifstream f(gameDir/"gs-live-scale.txt"); int v; if(oneInteger(f,1,4,v))c.liveScale=v; }
    IniFile doc; if(!IniFile::parse(defaultTemplateText(),&doc,err))return false;
    setFirmware(doc,c.firmware);
    doc.set("Mouse","sensitivity",decimal(c.mouse.sensitivity));
    doc.set("Mouse","invert_x",c.mouse.invertX?"1":"0");
    doc.set("Mouse","invert_y",c.mouse.invertY?"1":"0");
    doc.set("Mouse","center_rate",decimal(c.mouse.centerRate));
    doc.set("Debug","test_menu",c.debug.testMenu?"1":"0");
    doc.set("Audio","volume",std::to_string(c.volume)); doc.set("Audio","last_volume",std::to_string(c.lastVolume));
    doc.set("Graphics","live_scale",std::to_string(c.liveScale));
    doc.set("Graphics","gpu_scale",std::to_string(c.gpuScale));
    doc.set("Graphics","aspect",c.aspect);
    doc.set("Graphics","game_width",std::to_string(c.gameWidth));
    doc.set("Graphics","game_height",std::to_string(c.gameHeight));
    doc.set("Launcher","window_width",std::to_string(c.windowWidth)); doc.set("Launcher","window_height",std::to_string(c.windowHeight));
    doc.set("Saves","active_card",c.activeCard);
    doc.set("Saves","active_slot",std::to_string(c.activeSlot));
    std::string text=c.controls.serialize();
    IniFile controls; if(IniFile::parse(text,&controls,err)) {
        doc.set("Input","version",controls.get("Input","version","1"));
        doc.set("Input","active",controls.get("Input","active","default"));
        doc.eraseSectionsWithPrefix("Input.profile.");
        for(const auto& [s, kv]:controls.sections()) if(s.starts_with("Input.profile.")) {
            doc.set(s,"device",kv.contains("device")?kv.at("device"):"0");
            for(const auto& [k,v]:kv) if(k!="device")doc.set(s,k,v);
        }
    }
    if(!hasValidFirmwareShape(c)||!validMouse(c.mouse)){error(err,"invalid firmware or mouse configuration");return false;}
    return writeAtomic(path,doc.serialize(),err);
}
bool loadConfig(const std::filesystem::path& gameDir, DrakengardConfig* out, std::string* raw, std::string* err) {
    if(!pathSafeConfig(gameDir,err))return false;
    bool ok; auto bytes=readRaw(gameDir/"config"/"Drakengard.ini",&ok);
    if(!ok){error(err,"cannot read config/Drakengard.ini");return false;}
    if(!parseText(bytes,out,err))return false;
    if(raw)*raw=bytes; return true;
}
bool updateConfig(const std::filesystem::path& gameDir,const std::string& expectedRaw,
                  const std::function<bool(DrakengardConfig&)>& mutate,std::string* newRaw,std::string* err) {
    const auto path=gameDir/"config"/"Drakengard.ini";
    if(!pathSafeConfig(gameDir,err))return false;
    FileLock lock(gameDir/"config"/"Drakengard.ini.lock",err);if(!lock.locked())return false;
    bool ok; auto raw=readRaw(path,&ok); if(!ok){error(err,"cannot read config/Drakengard.ini");return false;}
    if(!expectedRaw.empty()&&raw!=expectedRaw){error(err,"config changed since it was loaded");return false;}
    DrakengardConfig c; if(!parseText(raw,&c,err))return false;
    const auto controlsBefore=c.controls.serialize();
    if(!mutate(c)){error(err,"config update rejected");return false;}
    const bool controlsChanged=c.controls.serialize()!=controlsBefore;
    if(!hasValidFirmwareShape(c) || c.activeSlot < 1 || !validMouse(c.mouse) ||
         !validGameWindowSize(c.gameWidth,c.gameHeight) || !validAspect(c.aspect) ||
        !validGpuScale(c.gpuScale) ||
       (controlsChanged && !c.controls.validate().empty())){error(err,"invalid config update");return false;}
    IniFile doc;if(!IniFile::parse(raw,&doc,err))return false;
    setFirmware(doc,c.firmware);
    doc.set("Mouse","sensitivity",decimal(c.mouse.sensitivity));
    doc.set("Mouse","invert_x",c.mouse.invertX?"1":"0");
    doc.set("Mouse","invert_y",c.mouse.invertY?"1":"0");
    doc.set("Mouse","center_rate",decimal(c.mouse.centerRate));
    doc.set("Debug","test_menu",c.debug.testMenu?"1":"0");
    doc.set("Config","version",std::to_string(c.configVersion));
    if (controlsChanged) {
        doc.set("Input","version",std::to_string(c.controls.version)); doc.set("Input","active",c.controls.active);
        doc.eraseSectionsWithPrefix("Input.profile.");
        IniFile ci;if(!IniFile::parse(c.controls.serialize(),&ci,err))return false;
        for(const auto& [s,kv]:ci.sections())if(s.starts_with("Input.profile."))for(const auto& [k,v]:kv)doc.set(s,k,v);
    }
    doc.set("Audio","volume",std::to_string(c.volume));doc.set("Audio","last_volume",std::to_string(c.lastVolume));
    doc.set("Graphics","live_scale",std::to_string(c.liveScale));
    doc.set("Graphics","gpu_scale",std::to_string(c.gpuScale));
    doc.set("Graphics","aspect",c.aspect);
    doc.set("Graphics","game_width",std::to_string(c.gameWidth));
    doc.set("Graphics","game_height",std::to_string(c.gameHeight));
    doc.set("Launcher","window_width",std::to_string(c.windowWidth));doc.set("Launcher","window_height",std::to_string(c.windowHeight));
    doc.set("Saves","active_card",c.activeCard);
    doc.set("Saves","active_slot",std::to_string(c.activeSlot));
    auto output=doc.serialize();if(!writeAtomic(path,output,err))return false;if(newRaw)*newRaw=output;return true;
}
void setActiveConfigPath(const std::filesystem::path& path) { std::lock_guard lock(activeMutex);activePath=path; }
bool readActiveLiveScale(int* scale) {
    std::filesystem::path path;{std::lock_guard lock(activeMutex);path=activePath;}
    if(path.empty())return false; DrakengardConfig c; bool ok=false;
    std::error_code ec;
    if(std::filesystem::is_symlink(std::filesystem::symlink_status(path,ec))||ec)return false;
    auto raw=readRaw(path,&ok);
    if(!ok||!parseText(raw,&c,nullptr))return false;
    if(scale)*scale=c.liveScale;return true;
}
}
