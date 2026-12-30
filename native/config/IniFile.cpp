#include "IniFile.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <fstream>
#include <sstream>
#include <system_error>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace drakengard::config {
namespace {
std::atomic<unsigned long long> tempSequence{};
std::string trim(std::string_view s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == s.npos) return {};
    return std::string(s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1));
}
bool validUtf8(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (!c) return false;
        if (c < 0x80) { ++i; continue; }
        std::size_t n = c >= 0xC2 && c <= 0xDF ? 2 : c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
        if (!n || i + n > s.size()) return false;
        for (std::size_t j = 1; j < n; ++j) if ((static_cast<unsigned char>(s[i+j]) & 0xC0) != 0x80) return false;
        if ((n == 3 && c == 0xE0 && static_cast<unsigned char>(s[i+1]) < 0xA0) ||
            (n == 3 && c == 0xED && static_cast<unsigned char>(s[i+1]) >= 0xA0) ||
            (n == 4 && c == 0xF0 && static_cast<unsigned char>(s[i+1]) < 0x90) ||
            (n == 4 && c == 0xF4 && static_cast<unsigned char>(s[i+1]) >= 0x90)) return false;
        i += n;
    }
    return true;
}
void fail(std::string* e, const std::string& msg) { if (e) *e = msg; }
}

bool IniFile::parse(std::string_view text, IniFile* out, std::string* error) {
    if (!out) { fail(error, "null INI output"); return false; }
    if (text.starts_with("\xef\xbb\xbf") || !validUtf8(text)) { fail(error, "INI must be valid UTF-8 without BOM or NUL"); return false; }
    IniFile parsed;
    std::string section;
    std::size_t start = 0, number = 0;
    while (start < text.size()) {
        auto end = text.find('\n', start);
        if (end == text.npos) end = text.size();
        std::string raw(text.substr(start, end - start));
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        ++number;
        auto item = trim(raw);
        Line line{raw, section, {}, false};
        if (!item.empty() && item[0] != ';' && item[0] != '#') {
            if (item.front() == '[') {
                if (item.size() < 3 || item.back() != ']' || item.substr(1, item.size()-2).find_first_of("[]") != std::string::npos) {
                    fail(error, "malformed section at line " + std::to_string(number)); return false;
                }
                section = trim(std::string_view(item).substr(1, item.size()-2));
                if (section.empty()) { fail(error, "empty section at line " + std::to_string(number)); return false; }
                line.section = section;
            } else {
                const auto eq = item.find('=');
                if (eq == std::string::npos || section.empty()) { fail(error, "malformed assignment at line " + std::to_string(number)); return false; }
                line.section = section; line.key = trim(std::string_view(item).substr(0, eq));
                if (line.key.empty()) { fail(error, "empty key at line " + std::to_string(number)); return false; }
                line.assignment = true;
                parsed.values[section][line.key] = trim(std::string_view(item).substr(eq+1));
            }
        }
        parsed.lines.push_back(std::move(line));
        start = end + (end < text.size());
    }
    *out = std::move(parsed);
    return true;
}
bool IniFile::loadFile(const std::filesystem::path& path, IniFile* out, std::string* error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { fail(error, "cannot read " + path.string()); return false; }
    std::ostringstream s; s << f.rdbuf();
    if (f.bad()) { fail(error, "failed reading " + path.string()); return false; }
    return parse(s.str(), out, error);
}
std::string IniFile::serialize() const {
    std::string result;
    for (const auto& line : lines) { result += line.text; result += '\n'; }
    return result;
}
std::string IniFile::get(std::string_view s, std::string_view k, std::string d) const {
    const auto a = values.find(std::string(s));
    if (a == values.end()) return d;
    const auto b = a->second.find(std::string(k));
    return b == a->second.end() ? d : b->second;
}
bool IniFile::has(std::string_view s, std::string_view k) const {
    const auto a = values.find(std::string(s));
    return a != values.end() && a->second.contains(std::string(k));
}
void IniFile::set(std::string_view sec, std::string_view key, std::string_view value) {
    const std::string s(sec), k(key), replacement = k + "=" + std::string(value);
    for (auto i = lines.rbegin(); i != lines.rend(); ++i) if (i->assignment && i->section == s && i->key == k) {
        i->text = replacement; values[s][k] = std::string(value); return;
    }
    values[s][k] = std::string(value);
    std::size_t lastSection = lines.size(), header = lines.size();
    std::string active;
    for (std::size_t i=0;i<lines.size();++i) {
        auto item = trim(lines[i].text);
        if (item.starts_with("[") && item.ends_with("]")) {
            active = trim(std::string_view(item).substr(1,item.size()-2));
            if (active == s) { header = i; lastSection = i+1; }
            else if (header != lines.size() && lastSection == i) lastSection = i;
        } else if (header != lines.size() && active == s) lastSection = i+1;
    }
    if (header != lines.size()) {
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(lastSection), Line{replacement,s,k,true});
    } else {
        if (!lines.empty() && !lines.back().text.empty()) lines.push_back({{}, {}, {}, false});
        lines.push_back({"["+s+"]",s,{},false});
        lines.push_back({replacement,s,k,true});
    }
}
void IniFile::eraseSection(std::string_view section) {
    std::string active;
    lines.erase(std::remove_if(lines.begin(), lines.end(), [&](const Line& l) {
        auto t=trim(l.text);
        if (t.starts_with("[") && t.ends_with("]")) active=trim(std::string_view(t).substr(1,t.size()-2));
        return active == section;
    }), lines.end());
    values.erase(std::string(section));
}
void IniFile::eraseSectionsWithPrefix(std::string_view prefix) {
    std::vector<std::string> names;
    for (const auto& line : lines) {
        auto t=trim(line.text);
        if (t.starts_with("[") && t.ends_with("]")) {
            auto s=trim(std::string_view(t).substr(1,t.size()-2));
            if (s.starts_with(prefix)) names.push_back(std::move(s));
        }
    }
    std::sort(names.begin(),names.end());
    names.erase(std::unique(names.begin(),names.end()),names.end());
    for (const auto& s : names) eraseSection(s);
}

bool writeAtomic(const std::filesystem::path& path, std::string_view bytes, std::string* error) {
    namespace fs=std::filesystem;
    fs::path temp;
    const auto prefix=path.filename().string()+".tmp."+std::to_string(
#ifdef _WIN32
        GetCurrentProcessId()
#else
        static_cast<unsigned long long>(::getpid())
#endif
    )+".";
    bool created=false;
    for (int attempt=0;attempt<100&&!created;++attempt) {
        temp=path.parent_path()/(prefix+std::to_string(tempSequence.fetch_add(1,std::memory_order_relaxed)));
#ifdef _WIN32
        HANDLE h=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE) {
            if(GetLastError()==ERROR_FILE_EXISTS||GetLastError()==ERROR_ALREADY_EXISTS) continue;
            fail(error,"cannot create temporary config file");return false;
        }
        created=true;
        std::size_t offset=0;
        while(offset<bytes.size()) {
            DWORD written=0;
            const auto count=static_cast<DWORD>(std::min<std::size_t>(bytes.size()-offset,0x7fffffff));
            if(!WriteFile(h,bytes.data()+offset,count,&written,nullptr)||!written) { CloseHandle(h); fs::remove(temp);fail(error,"cannot write temporary config file");return false; }
            offset+=written;
        }
        if(!CloseHandle(h)) { fs::remove(temp);fail(error,"cannot write temporary config file");return false; }
#else
        const int fd=::open(temp.c_str(),O_WRONLY|O_CREAT|O_EXCL,0600);
        if(fd<0) {
            if(errno==EEXIST) continue;
            fail(error,"cannot create temporary config file");return false;
        }
        created=true;
        std::size_t offset=0;
        while(offset<bytes.size()) {
            const auto n=::write(fd,bytes.data()+offset,bytes.size()-offset);
            if(n<0&&errno==EINTR) continue;
            if(n<=0) { ::close(fd);fs::remove(temp);fail(error,"cannot write temporary config file");return false; }
            offset+=static_cast<std::size_t>(n);
        }
        if(::close(fd)<0) { fs::remove(temp);fail(error,"cannot write temporary config file");return false; }
#endif
    }
    if(!created) { fail(error,"cannot create temporary config file");return false; }
#ifdef _WIN32
    if (!MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
        std::error_code ec; fs::remove(temp,ec); fail(error,"cannot replace config file"); return false;
    }
#else
    std::error_code ec; fs::rename(temp,path,ec);
    if (ec) { fs::remove(temp,ec); fail(error,"cannot replace config file"); return false; }
#endif
    return true;
}
FileLock::FileLock(const std::filesystem::path& path, std::string* error) {
    std::error_code ec;
    const auto status=std::filesystem::symlink_status(path,ec);
    if (!ec && std::filesystem::is_symlink(status)) { fail(error,"config lock must not be a symlink"); return; }
    if (!ec && std::filesystem::exists(status) && !std::filesystem::is_regular_file(status)) {
        fail(error,"config lock path is not a regular file"); return;
    }
    if (ec && ec != std::errc::no_such_file_or_directory) { fail(error,"cannot inspect config lock"); return; }
#ifdef _WIN32
    HANDLE h=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (h==INVALID_HANDLE_VALUE) { fail(error,"cannot open config lock"); return; }
    OVERLAPPED ov{};
    if (!LockFileEx(h,LOCKFILE_EXCLUSIVE_LOCK,0,1,0,&ov)) { CloseHandle(h); fail(error,"cannot lock config"); return; }
    handle=reinterpret_cast<long long>(h);
#else
    int fd=::open(path.c_str(),O_CREAT|O_RDWR|O_NOFOLLOW,0600);
    if (fd<0 || flock(fd,LOCK_EX)<0) { if(fd>=0)::close(fd); fail(error,"cannot lock config"); return; }
    handle=fd;
#endif
}
FileLock::~FileLock() {
    if (!locked()) return;
#ifdef _WIN32
    HANDLE h=reinterpret_cast<HANDLE>(handle); OVERLAPPED ov{}; UnlockFileEx(h,0,1,0,&ov); CloseHandle(h);
#else
    flock(static_cast<int>(handle),LOCK_UN); ::close(static_cast<int>(handle));
#endif
}
}
